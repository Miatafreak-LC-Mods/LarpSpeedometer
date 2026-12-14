# LarpCity Speedometer

## Overview

- Native HUD mod for [LarpCity](https://github.com/larpcity/larp): an analog speedometer and tachometer.
- Rendered directly into the game's D3D12 swap chain back buffer, so the HUD is composited with the frame instead of being a separate overlay window.
- Two components that exchange state through a shared memory mapping:
  - `Speedometer.asi`: script-hook plugin. Polls vehicle telemetry through script natives and reads engine RPM from the game's engine objects and the gear from the vehicle's gearbox, both in memory. Loads the renderer from `mods\speedo`.
  - `SpeedoHUD.dll`: renderer. Hooks DXGI swap chain creation and `Present`, and draws with its own D3D12 pipeline (SDR and HDR10 PQ output).
- Read-only with respect to the game: no game memory is written and no game state is changed.

## Features

- **Speedometer**: analog dial in mph, digital readout, compass heading. The dial's range follows the theme (100 to 220 mph).
- **Tachometer**: engine RPM (normalized idle to limiter) and current gear (R in reverse, N at a standstill), read from game memory.
  - Requires game build Xbox Series 1.0.2.1.
  - On other builds it falls back to a simulated six-speed model derived from vehicle speed.
- **Shift light**: seven lamps above the tachometer light in sequence (green, amber, red) over the upper rev range and flash red at the limiter.
- **Start-up sweep**: on entering a vehicle, both needles sweep to the end of the scale and back.
- **Condition indicator**: arc gauge for vehicle health beside the speedometer.
- **Themes per vehicle class**: the dials change with the class of the vehicle you drive (the scanner's Type), each with its own tachometer scale, speedometer range and needle.

  | Class | Theme | Tachometer | Speedometer | Readouts |
  |---|---|---|---|---|
  | Sedan | `sedan` | 0-7, red from 6 | 0-140 mph | LED |
  | SUV | `suv` | 0-6, red from 5 | 0-140 mph | LED |
  | Muscle | `muscle` | 0-6, red from 5 | 0-160 mph | painted |
  | Sport | `sport` | 0-10, red from 8.5 | 0-220 mph | LED |
  | Truck | `truck` | 0-3000 (x100), red from 2500 | 0-100 mph | LED |
  | Pickup | `pickup` | 0-5, red from 4 | 0-120 mph | painted |
  | any other | `hud.bin` (the original `tuner` dials) | 0-8, red from 6.5 | 0-160 mph | painted |

- **LED readouts**: seven-segment speed and gear displays on the themes marked LED; can be forced on or off, colour configurable.
- **Pause aware**: the HUD hides while the game is paused (start menu, map).
- **In-game layout editor**: move, scale, reset or hide each cluster with the number pad; the layout persists to `hud.ini`.
- **Configuration** (`mods\speedo\hud.ini`, read at game start):

  | Key | Values | Meaning |
  |---|---|---|
  | `background` | 0-100 | dial plate opacity (the `sport` theme keeps its yellow face solid) |
  | `nits` | 80-1000 | HDR paper white |
  | `needle` | RRGGBB | needle colour of `hud.bin` |
  | `class_themes` | 1 / 0 | 1: a theme per vehicle class. 0: `hud.bin` on every vehicle (classic) |
  | `class_<number>` | theme name or `none` | which theme a vehicle class uses, for example `class_5=sport` |
  | `led` | `auto` / `on` / `off` | LED readouts: as the theme says, on every vehicle, or never |
  | `led_color` | RRGGBB | LED colour, default `FF281E` |
  | `speed_range` | `auto`, `theme` | `auto`: the speedometer's range follows the vehicle's top speed as the game estimates it. `theme`: each look keeps its own fixed range |
  | `shift_light` | 1 / 0 | shift light above the tachometer |
  | `sweep` | 1 / 0 | needle sweep on entering a vehicle |
  | `speed_max`, `tach_max`, `tach_red` | numbers | scale of `hud.bin`, if you replace its artwork |

  Class numbers known so far: 3 Sedan, 4 SUV, 5 Muscle, 6 Sport, 20 Truck, 29 Pickup. The plugin logs `vehicle model ... class N` each time you enter a vehicle, which gives the number of any other class.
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
- One script hook, either [ViceHook](https://github.com/0x000NULL/vicehook) 0.9.0+ or [VISE](https://github.com/letilav0/VISE) 0.5.0+ (VISE is what [GTA 6 Custom Radio Station](https://github.com/kunaiss/GTA-6-Custom-Radio-Station) installs)
- Real RPM and gear require game build Xbox Series 1.0.2.1

### Which download

The mod needs one script hook: ViceHook **or** VISE (two different script hooks). Pick by what you already have. Downloads are on the [Releases](https://github.com/Miatafreak-LC-Mods/LarpSpeedometer/releases) page.

| Option # | Download | Description |
|---|---|---|
| 1 | `LarpSpeedometer-1.0.10-installer.zip` | **Automatic install.** Detects your setup and installs the right files: the mod only if you already have VISE or ViceHook, or the mod plus ViceHook 0.9.0 if you have no script hook.<br><br>Extract the zip and run `Install-LarpSpeedometer.cmd`. |
| 2 | `LarpSpeedometer-1.0.10.zip` | **Manual install.** Mod only. Use it if you already have VISE (`bin\vise_core.dll`) or ViceHook (`mods\ViceHook.dll`); your script hook is left alone. VISE is what [GTA 6 Custom Radio Station](https://github.com/kunaiss/GTA-6-Custom-Radio-Station) installs. |
| 3 | `LarpSpeedometer-1.0.10-with-ViceHook.zip` | **Manual install.** Mod plus ViceHook 0.9.0. Use it only if you have no script hook. |

Do not use option 3 if you already have VISE or ViceHook: two script hooks conflict.

### Option 1: what the installer does

- Finds the LarpCity folder (or asks for it) and refuses to run while the game is open.
- Menu:
  - **Install or update**: dials that change with the vehicle class. An existing `hud.ini` (settings and layout) is kept.
  - **Classic**: the original dials on every vehicle (`class_themes=0`).
  - **Custom**: three questions (themes per class, LED readouts, background) and writes the answers to `hud.ini`.
  - **Uninstall**.
- Places `Speedometer.asi` where the installed script hook loads it: `bin\plugins` for VISE, `mods` for ViceHook. Everything else goes to `mods\speedo`; the loose `mods\SpeedoHUD.dll` of 1.0.8 and older is removed.
- Removes files that an earlier version of the installer put there and the new version no longer ships. It keeps a list in `mods\speedo\installed-files.txt` and only ever removes files on that list; settings are never removed.
- Only copies files into the LarpCity folder: no downloads, no registry changes, no admin rights. It is a plain-text script; its source is [`installer/Install-LarpSpeedometer.cmd`](installer/Install-LarpSpeedometer.cmd).
- Windows may show a "Windows protected your PC" prompt for a downloaded script (More info > Run anyway). To avoid running a script, use option 2 or 3.

### Options 2 and 3: where the files go

- Extract the zip into the **LarpCity root folder**: the folder that contains `bin` and `mods` (commonly `%LOCALAPPDATA%\CNF-Larp-Community`, or wherever LarpCity was unpacked).
- Let it merge into the existing `bin` and `mods` folders. Resulting layout:

```
<LarpCity root>\
  mods\speedo\                  SpeedoHUD.dll (renderer), hud.ini, hud.bin, themes, README.txt
  mods\Speedometer.asi           telemetry plugin (loaded by ViceHook)
  mods\ViceHook.dll              only in the with-ViceHook zip
  bin\plugins\Speedometer.asi    same plugin (loaded by VISE); not in the with-ViceHook zip
```

- Both copies of `Speedometer.asi` can stay; a named mutex keeps a single instance running. With VISE alone, `mods\Speedometer.asi` is not needed and can be deleted.
- Updating from 1.0.8 or older: delete `mods\SpeedoHUD.dll`. The renderer is now `mods\speedo\SpeedoHUD.dll`, loaded by `Speedometer.asi`.

### Steps

1. Close the game.
2. Option 1: run `Install-LarpSpeedometer.cmd`. Options 2 and 3: extract the zip into the LarpCity root folder.
3. Launch the game. The HUD appears when you enter a vehicle.

### Troubleshooting

- `mods\speedo\hud.log`: renderer start-up and swap chain hook status.
- `mods\ViceHook.log` or `bin\vise.log`: lines prefixed `Speedometer:` report plugin start-up.
- Verified in game with ViceHook 0.9.0, and with VISE 0.5.0 running alongside GTA 6 Custom Radio Station 1.7.3.

## Upcoming Features

- Themes for more vehicle classes (supercar, coupe, van, motorcycle).
- Theme variants by vehicle era.

## Building from Source

- Requires Visual Studio 2022 (C++) and Python 3 with Pillow and NumPy.
- Place the ViceHook SDK in `sdk\` (`sdk\inc\*.h`, `sdk\lib\ViceHook.lib`).
- `python tools\make_hud_atlas.py hud` generates the theme atlases (`hud\<theme>.bin` with `<theme>.ini`); `tuner.bin` is also shipped as `hud.bin`.
- `build.cmd` builds `Speedometer.asi`; `build-hud.cmd` builds `SpeedoHUD.dll` and the offline render test (`test\hudtest.cpp`).

## License

MIT, see [LICENSE](LICENSE).
