#include "MemoryMonitor.h"
#include "Settings.h"

namespace MemoryMonitor
{
	namespace
	{
		using clock = std::chrono::steady_clock;

		enum class Pressure
		{
			kNormal,
			kHigh,
			kCritical
		};

		constexpr const char* Name(Pressure a_p)
		{
			switch (a_p) {
			case Pressure::kHigh:
				return "high";
			case Pressure::kCritical:
				return "critical";
			default:
				return "normal";
			}
		}

		struct Snapshot
		{
			std::uint32_t loadPct{ 0 };
			std::uint64_t availPhysMB{ 0 };
			std::uint64_t totalPhysMB{ 0 };
			std::uint64_t availCommitMB{ 0 };
			std::uint64_t workingSetMB{ 0 };
			std::uint64_t privateMB{ 0 };
		};

		constexpr std::uint64_t kMB = 1024 * 1024;

		std::atomic<bool> g_trimRequested{ false };

		Snapshot Take()
		{
			Snapshot s;
			MEMORYSTATUSEX ms{ sizeof(ms) };
			if (GlobalMemoryStatusEx(&ms)) {
				s.loadPct = ms.dwMemoryLoad;
				s.availPhysMB = ms.ullAvailPhys / kMB;
				s.totalPhysMB = ms.ullTotalPhys / kMB;
				s.availCommitMB = ms.ullAvailPageFile / kMB;  // commit still available system-wide
			}
			PROCESS_MEMORY_COUNTERS_EX pmc{};
			pmc.cb = sizeof(pmc);
			if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
				s.workingSetMB = pmc.WorkingSetSize / kMB;
				s.privateMB = pmc.PrivateUsage / kMB;
			}
			return s;
		}

		Pressure Classify(const Snapshot& a_s, const Settings::Memory& a_cfg)
		{
			if (a_s.loadPct >= static_cast<std::uint32_t>(a_cfg.criticalLoadPct) ||
				a_s.availCommitMB < static_cast<std::uint64_t>(a_cfg.minCommitMB)) {
				return Pressure::kCritical;
			}
			if (a_s.loadPct >= static_cast<std::uint32_t>(a_cfg.highLoadPct)) {
				return Pressure::kHigh;
			}
			return Pressure::kNormal;
		}

		void Trim(const Snapshot& a_before)
		{
			_heapmin();
			HeapCompact(GetProcessHeap(), 0);
			// (-1, -1) asks Windows to move the working set to the standby list. Pages the game
			// still needs come back as soft faults during the load instead of during play.
			if (!SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1))) {
				logger::warn("Memory: working set trim failed: {}", GetLastError());
				return;
			}
			const auto after = Take();
			logger::info("Memory: trimmed at loading screen, system load {}% -> {}%, game working set {} MB -> {} MB",
				a_before.loadPct, after.loadPct, a_before.workingSetMB, after.workingSetMB);
		}

		void Loop()
		{
			const auto& cfg = Settings::Get().memory;
			const auto  interval = std::chrono::duration_cast<clock::duration>(std::chrono::duration<float>(cfg.intervalSec));
			const auto  cooldown = std::chrono::duration_cast<clock::duration>(std::chrono::duration<float>(cfg.trimCooldownSec));

			auto     nextPoll = clock::now();
			auto     lastTrim = clock::time_point{};
			bool     trimmedOnce = false;
			Pressure pressure = Pressure::kNormal;
			bool     commitWarned = false;
			Snapshot peak{};

			for (;;) {
				std::this_thread::sleep_for(250ms);
				const auto now = clock::now();

				if (g_trimRequested.exchange(false)) {
					const auto s = Take();
					if (s.loadPct >= static_cast<std::uint32_t>(cfg.trimThresholdPct) &&
						(!trimmedOnce || now - lastTrim >= cooldown)) {
						Trim(s);
						lastTrim = now;
						trimmedOnce = true;
					}
				}

				if (now < nextPoll) {
					continue;
				}
				nextPoll = now + interval;

				const auto s = Take();
				if (s.privateMB > peak.privateMB) {
					peak = s;
				}

				const auto p = Classify(s, cfg);
				if (p != pressure) {
					const auto level = p == Pressure::kNormal ? spdlog::level::info : spdlog::level::warn;
					spdlog::log(level,"Memory: pressure {} -> {}: system {}% used ({} of {} MB free), commit left {} MB, "
					                   "game working set {} MB, private {} MB (peak {} MB)",
						Name(pressure), Name(p), s.loadPct, s.availPhysMB, s.totalPhysMB, s.availCommitMB,
						s.workingSetMB, s.privateMB, peak.privateMB);
					pressure = p;
				}

				if (s.availCommitMB < static_cast<std::uint64_t>(cfg.minCommitMB)) {
					if (!commitWarned) {
						logger::warn("Memory: only {} MB commit left; the game crashes when this hits 0. "
						             "Raise the Windows page file (16 GB or more is common for large load orders).",
							s.availCommitMB);
						commitWarned = true;
					}
				} else if (s.availCommitMB > static_cast<std::uint64_t>(cfg.minCommitMB) * 2) {
					commitWarned = false;
				}

				logger::debug("Memory: {}% used, {} MB free, commit left {} MB, game ws {} MB, private {} MB",
					s.loadPct, s.availPhysMB, s.availCommitMB, s.workingSetMB, s.privateMB);
			}
		}
	}

	void Start()
	{
		const auto& cfg = Settings::Get().memory;
		if (!cfg.enabled) {
			logger::info("Memory: monitor disabled in ini");
			return;
		}
		const auto s = Take();
		logger::info("Memory: {} MB visible to Windows, {}% used at start, commit left {} MB",
			s.totalPhysMB, s.loadPct, s.availCommitMB);
		std::thread(Loop).detach();
	}

	void OnLoadingScreenOpened()
	{
		const auto& cfg = Settings::Get().memory;
		if (cfg.enabled && cfg.trimOnLoadingScreen) {
			g_trimRequested = true;
		}
	}
}
