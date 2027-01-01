# Game regression cases

*For maintainers.* Most cases start from debug reports (pause saves from play), which are kept in a
private folder, so only `boot-title` and `runtime-guards` run with nothing but your ROM; CI runs the
whole set on `main`. A pull request does not need them to pass locally.

`tools/regress.py` runs the headless (null) build through the cases in `cases/` and checks that our
fixes to the game still hold. It needs the ROM, so CI runs it only in the ROM build
(`.github/workflows/rom-build.yml`, on pushes to main), which gets the ROM and the reports from a
private repository.

```bash
cmake -S . -B build/host -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCONKER_RENDERER=null
cmake --build build/host
CONKER_REGRESS_DATA=/path/to/regress tools/regress.py --without-fix
```

The whole set takes about two minutes with 6 jobs (`--jobs`). Name cases to run only those
(`tools/regress.py scenes resume-checkpoint/scene27`); `tools/regress.py list` lists them. Each run is
in `build/regress/<case>/` (`run.log`, `env.txt`, `input.log`), and the summary is in
`build/regress/summary.md`.

On macOS, run the Windy comparison, pickup decay and sprite state checks
from the repository root without a ROM. The test also covers Smooth, the
online bypass and a simulated restore of the sprite slot.

```bash
D=$(mktemp -d)
rt=lib/N64ModernRuntime
c++ -std=c++20 -O2 -fno-strict-aliasing -Wl,-dead_strip -Isrc -Isrc/runtime \
    -I$rt/N64Recomp/include -I$rt/librecomp/include -I$rt/ultramodern/include \
    -I$rt/thirdparty -I$rt/thirdparty/concurrentqueue -I$rt/thirdparty/sse2neon \
    tests/frame_rate.cpp -o "$D/timing" && "$D/timing"
```

## How a case runs

- It starts from boot, or from a debug report: the pause save the debug menu's SAVE DEBUG REPORT
  writes. The game loads it at frame 300 and restores the scene (`CONKER_SAVE_CHECK` with
  `CONKER_SAVE_CHECK_PLAY=1`). Frames in a case count from the frame the restore finished.
- Input is a replay (`CONKER_FRAME_INPUT_REPLAY`) made from the case's presses, with
  `CONKER_FIXED_STEP=1`, so the run depends on the input only. `CONKER_TEST_SPEED=8` runs it at 8 times
  real time, which the fixed step makes the same run.
- `CONKER_TEST_EXIT_AT` ends it at the case's last frame. A run that ends earlier crashed; one that
  does not end in time hung.
- Values are read from the game's memory at given frames (`CONKER_STATE_DUMP_FRAMES`). Log lines
  are matched. With `"deterministic"` the case is run twice and the state hashes must agree.
- The null build has no window, so `CONKER_TEST_ASPECT=16:9` gives the game a widescreen picture to
  work for (the culling and the sky depend on it).

The `frame-rate` cases run at 60 fps. They check the timing of blinks, tail wags, idle fidgets,
expressions, the opening rain, the ambient sound timer, camera cuts, actor timers, vertex effects,
jumping after leaving a ledge, C-button release, particle gravity, bee steering, aiming, zoom and
tank movement. The Vertex lobby case checks which retraces actually call the random function
before the script decides whether to play a sound. Use
`tools/regress.py frame-rate --without-fix` to run both variants.
For comparisons with 30 fps, double the frame numbers and input durations **after** restore
and keep total mouse travel the same. The runner caches the restore frame separately at each rate.

## Showing a case can see its bug

A case with `"without_fix"` names how to run the game without the fix, usually
`CONKER_TEST_OFF=<name>` (`src/runtime/test_off.hpp`). With `--without-fix` that run must FAIL: a
case that still passes is reported as BLIND. A new fix that has a case should get a `test_off` name
for this, at the one place that makes the fix:

| name | turns off |
|---|---|
| `sky_vertices` | the larger sky vertex buffers and the tile check (reports `sky buffer overrun` instead) |
| `resume_camera_distance` | the saved camera distance put back on resume |
| `resume_checkpoint` | the saved checkpoint (scene, entrance) put back on resume |
| `resume_actor_link` | the actor link (+0x65) mapped to the restored slots |
| `mouse_camera` | the mouse turning the third-person camera |
| `60fps_steps` | holding discrete updates for the next 30 Hz step, new actor setup and C-button release |
| `60fps_velocity` | sharing the updated velocity between two retraces for particles, raindrops and bees, and holding horizontal shake direction |
| `60fps_windy` | the 30 Hz random test for sounds 204 and 205 in Windy |
| `60fps_vertex` | the 30 Hz random test in the Vertex lobby script |
| `60fps_ambient` | the 30 Hz countdown and trigger for sounds 108–110 |
| `60fps_sight` | scaling the sight's stick response for a single retrace |
| `60fps_damping` | adjusting per-frame damping factors, including the tank's return to neutral |
| `60fps_mouse` | converting mouse travel to an aiming rate at 60 fps |
| `shadow_fences` | all fence shadow fixes, restoring the game's projection across the entire panel |
| `fence_projection` | Conker's same-side projection, leaving open panels entirely unshadowed |
| `dead_listeners` | giving a multiplayer view out of lives another view's ears (no case: see tools/split_screen_test.py) |

