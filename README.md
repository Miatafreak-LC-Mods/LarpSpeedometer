# LarpCity Speedometer

## Overview

- Native HUD mod for GTA VI running under [LarpCity](https://github.com/larpcity/larp): an analog speedometer and tachometer.
- Rendered directly into the game's D3D12 swap chain back buffer, so the HUD is composited with the frame instead of being a separate overlay window.
- Two components that exchange state through a shared memory mapping:
  - `Speedometer.asi`: script-hook plugin. Polls vehicle telemetry through script natives and reads engine RPM and gear from the game's engine objects in memory.
  - `SpeedoHUD.dll`: renderer. Hooks DXGI swap chain creation and `Present`, and draws with its own D3D12 pipeline (SDR and HDR10 PQ output).
- Read-only with respect to the game: no game memory is written and no game state is changed.

## Features

- **Speedometer**: analog dial in mph, digital readout, compass heading.
- **Tachometer**: engine RPM (normalized idle to limiter) and current gear, read from game memory.
  - Requires game build Xbox Series 1.0.2.1.
  - On other builds it falls back to a simulated six-speed model derived from vehicle speed.
- **Condition indicator**: arc gauge for vehicle health beside the speedometer.
- **Themes**: `tuner` and `muscle` dial faces, shipped as texture atlases.
- **In-game layout editor**: move, scale, reset or hide each cluster with the number pad; the layout persists to `hud.ini`.
- **Configuration** (`mods\speedo\hud.ini`):
  - `background`: dial plate opacity, 0-100
  - `nits`: HDR paper white
  - `needle`: needle colour, RRGGBB
- **Script-hook compatibility**: late-bound ViceHook API; loads under ViceHook and under VISE's ViceHook compatibility layer.
- **Overlay coexistence**: swap chain hooks chain correctly with other overlays that hook `Present` (verified with VISE).
- **Fault isolation**: a fault in the render path disables the HUD for the session instead of crashing the game (reason in `mods\speedo\hud.log`).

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

### Which zip

| Your setup | Download from [Releases](https://github.com/Miatafreak-LC-Mods/LarpSpeedometer/releases) |
|---|---|
| **No script hook installed** (no `ViceHook.dll` in `mods` or in `bin`) | `LarpSpeedometer-1.0.3-with-ViceHook.zip` |
| **ViceHook already installed** (`mods\ViceHook.dll` exists) | `LarpSpeedometer-1.0.3.zip` |
| **VISE already installed** (`bin\ViceHook.dll` and `bin\vise_core.dll` exist, e.g. from a radio mod installer) | `LarpSpeedometer-1.0.3.zip` |

- Do **not** install the `with-ViceHook` zip on top of an existing ViceHook or VISE install. Two `ViceHook.dll` modules in one process conflict.

### Where the files go

- Extract the zip into the **LarpCity root folder**: the folder that contains `bin` and `mods` (commonly `%LOCALAPPDATA%\CNF-Larp-Community`, or wherever LarpCity was unpacked).
- Let it merge into the existing `bin` and `mods` folders. Resulting layout:

```
<LarpCity root>\
  mods\SpeedoHUD.dll             renderer
  mods\Speedometer.asi           telemetry plugin (loaded by ViceHook)
  mods\speedo\                  hud.ini, hud.bin, themes, README.txt
  mods\ViceHook.dll              only in the with-ViceHook zip
  bin\plugins\Speedometer.asi    same plugin (loaded by VISE); not in the with-ViceHook zip
```

- Both copies of `Speedometer.asi` can stay; a named mutex keeps a single instance running.

### Steps

1. Close the game.
2. Extract the correct zip into the LarpCity root folder.
3. Launch the game. The HUD appears when you enter a vehicle.

### Troubleshooting

- `mods\speedo\hud.log`: renderer start-up and swap chain hook status.
- `mods\ViceHook.log` or `bin\vise.log`: lines prefixed `Speedometer:` report plugin start-up.
- Verified in game with ViceHook 0.9.0, and with VISE 0.5.0 running alongside the GTA 6 Custom Radio mod.

## Upcoming Features

- Per-theme tachometer scale and redline.
- Automatic theme selection per vehicle, based on the vehicle's class, era and specialist type.
- Additional dial themes.

## Building from Source

- Requires Visual Studio 2022 (C++) and Python 3 with Pillow and NumPy.
- Place the ViceHook SDK in `sdk\` (`sdk\inc\*.h`, `sdk\lib\ViceHook.lib`).
- `python tools\make_hud_atlas.py hud` generates the theme atlases (`hud\<theme>.bin`).
- `build.cmd` builds `Speedometer.asi`; `build-hud.cmd` builds `SpeedoHUD.dll` and the offline render test (`test\hudtest.cpp`).

## License

MIT, see [LICENSE](LICENSE).
