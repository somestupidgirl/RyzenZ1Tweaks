#pragma once

// Adaptive quality governor: holds a target frame rate by scaling the distance settings that the
// in-game Display menu sliders control (actor/object/item/grass/light fade). The sliders change
// these values live, so the governor can too, without hooking the renderer.
namespace Governor
{
	void Start();  // after kDataLoaded

	// Menu events, any thread.
	void OnLoadingScreen(bool a_open);
	void OnJournalMenu(bool a_open);
}
