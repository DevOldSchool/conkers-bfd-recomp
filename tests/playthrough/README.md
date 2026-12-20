# Playthrough tests

Run `python3 tools/playthrough.py` after a change. It starts one subchapter
per chapter and a two-player local deathmatch. Run the whole plan before a
release or after changing shared engine code.

From the repository root, with the normal patches and regenerated code
(see [building on Linux](../../docs/building-linux.md) or
[macOS](../../docs/building-macos.md)) and a US ROM available to the build,

```sh
cmake -S . -B build/host -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCONKER_RENDERER=null
cmake --build build/host
python3 tools/playthrough.py all --jobs 3
```

The runner uses the same ROM lookup as [regress.py](../regress/README.md).
Pass `--rom PATH` or set `CONKER_ROM` if the ROM is elsewhere. Use
`--binary PATH` for a different standalone executable. No personal save,
controller, debug reports or second machine are needed.

| Command after `python3 tools/playthrough.py` | What it runs |
| --- | --- |
| `all --list` | Print the walkthrough order and guide objectives without a ROM |
| `quick` | Default sample of ten checks |
| `entry` | All 62 CHAPTERS selections, each from a new process |
| `spooky` or `spooky-mr-barrel` | One chapter or one specific selection |
| `story` | Fresh New Game through Scaredy Birdy, then a separate ending through credits |
| `local` | Two controllers in each of the seven MULTI modes |
| `online` | Two real processes per mode using the network protocol over loopback |
| `local-heist online-heist --keep` | Compare the two Heist runs and retain their logs |
| `all` | All 78 checks |

The game runs muted at 30 fps with fixed steps. Offline runs request 16x
speed. Each online match takes about 150 seconds at normal speed.
`--jobs` counts cases, so three simultaneous online cases use six processes.
Every process gets an empty working profile. The runner discards saves,
memory dumps, keys and copied ROMs. It keeps a JSON result list and a Markdown
summary in a new directory under `build/playthrough/` and returns a nonzero
status on failure. Failed cases keep diagnostic logs there. Keep those private.

## What a pass means

* **Opening** selects New Game with no save, watches the opening through the pub
  and the walk home, then steers around the fence to Birdy. It skips dialogue,
  uses both context pads and checks event progression through event 1 status 3
  and the player's final position. The pub and title both use scene 29.
  A second process gets only the freshly written EEPROM and must load
  directly into Hungover with events 0–3 complete and jump training active.
* **Entry** exercises the actual menu. A synthetic EEPROM slot sets just the
  page bits so the game can construct its own replay state. A memory sample
  checks the menu corner and both cursor indices before confirmation. The
  first destination and a subsequent event transition have to match. Two
  subchapters that share a scene can have different cursor and event checks.
  A probe runs 600 frames from confirmation. Most try movement and jumping,
  some skip dialogue with L first, and the underwater probes press B and hold A.
  They require player displacement or a specific sequence of exits. Three
  scripted starts use scene and event checks without a movement requirement.
  Motion can include scripted movement. It does not prove the objective.
* **Ending** enters End Cutscene via CHAPTERS, follows the arena, throne,
  pub and restart sequence, and requires event 199 to be set again on return.
  This does not beat the alien.
* **MULTI** selects each mode, joins player two and checks the mode byte,
  map, two views, both player blocks and both players' motion. Deathmatch
  checks independent aim inputs. Race is sampled early because the racers
  can leave the course. These tests cover match setup and play, not winning.
* **Online** uses a random session token, LAN-only mode and no router port
  mapping. The guest joins 127.0.0.1. Each machine supplies its own input
  before network delay. The runner requires the guest's Start press, every
  merged input from frames 1–4500 and all 150 periodic state samples to agree.
  It compares the same game memory range as [net-test](../../tools/net-test/README.md)
  and ignores each machine's local VI count. A gap on both peers fails too.

The [route table](story.csv) is in menu order. Its `route` column follows
the [N64 walkthrough by Nemesis and Pyro Vesten](https://gamefaqs.gamespot.com/n64/196973-conkers-bad-fur-day/faqs/10888),
including the returns to Windy after Barn Boys and Uga Buga. The game's
[US menu and scenes](../../docs/scenes.md) define the names, `page` unlock bit
and start scene. The observed entry `event` and `status` can differ from that
bit. `exits` lists the next scenes in decimal, including scene zero.
`objective` is the goal for a deeper recording. Only the checks described
above count as automated coverage.

## Turn a good play session into a regression test

Use a standalone RT64 build and a new private directory per take. Record
one difficult objective at a time to keep failures local. For example,

```sh
python3 tools/playthrough.py --binary build/rt64/ConkersBadFurDayRecompiled \
    --record build/routes/haybot --unlocked
python3 tools/playthrough.py --replay build/routes/haybot
```

Choose Barn Boys → Haybot Wars in CHAPTERS, play through the fight and
continue until the next checkpoint, then close the game normally. Omit
`--unlocked` for a continuous run from an empty save. Recording is muted,
skips the boot logos and uses a disposable profile. Leave settings unchanged.
Record offline with one controller and the same build options throughout.
Use the executable outside a macOS app bundle so the game keeps the test
working directory.

The recording keeps `pad.log` and `expected.json`. Review the latter for
the expected transitions and objectives, then confirm the replay passes
on the known-good build before using it elsewhere. Only replay trusted
files. Replay checks the frame of every scene change, event status transitions
from 1 or 2 to 3, and player position every 300 frames and at the end
(within 25 game units). A change in timing can invalidate a recording even
if the game is still playable. Investigate the first difference before
replacing a reference. Repeating an incomplete playthrough only proves it
still reaches the recorded point.

## CI and remaining release checks

`python3 tests/playthrough/test_runner.py` runs without the ROM on pull
requests. The protected ROM workflow runs the full suite on main and manual
builds alongside the existing report-based cases. Only summary text enters
the job summary. The workflow does not fetch private recordings.

Keep manual review for graphics, audio, feel, platform differences, real
network conditions and unrecorded objectives. The isolated starts bypass
progression gates. They cannot establish a continuous 100% run, all cash,
later save continuity, lobby discovery, reconnects or long-session stability.
Use the existing [targeted regressions](../regress/README.md) for save
restores and [network harness](../../tools/net-test/README.md) for network
faults and rejoining.
