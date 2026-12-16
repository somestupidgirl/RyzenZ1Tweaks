# RyzenZ1Tweaks

SKSE64 plugin for Skyrim SE **1.7.104** on the ROG Ally (Ryzen Z1 / Z1 Extreme). It aims for
higher, steadier FPS on the handheld without patching game code, so it does not overlap with
Engine Fixes, SSE Display Tweaks, FPS Stabilizer or Multithreaded Physics NG.

## Features

- **Process power tuning**: opts the game and its main thread out of Windows 11 EcoQoS throttling,
  keeps 1 ms timers precise even when the overlay or Armoury Crate covers the game, and sets
  above-normal priority and normal memory priority.
- **Adaptive quality governor**: measures real frame time and lowers the actor, object, item, grass
  and light fade distances (the in-game Display sliders) in steps to hold `fTargetFPS`. It raises
  them again when there is headroom. Your own slider values are the upper limit, and they are put
  back while the Journal Menu is open so SkyrimPrefs.ini never saves the reduced values.
- **Memory pressure monitor**: logs shared-RAM and commit pressure, warns before the commit limit
  runs out, and can trim the game's working set at a loading screen when memory is nearly full.

Everything is configured in `SKSE/Plugins/RyzenZ1Tweaks.ini`. The log is
`Documents/My Games/Skyrim Special Edition/SKSE/RyzenZ1Tweaks.log`.

## Build

Requires VS 2022 Build Tools, CMake, vcpkg at `C:\Modding\Build\vcpkg` and a CommonLibSSE-NG
checkout with 1.7.x support (`-DCOMMONLIB_DIR=...`).

```
build.cmd
```

Install `build/RyzenZ1Tweaks.dll` and `dist/SKSE/Plugins/RyzenZ1Tweaks.ini` as a mod in MO2.
Requires Address Library for SKSE Plugins.
