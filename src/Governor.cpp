#include "Governor.h"
#include "ProcessTuning.h"
#include "Settings.h"

// How it measures: a background thread samples BSTimer::realTimeDelta (wall-clock frame time,
// unaffected by slow-motion) 20 times a second. Sampling at fixed times hits long frames more often
// than short ones, in proportion to their length, so the plain average of the samples would
// overstate frame time. The average of 1/delta over the samples is exactly frames per second, so
// that is what the governor uses.
//
// How it acts: every window it compares fps with the target. Two slow windows in a row drop a
// level; a long enough stable stretch raises one. If raising quality is followed by a drop soon
// after, the wait before the next raise doubles, so a frame cap equal to the target does not make
// it oscillate. If it is still slow at the lowest level, it briefly puts the user's values back:
// when that costs less than fMinGain, the distances are not what limits fps (memory paging, CPU,
// scripts), so it keeps the user's values for a while instead of degrading the picture for nothing.
// All setting writes happen on the main thread through SKSE tasks.
//
// SkyrimPrefs.ini is written from the System tab of the Journal Menu, so the user's own values are
// put back while that menu is open and the current level is reapplied when it closes.

namespace Governor
{
	namespace
	{
		using clock = std::chrono::steady_clock;
		using G = Settings::Governor;

		struct Knob
		{
			const char* name;
			bool G::*   enabled;
			RE::Setting* setting{ nullptr };
			float        baseline{ 0.0f };
		};

		std::array g_knobs{
			Knob{ "fLODFadeOutMultActors:LOD", &G::actorFade },
			Knob{ "fLODFadeOutMultObjects:LOD", &G::objectFade },
			Knob{ "fLODFadeOutMultItems:LOD", &G::itemFade },
			Knob{ "fGrassStartFadeDistance:Grass", &G::grassFade },
			Knob{ "fLightLODStartFade:Display", &G::lightFade },
		};

		// Main-thread state.
		struct State
		{
			int               level{ 0 };
			int               lowWindows{ 0 };
			int               skipWindows{ 0 };
			float             stableSec{ 0.0f };
			float             upgradeDelay{ 0.0f };
			bool              lastChangeWasRaise{ false };
			clock::time_point lastChange{};
			bool              suspended{ false };  // Journal Menu open: user values are in place

			// Probe: at the lowest level, user values are written back while `level` stays at max.
			bool              probing{ false };
			float             probeLowFps{ 0.0f };  // fps at the lowest level when the probe began
			double            probeFpsSum{ 0.0 };
			int               probeCount{ 0 };
			clock::time_point nextProbe{};
			clock::time_point holdUntil{};  // distances found not to matter: stay at level 0
		} g_state;

		// Sampler-thread inputs written from menu events.
		std::atomic<bool>              g_loading{ false };
		std::atomic<bool>              g_journalOpen{ false };
		std::atomic<clock::rep>        g_graceUntil{ 0 };

		constexpr std::size_t kMinSamples = 10;

		RE::Setting* FindSetting(const char* a_name)
		{
			if (auto* prefs = RE::INIPrefSettingCollection::GetSingleton()) {
				if (auto* s = prefs->GetSetting(a_name)) {
					return s;
				}
			}
			if (auto* ini = RE::INISettingCollection::GetSingleton()) {
				return ini->GetSetting(a_name);
			}
			return nullptr;
		}

		bool KnobActive(const Knob& a_knob)
		{
			return a_knob.setting && (Settings::Get().governor.*a_knob.enabled);
		}

		void CaptureBaseline()
		{
			for (auto& k : g_knobs) {
				if (k.setting) {
					k.baseline = k.setting->GetFloat();
				}
			}
		}

		float ScaleFor(int a_level)
		{
			const auto& cfg = Settings::Get().governor;
			return std::max(cfg.minScale, 1.0f - static_cast<float>(a_level) * cfg.stepPerLevel);
		}

		void WriteLevel(int a_level)
		{
			const float scale = ScaleFor(a_level);
			for (auto& k : g_knobs) {
				if (KnobActive(k)) {
					k.setting->SetFloat(k.baseline * scale);
				}
			}
		}

