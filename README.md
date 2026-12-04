# gtavi-train-driver

> **⚠️ Experimental, not working yet.** Boarding a train doesn't work reliably so far. Earlier versions crashed the game (attaching you to the train, and teleporting next to a far moving train); both are removed. Expect bugs.

Drive the trains in GTA VI **story mode** on PC, running under **ReVIctory only**, as an SHVI plugin.

## Keys

| Key | Action |
|---|---|
| **J** | Go to the nearest train (within 60 m) and get in. Press again to get out |
| **W** / **S** | Faster / slower (keep holding S to reverse) |
| **Space** | Brake |
| **H** | Whistle |

The speed eases toward what you ask, so a long train doesn't jump. A small panel at the bottom of the screen shows the speed.

## How it works

The game has no native here to spawn a train by name, so the plugin uses one already running. It turns on ambient trains at start.

1. J finds the nearest train. It matches the known train models, or asks `IS_THIS_MODEL_A_TRAIN`. Metro cars are skipped: they have no seats.
2. If it's farther than `reach` (60 m), the screen tells you to get closer. Otherwise you're put beside it once. A train with no seats is given up on.
3. The train's own driver is moved out of the seat.
4. The plugin tries the driver's seat, then `TASK_WARP_PED_INTO_VEHICLE`, then any free seat. If none takes you, the screen says so.
5. Once you're in, W/S/Space set `SET_TRAIN_CRUISE_SPEED` and `SET_TRAIN_SPEED` every frame.

## Requirements

- Your own copy of the GTA VI Xbox Series build (PE timestamp `1794606036`), story mode only.
- ReVIctory with SHVI hosted start, for example the `victory.exe` in [GTAVI-FOV-Wheel.zip](https://github.com/ChuangHoward902/gta6-fov-wheel/releases/latest). Stock ReVIctory, VIctory, victory-amd and Darner don't load SHVI plugins.
- ScriptHook VI core (`shvi_core.dll`) with a `shvi\plugins\` folder.

## Install

1. Build it (see Build below). There's no release yet, since it isn't working.
2. Copy `train_driver.asi` into `shvi\plugins\`.
3. Copy `train_driver.example.ini` there too, renamed `train_driver.ini`.
4. `shvi\shvi.log` shows `train_driver: ready.` Every boarding step is logged (`train_driver:`).

## Settings (`train_driver.ini`, `[train]`, re-read every ~5 s)

| Key | Default | Meaning |
|---|---|---|
| `key` | `J` | Board / leave (a letter or a virtual-key number) |
| `max_kmh` | `120` | Top speed forward |
| `reverse_kmh` | `30` | Top speed backwards |
| `accel` | `2.5` | km/h per 0.1 s while W or S is held |
| `brake` | `8` | km/h per 0.1 s while Space is held |
| `reach` | `60` | Farthest train J will take you to, in metres (5-150) |
| `stations` | `0` | 1 = the train still stops at stations |
| `hud` | `1` | Speed panel on screen |

## Build

```
cmake -S . -B build-shvi -G "Visual Studio 18 2026" -A x64 -DSHVI_SDK=<path to SHVI SDK>
cmake --build build-shvi --config Release
```

Output: `build-shvi/shvi/plugins/train_driver.asi`.

## License

MIT. This project is not affiliated with or endorsed by the game's publisher or developer.
