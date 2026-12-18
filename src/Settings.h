#pragma once

// Values read once at plugin load from Data/SKSE/Plugins/RyzenZ1Tweaks.ini.
// The defaults here match the shipped ini, so a missing file behaves the same as an untouched one.
namespace Settings
{
	struct Process
	{
		bool disablePowerThrottling{ true };  // opt SkyrimSE.exe out of Windows EcoQoS throttling
		bool honorTimerResolution{ true };    // keep 1 ms timers precise even when the window is occluded
		bool timerResolution1ms{ true };      // timeBeginPeriod(1) for the life of the process
		bool mainThreadNoThrottle{ true };    // same opt-out for the main game thread itself
		int  priorityClass{ 1 };              // 0 normal, 1 above normal, 2 high
	};

	struct Governor
	{
		bool  enabled{ true };
		bool  onlyOnBattery{ false };
		float targetFPS{ 40.0f };
		float evalIntervalSec{ 2.0f };
		float downTolerance{ 0.08f };     // drop quality when fps < target * (1 - this)
		float upTolerance{ 0.03f };       // count as stable when fps >= target * (1 - this)
		int   lowWindowsToDrop{ 2 };      // consecutive slow windows before dropping a level
		float upgradeDelaySec{ 15.0f };   // stable time needed before raising quality again
		float maxUpgradeDelaySec{ 120.0f };
		float postLoadGraceSec{ 5.0f };   // ignore frame times right after a loading screen
		int   maxLevel{ 4 };
		float stepPerLevel{ 0.15f };      // each level scales the distances by another 15 %
		float minScale{ 0.40f };          // never below 40 % of your own setting

		// At the lowest level and still slow, briefly put the user's values back to see whether the
		// distances cost anything. If fps does not drop by more than minGain, they are not the
		// bottleneck: stay at the user's values for futileHoldSec.
		float minGain{ 0.10f };
		int   probeWindows{ 2 };
		float probeIntervalSec{ 120.0f };
		float futileHoldSec{ 300.0f };

		bool actorFade{ true };
		bool objectFade{ true };
		bool itemFade{ true };
		bool grassFade{ false };  // off: grass popping in and out near the player may upset foliage plugins
		bool lightFade{ true };
	};

	struct Memory
	{
		bool  enabled{ true };
		float intervalSec{ 5.0f };
		int   highLoadPct{ 85 };
		int   criticalLoadPct{ 93 };
		int   minCommitMB{ 1024 };        // warn when the system can commit less than this
		bool  trimOnLoadingScreen{ false };  // off: under real pressure the trimmed pages go to the page file and come back as hard faults
		int   trimThresholdPct{ 90 };
		float trimCooldownSec{ 60.0f };
	};

	struct Textures
	{
		bool enabled{ true };
		int  maxSize{ 2048 };  // largest texture side uploaded to the GPU, in pixels
	};

	struct Root
	{
		Process  process;
		Governor governor;
		Memory   memory;
		Textures textures;
		bool     debugLogging{ false };
	};

	const Root& Get();
	void        Load();
}
