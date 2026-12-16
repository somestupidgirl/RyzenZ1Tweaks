#pragma once

namespace ProcessTuning
{
	// Call from SKSEPlugin_Load, which runs on the game's main thread.
	void Apply();

	// True when the device runs on the charger (or the status is unknown).
	bool OnACPower();
}