		void SetLevel(int a_level, float a_fps, const char* a_reason)
		{
			const int old = g_state.level;
			g_state.level = a_level;
			g_state.lastChange = clock::now();
			g_state.lastChangeWasRaise = a_level < old;
			g_state.lowWindows = 0;
			g_state.stableSec = 0.0f;
			g_state.skipWindows = 1;  // the next window straddles the change
			g_state.probing = false;
			WriteLevel(a_level);
			logger::info("Governor: level {} -> {} (distances at {:.0f}%), {:.1f} fps, {}", old, a_level,
				ScaleFor(a_level) * 100.0f, a_fps, a_reason);
		}

		void Evaluate(const std::vector<float>& a_samples)
		{
			const auto& cfg = Settings::Get().governor;
			auto* ui = RE::UI::GetSingleton();
			if (g_state.suspended || !ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
				return;
			}

			if (cfg.onlyOnBattery && ProcessTuning::OnACPower()) {
				if (g_state.level != 0) {
					SetLevel(0, 0.0f, "on charger");
				}
				return;
			}

			// While idle, follow whatever the user set with the sliders.
			if (g_state.level == 0) {
				CaptureBaseline();
			}

			if (g_state.skipWindows > 0) {
				--g_state.skipWindows;
				return;
			}
			if (a_samples.size() < kMinSamples) {
				return;
			}

			double inverseSum = 0.0;
			for (const float dt : a_samples) {
				inverseSum += 1.0 / dt;
			}
			const float fps = static_cast<float>(inverseSum / static_cast<double>(a_samples.size()));
			const float target = cfg.targetFPS;
			const auto  now = clock::now();
			const auto  sinceChange = std::chrono::duration<float>(now - g_state.lastChange).count();

			logger::debug("Governor: {:.1f} fps over {} samples, level {}{}", fps, a_samples.size(), g_state.level,
				g_state.probing ? " (probing your values)" : "");

			if (g_state.probing) {
				g_state.probeFpsSum += fps;
				if (++g_state.probeCount < cfg.probeWindows) {
					return;
				}
				const float userFps = static_cast<float>(g_state.probeFpsSum / g_state.probeCount);
				const float lowFps = g_state.probeLowFps;
				if (lowFps <= userFps * (1.0f + cfg.minGain)) {
					SetLevel(0, userFps, "lower distances did not help");
					g_state.holdUntil = now + std::chrono::duration_cast<clock::duration>(
						std::chrono::duration<float>(cfg.futileHoldSec));
					logger::info("Governor: {:.1f} fps with your values vs {:.1f} fps at level {}: distances are not "
					             "the bottleneck, keeping your values for {:.0f}s",
						userFps, lowFps, cfg.maxLevel, cfg.futileHoldSec);
				} else {
					g_state.probing = false;
					g_state.skipWindows = 1;
					WriteLevel(g_state.level);
					logger::info("Governor: {:.1f} fps with your values vs {:.1f} fps at level {}: lower distances help, "
					             "back to level {}", userFps, lowFps, g_state.level, g_state.level);
				}
				g_state.nextProbe = now + std::chrono::duration_cast<clock::duration>(
					std::chrono::duration<float>(cfg.probeIntervalSec));
				return;
			}

			if (fps < target * (1.0f - cfg.downTolerance)) {
				g_state.stableSec = 0.0f;
				if (g_state.level == 0 && now < g_state.holdUntil) {
					return;  // recently shown that lowering distances does not help
				}
				if (++g_state.lowWindows >= cfg.lowWindowsToDrop && g_state.level == cfg.maxLevel &&
					cfg.maxLevel > 0 && now >= g_state.nextProbe) {
					g_state.lowWindows = 0;
					g_state.probing = true;
					g_state.probeLowFps = fps;
					g_state.probeFpsSum = 0.0;
					g_state.probeCount = 0;
					g_state.skipWindows = 1;
					WriteLevel(0);
					logger::info("Governor: still {:.1f} fps at level {}, testing your own values", fps, cfg.maxLevel);
					return;
				}
				if (g_state.lowWindows >= cfg.lowWindowsToDrop && g_state.level < cfg.maxLevel) {
					if (g_state.lastChangeWasRaise && sinceChange < 20.0f) {
						g_state.upgradeDelay = std::min(g_state.upgradeDelay * 2.0f, cfg.maxUpgradeDelaySec);
						logger::info("Governor: last raise did not hold, next raise waits {:.0f}s", g_state.upgradeDelay);
					}
					SetLevel(g_state.level + 1, fps, "below target");
				}
			} else if (fps >= target * (1.0f - cfg.upTolerance)) {
				g_state.lowWindows = 0;
				g_state.stableSec += cfg.evalIntervalSec;
				if (sinceChange > 300.0f) {
					g_state.upgradeDelay = cfg.upgradeDelaySec;
				}
				if (g_state.level > 0 && g_state.stableSec >= g_state.upgradeDelay) {
					SetLevel(g_state.level - 1, fps, "stable at target");
				}
			} else {
				g_state.lowWindows = 0;
				g_state.stableSec = 0.0f;
			}
		}

