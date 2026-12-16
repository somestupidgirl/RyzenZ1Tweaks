// Process-level scheduling for a handheld: Windows 11 puts games into EcoQoS (low-power cores,
// lower clocks) and coarsens their timers whenever it thinks they are in the background or the
// device is on battery. That shows up on the Ally as uneven frame pacing after the overlay or the
// Armoury Crate panel was open. None of this patches game code.
#include "ProcessTuning.h"
#include "Settings.h"

#include <mmsystem.h>

#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#	define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4
#endif

#ifndef MEMORY_PRIORITY_NORMAL
#	define MEMORY_PRIORITY_NORMAL 5
#endif

namespace ProcessTuning
{
	namespace
	{
		// CommonLibSSE builds with _WIN32_WINNT set to Windows 7, which hides these Windows 8+
		// functions in the SDK headers. Look them up in kernel32 instead.
		using SetProcessInformation_t = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);
		using SetThreadInformation_t = BOOL(WINAPI*)(HANDLE, THREAD_INFORMATION_CLASS, LPVOID, DWORD);

		struct MemoryPriorityInfo
		{
			ULONG memoryPriority;
		};

		template <class T>
		T Kernel32(const char* a_name)
		{
			return reinterpret_cast<T>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), a_name));
		}

		BOOL SetProcessInformation(HANDLE a_process, PROCESS_INFORMATION_CLASS a_class, LPVOID a_info, DWORD a_size)
		{
			static const auto fn = Kernel32<SetProcessInformation_t>("SetProcessInformation");
			if (!fn) {
				SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
				return FALSE;
			}
			return fn(a_process, a_class, a_info, a_size);
		}

		BOOL SetThreadInformation(HANDLE a_thread, THREAD_INFORMATION_CLASS a_class, LPVOID a_info, DWORD a_size)
		{
			static const auto fn = Kernel32<SetThreadInformation_t>("SetThreadInformation");
			if (!fn) {
				SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
				return FALSE;
			}
			return fn(a_thread, a_class, a_info, a_size);
		}

		void DisableProcessThrottling(const Settings::Process& a_cfg)
		{
			PROCESS_POWER_THROTTLING_STATE state{};
			state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
			if (a_cfg.disablePowerThrottling) {
				state.ControlMask |= PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
			}
			if (a_cfg.honorTimerResolution) {
				state.ControlMask |= PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
			}
			if (state.ControlMask == 0) {
				return;
			}
			state.StateMask = 0;  // controlled bits set, state bits clear = "never throttle"
			if (SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state))) {
				logger::info("Process power throttling disabled (mask {:#x})", state.ControlMask);
			} else {
				logger::warn("SetProcessInformation(ProcessPowerThrottling) failed: {}", GetLastError());
			}
		}

		void DisableMainThreadThrottling()
		{
			THREAD_POWER_THROTTLING_STATE state{};
			state.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
			state.ControlMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
			state.StateMask = 0;
			if (SetThreadInformation(GetCurrentThread(), ThreadPowerThrottling, &state, sizeof(state))) {
				logger::info("Main thread power throttling disabled (thread {})", GetCurrentThreadId());
			} else {
				logger::warn("SetThreadInformation(ThreadPowerThrottling) failed: {}", GetLastError());
			}
		}

		void SetMemoryPriority()
		{
			// Windows lowers page priority for background-looking processes, so their pages are
			// the first to go to the standby list when shared RAM runs short.
			MemoryPriorityInfo info{ MEMORY_PRIORITY_NORMAL };
			if (!SetProcessInformation(GetCurrentProcess(), ProcessMemoryPriority, &info, sizeof(info))) {
				logger::warn("SetProcessInformation(ProcessMemoryPriority) failed: {}", GetLastError());
			}
		}

		void SetPriority(int a_class)
		{
			static constexpr std::array classes{ NORMAL_PRIORITY_CLASS, ABOVE_NORMAL_PRIORITY_CLASS, HIGH_PRIORITY_CLASS };
			static constexpr std::array names{ "normal", "above normal", "high" };
			if (SetPriorityClass(GetCurrentProcess(), classes[a_class])) {
				logger::info("Process priority set to {}", names[a_class]);
			} else {
				logger::warn("SetPriorityClass failed: {}", GetLastError());
			}
		}

		void LogPowerStatus()
		{
			SYSTEM_POWER_STATUS ps{};
			if (!GetSystemPowerStatus(&ps)) {
				return;
			}
			const char* source = ps.ACLineStatus == 1 ? "charger" : ps.ACLineStatus == 0 ? "battery" : "unknown";
			if (ps.BatteryLifePercent <= 100) {
				logger::info("Power: {} ({}% battery)", source, ps.BatteryLifePercent);
			} else {
				logger::info("Power: {}", source);
			}
		}
	}

	bool OnACPower()
	{
		SYSTEM_POWER_STATUS ps{};
		return !GetSystemPowerStatus(&ps) || ps.ACLineStatus != 0;
	}

	void Apply()
	{
		const auto& cfg = Settings::Get().process;

		DisableProcessThrottling(cfg);
		if (cfg.mainThreadNoThrottle) {
			DisableMainThreadThrottling();
		}
		SetMemoryPriority();
		SetPriority(cfg.priorityClass);

		// Ref-counted by Windows, so this is safe next to Display Tweaks doing the same.
		// Never ended: it should last as long as the game runs.
		if (cfg.timerResolution1ms) {
			if (timeBeginPeriod(1) == TIMERR_NOERROR) {
				logger::info("Timer resolution set to 1 ms");
			} else {
				logger::warn("timeBeginPeriod(1) failed");
			}
		}

		LogPowerStatus();
	}
}
