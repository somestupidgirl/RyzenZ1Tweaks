#include "Settings.h"

#include <SimpleIni.h>

namespace Settings
{
	namespace
	{
		Root g_root;
	}

	const Root& Get()
	{
		return g_root;
	}

	void Load()
	{
		constexpr auto path = L"Data/SKSE/Plugins/RyzenZ1Tweaks.ini";

		CSimpleIniA ini;
		ini.SetUnicode();
		if (ini.LoadFile(path) < 0) {
			logger::warn("RyzenZ1Tweaks.ini not found, using built-in defaults");
		}

		const auto b = [&](const char* a_section, const char* a_key, bool& a_value) {
			a_value = ini.GetBoolValue(a_section, a_key, a_value);
		};
		const auto f = [&](const char* a_section, const char* a_key, float& a_value) {
			a_value = static_cast<float>(ini.GetDoubleValue(a_section, a_key, a_value));
		};
		const auto i = [&](const char* a_section, const char* a_key, int& a_value) {
			a_value = static_cast<int>(ini.GetLongValue(a_section, a_key, a_value));
		};

		auto& r = g_root;
		b("General", "bDebugLogging", r.debugLogging);

		auto& p = r.process;
		b("Process", "bDisablePowerThrottling", p.disablePowerThrottling);
		b("Process", "bHonorTimerResolution", p.honorTimerResolution);
		b("Process", "bTimerResolution1ms", p.timerResolution1ms);
		b("Process", "bMainThreadNoThrottle", p.mainThreadNoThrottle);
		i("Process", "iPriorityClass", p.priorityClass);
		p.priorityClass = std::clamp(p.priorityClass, 0, 2);

		auto& g = r.governor;
		b("Governor", "bEnabled", g.enabled);
		b("Governor", "bOnlyOnBattery", g.onlyOnBattery);
		f("Governor", "fTargetFPS", g.targetFPS);
		f("Governor", "fEvalIntervalSec", g.evalIntervalSec);
		f("Governor", "fDownTolerance", g.downTolerance);
		f("Governor", "fUpTolerance", g.upTolerance);
		i("Governor", "iLowWindowsToDrop", g.lowWindowsToDrop);
		f("Governor", "fUpgradeDelaySec", g.upgradeDelaySec);
		f("Governor", "fMaxUpgradeDelaySec", g.maxUpgradeDelaySec);
		f("Governor", "fPostLoadGraceSec", g.postLoadGraceSec);
		i("Governor", "iMaxLevel", g.maxLevel);
		f("Governor", "fStepPerLevel", g.stepPerLevel);
		f("Governor", "fMinScale", g.minScale);
		f("Governor", "fMinGain", g.minGain);
		i("Governor", "iProbeWindows", g.probeWindows);
		f("Governor", "fProbeIntervalSec", g.probeIntervalSec);
		f("Governor", "fFutileHoldSec", g.futileHoldSec);
		b("Governor", "bActorFade", g.actorFade);
		b("Governor", "bObjectFade", g.objectFade);
		b("Governor", "bItemFade", g.itemFade);
		b("Governor", "bGrassFade", g.grassFade);
		b("Governor", "bLightFade", g.lightFade);
		g.targetFPS = std::clamp(g.targetFPS, 15.0f, 240.0f);
		g.evalIntervalSec = std::clamp(g.evalIntervalSec, 0.5f, 10.0f);
		g.downTolerance = std::clamp(g.downTolerance, 0.0f, 0.5f);
		g.upTolerance = std::clamp(g.upTolerance, 0.0f, g.downTolerance);
		g.lowWindowsToDrop = std::max(g.lowWindowsToDrop, 1);
		g.upgradeDelaySec = std::max(g.upgradeDelaySec, g.evalIntervalSec);
		g.maxUpgradeDelaySec = std::max(g.maxUpgradeDelaySec, g.upgradeDelaySec);
		g.postLoadGraceSec = std::max(g.postLoadGraceSec, 0.0f);
		g.maxLevel = std::clamp(g.maxLevel, 0, 10);
		g.stepPerLevel = std::clamp(g.stepPerLevel, 0.01f, 0.5f);
		g.minScale = std::clamp(g.minScale, 0.1f, 1.0f);
		g.minGain = std::clamp(g.minGain, 0.0f, 1.0f);
		g.probeWindows = std::clamp(g.probeWindows, 1, 10);
		g.probeIntervalSec = std::max(g.probeIntervalSec, 10.0f);
		g.futileHoldSec = std::max(g.futileHoldSec, 0.0f);

		auto& m = r.memory;
		b("Memory", "bEnabled", m.enabled);
		f("Memory", "fIntervalSec", m.intervalSec);
		i("Memory", "iHighLoadPct", m.highLoadPct);
		i("Memory", "iCriticalLoadPct", m.criticalLoadPct);
		i("Memory", "iMinCommitMB", m.minCommitMB);
		b("Memory", "bTrimOnLoadingScreen", m.trimOnLoadingScreen);
		i("Memory", "iTrimThresholdPct", m.trimThresholdPct);
		f("Memory", "fTrimCooldownSec", m.trimCooldownSec);
		m.intervalSec = std::clamp(m.intervalSec, 1.0f, 60.0f);
		m.highLoadPct = std::clamp(m.highLoadPct, 50, 99);
		m.criticalLoadPct = std::clamp(m.criticalLoadPct, m.highLoadPct, 100);
		m.trimThresholdPct = std::clamp(m.trimThresholdPct, 50, 100);
		m.trimCooldownSec = std::max(m.trimCooldownSec, 0.0f);

		auto& t = r.textures;
		b("Textures", "bEnabled", t.enabled);
		i("Textures", "iMaxSize", t.maxSize);
		t.maxSize = std::clamp(t.maxSize, 256, 16384);

		logger::info("Settings: governor {} (target {:.0f} fps, max level {}), memory monitor {}, priority class {}, "
		             "texture cap {}",
			g.enabled ? "on" : "off", g.targetFPS, g.maxLevel, m.enabled ? "on" : "off", p.priorityClass,
			t.enabled ? std::to_string(t.maxSize) : "off"s);
	}
}
