# LarpCity Speedometer

A speedometer and tachometer for GTA VI under [LarpCity](https://github.com/larpcity/larp), drawn inside the game's own picture, so it shows in screenshots and recordings and works in HDR.

![Tuner theme](hud/tuner-mockup.png)
![Muscle theme](hud/muscle-mockup.png)

- speed in mph with a digital readout and a compass heading
- tachometer with the current gear
- vehicle condition bar beside the speedometer
- two looks (tuner, muscle), each with its own tachometer scale and red zone
- every dial can be moved, resized or hidden in game with the number pad

## Needs

- LarpCity (the larp runner)
- a script hook: [ViceHook](https://github.com/0x000NULL/vicehook) 0.9.0 or newer, or [VISE](https://github.com/letilav0/VISE) 0.5.0 or newer. Never put a second `ViceHook.dll` beside one you already have (VISE brings its own).

## Install

Put the files in your LarpCity folder (the one that contains `bin` and `mods`) like this:

```
mods\SpeedoHUD.dll            draws the dials
mods\Speedometer.asi          reads the game (ViceHook loads this one)
bin\plugins\Speedometer.asi   the same file (VISE loads this one)
mods\speedo\hud.ini
mods\speedo\hud.bin
mods\speedo\themes\
```

Both copies of `Speedometer.asi` can stay: only one ever runs. The mod also loads on a script hook that offers only part of ViceHook's functions.

## Arrange the dials in game (number pad, Num Lock on)

| Key | Does |
|---|---|
| `*` | arrange mode on / off (the layout is saved when you turn it off) |
| `/` | switch between the speedometer and the tachometer |
| `8 4 6 2` | move |
| `+ -` | bigger / smaller |
| `5` | back to the default place and size |
| `0` | show / hide |

## Settings (`mods\speedo\hud.ini`)

| Key | Meaning |
|---|---|
| `background` | 0-100, how solid the dial plates are |
| `nits` | brightness of white in HDR |
| `needle` | needle colour, RRGGBB |
| `tach_max`, `tach_red` | the tachometer's scale and where its red zone starts (x1000 rpm); these belong to the look in `hud.bin` |

To change the look, copy `themes\<name>.bin` over `hud.bin` and copy the values from `themes\<name>.ini` into `hud.ini`.

## Good to know

- The tachometer and gear read the game's own values on game version Xbox Series 1.0.2.1. On any other version the tachometer is worked out from speed (a six-gear estimate), automatically.
- The game only has revs from idle to limit, not real rpm per car. The numbers on the tachometer are part of the look; the needle reaches the red at the game's real rev limit.
- Revving while standing still does not show: the game only works that out for the engine sound.
- The mod only reads from the game. It never changes game state.

## Build

Needs Visual Studio 2022 (C++), and Python 3 with Pillow and NumPy for the artwork.

1. Get ViceHook's SDK and put it in `sdk\` (`sdk\inc\*.h`, `sdk\lib\ViceHook.lib`).
2. `python tools\make_hud_atlas.py hud` makes the artwork (`hud\<theme>.bin`).
3. `build.cmd` builds `Speedometer.asi` (reads the game), `build-hud.cmd` builds `SpeedoHUD.dll` (draws) and the test bench.

| Path | What |
|---|---|
| `src\Speedometer.cpp` | ViceHook script: speed, condition, heading, revs and gear |
| `src\SpeedoHUD.cpp` | the renderer, hooked into the game's D3D12 swap chain |
| `src\SpeedoShared.h` | the block of memory the two share |
| `tools\make_hud_atlas.py` | draws the dial artwork for each theme |
| `test\hudtest.cpp` | bench that runs the renderer without the game |

## Licence

MIT, see [LICENSE](LICENSE).
