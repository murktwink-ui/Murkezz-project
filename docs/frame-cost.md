# Frame phase timer

An optional stopwatch for the phases of one picture, in `engine/core/frame_timer.h` and `engine/core/frame_timer.cpp`.
It stays off unless asked for, so the game renders exactly as before.

## Switching it on

Two switches, both developer only:

- Command line: start the game with `sacred.exe -frame-timer`.
- In the game, press `F12` (only in manual play, not in autopilot or showcase). The switch prints
  `Bildphasen-Messung: an` or `Bildphasen-Messung: aus` to the log.

Both switches are listed in `kNoControl` in `tests/test_launcher.cpp`, the list of options the game accepts without
taking control of it away from the player.

## Where the lines land

The phase lines go into the game log, `sacred.log` next to the program (`app/main.cpp`, `engine/core/log.h`). When the
program folder is read only (for example under `Program Files`), the log is in `%APPDATA%\re-sacredgold` instead
(`engine/core/folders.h`). The debugger output carries the same lines.

## Reading a line

Every two seconds the timer prints one line with the average milliseconds per frame of the window, one number per
phase:

```
Bildphasen (ms/Bild, 128 Bilder): sammeln 1.20 boden 9.40 schatten 0.50 skin 2.10 figuren 18.30 effekte 1.00 ausgabe 2.20
```

| Phase | German name | What it covers |
|---|---|---|
| Collect | `sammeln` | gathering the objects of the frame: actor models, texture trims, craters, net frame (`GameShell::draw_game`) |
| Ground | `boden` | `WorldScene::render`, floor, walls and statics |
| Shadows | `schatten` | `SceneModel::draw_shadow` |
| Skinning | `skin` | `SceneModel::pose`, `pose_blend` and `pose_from_world` |
| Actors | `figuren` | one drawn actor or object, `WorldScene::draw_entry` (counted once per object, so the value is per object, not per frame) |
| Effects | `effekte` | lights and effects before and after the world light (`GameShell::draw_world`) |
| Present | `ausgabe` | `Renderer::end_frame`, swap of the picture |

Nested phases are accounted exclusively: the time of a child is taken from its parent, so the sum over the seven
phases is the frame time and no work is counted twice. `figuren` therefore holds only the drawing of an object itself,
its pose time shows under `skin`, its shadow under `schatten`.

## What it costs

When off, `FramePhase` is one boolean test on entering and leaving a phase, no clock is read, no counter is touched
and nothing is printed. When on, the timer reads `steady_clock` per phase and prints every two seconds; expect the
printing frame to be a little slower, the averages themselves stay comparable.