A switch the debug menu has can be turned off by name instead (`"without_fix": {"switches":
{"CONSISTENT CONTROLS": 0}}`).

## The reports

Reports are pause saves from play, so they stay out of this repository: they are in `reports/` of the
private folder `CONKER_REGRESS_DATA` names. `tools/regress.py add-report <report folder>` copies one there. The game checks a report's
folder name (`scene<N>-<date>-<time>`), so the copy keeps it.

## Adding a case

Write `cases/<name>.json` (the format is at the top of `tools/regress.py`). Pick the frames and
values from the run that shows the bug, then check both ways:

```bash
tools/regress.py <name> --without-fix --keep
```

`--keep` keeps the memory dumps, which `tools/regress.py`'s `Dump` class reads:
`python3 -c "import sys; sys.path.insert(0, 'tools'); import regress; print(regress.Dump(path).read('scene'))"`.

## What is covered

| case | checks |
|---|---|
| `boot-title` | boot to the title (scene 29) with the intro skipped; two runs of the same input match |
| `runtime-guards/*` | each untrusted-memory guard stops the game; the snapshot self-test refuses tampered snapshots |
| `scenes/*` | 36 scenes load from a report and play 30 s in 16:9 with no crash, hang, heap damage or sky overrun |
| `sky-vertex-overflow` | scene 6 in 16:9, camera turning: the sky stays inside its buffers (308 of 304 without the fix) |
| `resume-camera-distance` | scene 6's saved camera distance (901) comes back, not the zone's 530 |
| `resume-checkpoint/*` | the save's checkpoint survives a resume in scenes 25, 27 and 65 |
| `resume-actor-link/*` | scene 60's giant bat keeps to Batula's perch after a resume |
| `consistent-controls/*` | the controls of recordings made before the right stick aimed everything (no `right_stick_aims` in `port_flags`): the shotgun's twin-stick aim (right stick, mouse, left stick walking, D-pad steps), INVERT AIM, the mounted gun and the slingshot aiming up with the stick up; the story tank's turret (C buttons the right stick's way, the mouse) and sight; the Uzis' B-pad jump aimed with the right stick in Heist |
| `right-stick/*` | the controls as they are now: the right stick aiming the launcher, the mounted gun, the slingshot and R's look (and the left stick not), turning Conker with the shotgun out and the camera; up on the stick swimming and flying up; aiming slower through a zoomed sight, and at the N64's speed with SLOW ZOOM AIM off; the mouse wheel zooming sights; INVERT CAMERA, SWIMMING and FLYING |
| `multi-controls/*` | a MULTI match (scene 48, reached through the menus from boot): the right stick and the mouse turn the player and camera, R's look aims up with the stick up |
| `mouse-camera` | the mouse turns the third-person camera 0.15 degrees a pixel |

Input reaches a case as the game's input record (right stick, mouse and INVERT AIM included), so
what the SDL input layer does before the record is not covered: the camera's C-left/C-right swap on
foot, the CONTROLS page's button remapping, keyboard bindings. Nor yet in a MULTI match: the
knives and the launcher's scope (they need a weapon picked up), TANK (locked on the saves we have:
a fresh save offers scenes 45, 52, 48, 26 and 63), and the grenade on D-pad down.

A boot start can script the menus: `"start": {"boot": true, "input": [...], "at": 2700}` plays its
presses from boot (the MULTI door and mode menu, as `multi-controls.json` does), and the case's
frames count from `at`. Under the fixed step the menus take the same frames every run.
`"eeprom": "<report>"` boots with that report's save instead of a fresh one.

For projected shadows, `tests/shadow_receivers.cpp` checks the receiver selection, camera side,
texture masks and clipping without a ROM. On RT64, replay the same single-player report and
input with each switch above and with both fixes enabled. Try the wooden fence by the water in
Hungover, the gate by the scarecrow field, the grille inside the barn and the graveyard ironwork.
Keep Conker still and move the camera across the panel. From the far side the result should match
`CONKER_TEST_OFF=fence_projection`. On Conker's side, when the light casts his shadow toward
the panel, only the visible rails, bars and posts should darken. Check the gaps over several
poses. Turn the gate in both directions and check again from both sides. The shadow should
follow the bars after the gate draws, leaving Conker and the grass at the joint untouched.
Ground, solid walls, slopes and horizontal grates should match the original game.

Headless runs cannot check fixes in the RT64 renderer and its patches (they need the GPU build
and screenshots), or drawing fixes that the null build only shows as display lists (level
visibility, seams, the Heist alcove, the weapon rack, shadows). `tools/save_check.py` still checks
the save/load restore over the whole report corpus, and `tools/net-test` the online play.