		void SamplerLoop()
		{
			const auto& cfg = Settings::Get().governor;
			const auto  window = std::chrono::duration_cast<clock::duration>(std::chrono::duration<float>(cfg.evalIntervalSec));

			std::vector<float> samples;
			std::uint32_t      lastRunTime = 0;
			auto               nextEval = clock::now() + window;

			for (;;) {
				std::this_thread::sleep_for(50ms);

				auto* timer = RE::BSTimer::GetSingleton();
				const auto now = clock::now();
				if (timer) {
					// Plain 4-byte reads of fields the main thread writes once per frame.
					const auto  pauseCount = *reinterpret_cast<volatile std::uint32_t*>(&timer->pauseCount);
					const auto  runTime = *reinterpret_cast<volatile std::uint32_t*>(&timer->runTimeMS);
					const float dt = *reinterpret_cast<volatile float*>(&timer->realTimeDelta);

					const bool fresh = runTime != lastRunTime;
					lastRunTime = runTime;
					const bool valid = fresh && pauseCount == 0 && dt > 0.001f && dt < 0.5f &&
					                   !g_loading.load() && !g_journalOpen.load() &&
					                   now.time_since_epoch().count() >= g_graceUntil.load();
					if (valid) {
						samples.push_back(dt);
					}
				}

				if (now >= nextEval) {
					nextEval = now + window;
					SKSE::GetTaskInterface()->AddTask([s = std::move(samples)]() { Evaluate(s); });
					samples = {};
				}
			}
		}
	}

	void Start()
	{
		const auto& cfg = Settings::Get().governor;
		if (!cfg.enabled) {
			logger::info("Governor: disabled in ini");
			return;
		}

		std::size_t found = 0;
		for (auto& k : g_knobs) {
			k.setting = FindSetting(k.name);
			if (!k.setting || k.setting->GetType() != RE::Setting::Type::kFloat) {
				logger::warn("Governor: setting {} not found, skipping it", k.name);
				k.setting = nullptr;
				continue;
			}
			found += KnobActive(k);
		}
		if (found == 0) {
			logger::warn("Governor: no settings to control, not starting");
			return;
		}

		CaptureBaseline();
		for (const auto& k : g_knobs) {
			if (KnobActive(k)) {
				logger::info("Governor: controls {} (currently {:.2f})", k.name, k.baseline);
			}
		}
		g_state.upgradeDelay = cfg.upgradeDelaySec;
		g_state.lastChange = clock::now();

		std::thread(SamplerLoop).detach();
		logger::info("Governor: started, target {:.0f} fps{}", cfg.targetFPS, cfg.onlyOnBattery ? " on battery" : "");
	}

	void OnLoadingScreen(bool a_open)
	{
		g_loading = a_open;
		if (!a_open) {
			const auto grace = std::chrono::duration_cast<clock::duration>(
				std::chrono::duration<float>(Settings::Get().governor.postLoadGraceSec));
			g_graceUntil = (clock::now() + grace).time_since_epoch().count();
		}
	}

	void OnJournalMenu(bool a_open)
	{
		g_journalOpen = a_open;
		SKSE::GetTaskInterface()->AddTask([a_open]() {
			if (a_open) {
				// Put the user's own values back so a settings save writes those, not ours.
				g_state.suspended = true;
				g_state.probing = false;  // closing the menu reapplies `level`; probe again later
				if (g_state.level != 0) {
					WriteLevel(0);
				}
			} else {
				g_state.suspended = false;
				CaptureBaseline();  // the user may have moved a slider
				if (g_state.level != 0) {
					WriteLevel(g_state.level);
				}
				g_state.skipWindows = 1;
			}
		});
	}
}
