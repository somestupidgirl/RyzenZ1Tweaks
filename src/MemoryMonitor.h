#pragma once

// Watches the Ally's shared RAM (system RAM minus the GPU carve-out) and the commit limit, logs
// when pressure changes, and can trim the game's working set at a loading screen when memory is
// nearly full, the one moment a trim does not cost visible hitches.
namespace MemoryMonitor
{
	void Start();
	void OnLoadingScreenOpened();  // any thread
}
