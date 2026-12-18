#pragma once

// Texture size cap: textures larger than iMaxSize are uploaded from a smaller mip level. On the
// Ally the GPU has no memory of its own, so every byte saved here is system RAM the game gets back.
namespace TextureCap
{
	// Hooks the renderer's ID3D11Device::CreateTexture2D. Safe to call repeatedly; it installs once,
	// as soon as the renderer has created its device. Returns true once installed.
	bool TryInstall();

	// Writes the running totals to the log.
	void LogSummary(const char* a_when);
}
