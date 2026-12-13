# LarpCity Speedometer

## Overview

LarpCity Speedometer is a native HUD mod for GTA VI running under [LarpCity](https://github.com/larpcity/larp). It renders an analog speedometer and tachometer directly into the game's D3D12 swap chain back buffer, so the HUD is composited with the frame rather than layered on top as a separate overlay window.

The mod has two components:

- **`Speedometer.asi`** is a script-hook plugin. It polls vehicle telemetry through script natives and reads engine RPM and gear from the game's engine objects in memory.
- **`SpeedoHUD.dll`** is the renderer. It hooks DXGI swap chain creation and `Present`, and draws the HUD with its own D3D12 pipeline in both SDR and HDR10 (PQ) output.

The two exchange state through a shared memory mapping. The mod is read-only with respect to the game: it does not write game memory or change game state.

## Features

- **Speedometer**: analog dial in mph with a digital readout and compass heading.
- **Tachometer**: engine RPM (normalized idle to limiter) and current gear read from game memory on game build Xbox Series 1.0.2.1. On other builds it falls back to a simulated six-speed model derived from vehicle speed.
- **Condition indicator**: arc gauge for vehicle health beside the speedometer.
- **Themes**: `tuner` and `muscle` dial faces, generated as texture atlases.
- **In-game layout editor**: each cluster can be moved, scaled, reset or hidden with the number pad; the layout persists to `hud.ini`.
- **Configuration** via `mods\speedo\hud.ini`: dial plate opacity (`background`), HDR paper white (`nits`), needle colour (`needle`).
- **Script-hook compatibility**: late-bound ViceHook API, so it loads under ViceHook and under VISE's ViceHook compatibility layer.
- **Fault isolation**: a fault in the render path disables the HUD for the session instead of taking the game down (reason logged to `mods\speedo\hud.log`).

### Layout editor keys (number pad, Num Lock on)

| Key | Action |
|---|---|
| `*` | toggle edit mode (layout is saved on exit) |
| `/` | select speedometer / tachometer |
| `8 4 6 2` | move |
| `+` `-` | scale |
| `5` | reset to default |
| `0` | show / hide |

## How to Install / Requirements

### Requirements

- LarpCity (the larp runner)
- A script hook: [ViceHook](https://github.com/0x000NULL/vicehook) 0.9.0+ **or** [VISE](https://github.com/letilav0/VISE) 0.5.0+
- Real RPM and gear require game build Xbox Series 1.0.2.1

### Which download

| Your setup | Download |
|---|---|
| No script hook installed (no `ViceHook.dll` in `mods` or `bin`) | [Releases](https://github.com/Miatafreak-LC-Mods/LarpSpeedometer/releases): `LarpSpeedometer-1.0.2-with-ViceHook.zip` |
| ViceHook already installed (`mods\ViceHook.dll`) | [Releases](https://github.com/Miatafreak-LC-Mods/LarpSpeedometer/releases): `LarpSpeedometer-1.0.2.zip` |
| VISE already installed (`bin\ViceHook.dll`, `bin\vise_core.dll`) | [Releases](https://github.com/Miatafreak-LC-Mods/LarpSpeedometer/releases): `LarpSpeedometer-1.0.2.zip` |

Do not install the `with-ViceHook` package alongside an existing ViceHook or VISE install. Two `ViceHook.dll` modules in one process conflict.

### Install

1. Close the game.
2. Extract the zip into the LarpCity root directory (the one containing `bin` and `mods`), merging with the existing folders.
3. Launch the game. The HUD appears when you enter a vehicle.

Installed files:

```
mods\SpeedoHUD.dll            renderer
mods\Speedometer.asi          telemetry plugin (loaded by ViceHook)
bin\plugins\Speedometer.asi   same plugin (loaded by VISE)
mods\speedo\                 hud.ini, hud.bin, themes
```

Both plugin copies can remain; a named mutex ensures only one instance runs.

### Troubleshooting

- `mods\speedo\hud.log`: renderer start-up and swap chain hook status.
- `mods\ViceHook.log` or `vise.log`: lines prefixed `Speedometer:` report plugin start-up.
- VISE support has passed a load test only and has not yet been verified in game.

## Upcoming Features

- Per-theme tachometer scale and redline (implemented in source, not yet in a release).
- Automatic theme selection per vehicle, based on the vehicle's class, era and specialist type.
- Additional dial themes.

## Building from Source

Requires Visual Studio 2022 (C++) and Python 3 with Pillow and NumPy.

1. Place the ViceHook SDK in `sdk\` (`sdk\inc\*.h`, `sdk\lib\ViceHook.lib`).
2. `python tools\make_hud_atlas.py hud` generates the theme atlases (`hud\<theme>.bin`).
3. `build.cmd` builds `Speedometer.asi`; `build-hud.cmd` builds `SpeedoHUD.dll` and the offline render test (`test\hudtest.cpp`).

## License

MIT, see [LICENSE](LICENSE).
