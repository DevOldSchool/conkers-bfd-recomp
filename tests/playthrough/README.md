# Playthrough tests

Run `python3 tools/playthrough.py` after a change. It starts one subchapter
per chapter, takes shortcuts through all three Hungover sections, and
plays a two-player local deathmatch. Run the whole plan before a release
or after changing shared engine code.

From the repository root, with the normal patches and regenerated code
(see [building on Linux](../../docs/building-linux.md) or
[macOS](../../docs/building-macos.md)) and a US ROM available to the build,

```sh
cmake -S . -B build/host -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCONKER_RENDERER=null \
    -DCONKER_RECOMPILED_OPT=-O2 -DCONKER_SCRIPTED_INPUT=ON
cmake --build build/host
python3 tools/playthrough.py all --jobs 3
```

`-O2` for the game code takes a little longer to build and replays about 30%
faster than the default, with the same result on every frame.
`CONKER_SCRIPTED_INPUT` makes a test build, which the online matches need. A
player's build has no built-in way to script input online, and everything
offline runs on it too.

The runner uses the same ROM lookup as [regress.py](../regress/README.md).
Pass `--rom PATH` or set `CONKER_ROM` if the ROM is elsewhere. Use
`--binary PATH` for a different standalone executable. No personal save,
controller, debug reports or second machine are needed.

| Command after `python3 tools/playthrough.py` | What it runs |
| --- | --- |
| `all --list` | Print the walkthrough order and guide objectives without a ROM |
| `quick` | Default sample of 32 checks |
| `game` | The whole story in order, New Game to the title after the credits, in 26 parts |
| `whole-game` | The whole story in one unbroken run, New Game to the credits, with teleports to shorten the travel |
| `whole-game --route long` | The same run with normal movement throughout and no teleports |
| `hungover` | Select Scaredy Birdy once and play through Pan Handled and Gargoyle to Windy |
| `hungover --route long --watch` | Watch the same route with normal movement and audio |
| `hungover --route quick --cutscenes keep` | Shorten travel and play the full cutscenes |
| `mrs-bee --route quick` | Meet Mrs Bee, skip the uphill journey and carry the hive back |
| `mrs-bee --route long --cutscenes keep` | Walk both ways and watch the complete reward sequence |
| `dung-beetles --route long --watch` | Complete Mrs Bee, shoot the beetles and enter Barn Boys |
| `teleport` | Meet Birdy and use both pads, skipping cutscenes as early as the game allows |
| `teleport --cutscenes keep` | Same shortcut with all seven cutscenes playing in full |
| `teleport-pan-handled` | Answer the tutorials, stun and collect the key, unlock the door and leave |
| `teleport-pan-handled --cutscenes keep` | Same shortcut with the door cutscene in full |
| `teleport-gargoyle` | Knock the gargoyle off the bridge, use the switch and exit to Windy |
| `teleport-gargoyle --cutscenes keep` | Same shortcut with all nine scripts playing in full |
| `entry` | All 62 CHAPTERS selections, each from a new process |
| `spooky` or `spooky-mr-barrel` | One chapter or one specific selection |
| `marvin --route long --cutscenes keep --watch` | Walk to the gate and feed Marvin three times |
| `mad-pitchfork --route long --watch` | Lure Frankie into the hay, then make the high jump |
| `sunny-days --route long --watch` | Gather the five swarms and collect both cash stacks |
| `barry-co --route long --watch` | Cross the beams, defeat three bats and free Frankie |
| `buff-you --route long --watch` | Mount Frankie, fight the giant haystack and enter Haybot Wars |
| `haybot-wars --route long --watch` | Ride Frankie, strike Haybot three times and reach the flood |
| `frying-tonight --route long --watch` | Clear six live wires, collect the barn cash and return to the farmyard |
| `slam-dunk --route long --watch` | Dunk in the bucket, collect the cash and open Poo Cabin in Windy |
| `bats-tower --route quick` | Play Mrs Catfish through Blast Doors with travel shortcuts |
| `bats-tower --route long` | Play the same stretch with normal movement and recorded skips |
| `pisstastic --route quick` | Defeat the fire imps and boiler, escape the bullfish and return to Windy |
| `pisstastic --route long` | Play the same three sections using the recorded movement |
| `sloprano --route quick` | Play all of Sloprano and climb The Bluff to Uga Buga |
| `drunken-gits --route long` | Play Drunken Gits through Mugged with the recorded movement |
| `raptor-food --route quick` | Feed the raptors, beat Buga and take shortcuts back to Windy |
| `raptor-food --route long` | Play the same stretch with the recorded movement |
| `poo-cabin --route quick` | Play Poo Cabin, Pruned, Yee Haa! and the sewers through Great Balls of Poo |
| `clangs-lair --route quick` | Cross Clang's lair with the helmet and come out at Pisstastic |
| `wasps-revenge --route long` | Clear the wasps' nest and return to Windy |
| `mr-barrel --route quick` | Ride the barrel, meet Mr Death and reach the Count's mansion |
| `count-batula --route quick` | Feed the Count until the zombies arrive |
| `zombies --route long` | Collect the keys, leave the mansion and reach Power's Off |
| `powers-off --route long` | Shut down the barrier, cross the beach and get through Casualty Dept. |
| `casualty-dept --route long` | Hold the machine gun nest, rescue Rodent, bring down the tower and beat the Experiment |
| `countdown --route long` | Beat the lasers and reach the beach |
| `peace-at-last --route long` | Leave the beach, play the Heist and return to the title |
| `story` | All supported story route variants, New Game through Scaredy Birdy and a separate ending through credits |
| `local` | Two controllers in each of the seven MULTI modes |
| `online` | Two real processes per mode using the network protocol over loopback |
| `local-heist online-heist --keep` | Compare the two Heist runs and retain their logs |
| `all` | All 152 checks, including both modes of each shortcut |

Headless tests run muted at 30 fps with fixed steps. Offline headless runs request 16x
speed. Each online match takes about 150 seconds at normal speed.
`--jobs` counts cases, so three simultaneous online cases use six processes.
Every process gets an empty working profile. The runner discards saves,
memory dumps, keys and copied ROMs. It keeps a JSON result list and a Markdown
summary in a new directory under `build/playthrough/` and returns a nonzero
status on failure. Failed cases keep diagnostic logs there. Keep those private.

## The whole game

```sh
python3 tools/playthrough.py game --jobs 3
```

`game` is the regression check to run after a change. It plays every section
once, in story order, with the quick route wherever there is one. Each part
after the opening starts from CHAPTERS in its own process, so they can run
side by side and one failure does not hide the others.

```sh
python3 tools/playthrough.py whole-game
python3 tools/playthrough.py whole-game --route long
```

`whole-game` plays the same story in one process, from New Game to the credits,
with no save and no CHAPTERS. Cash, lives and finished events carry over from
section to section. The long route walks everywhere. The quick route is 294
teleports past walking and waiting, and takes 60% of the long one's inputs. It
skips the opening film. Failed attempts are left out of both: the missed shots
at Clang's letter wheel, the two failed tries at taming the raptor, the wasted
drink and rock men in Rock Solid, the lost lava race, the first death as the bat
and the first try at the canyon in It's War. So are pause menus left open. Where
a jump or a cut puts the enemies or props somewhere else, the section was played
again to suit: the dung beetles, the cheese run, the Haybot fight, the poo
balls, the cogs, the raptor ride, the corn boss, the rock men in the club and
the villagers Count Batula wants. Both die once on purpose, in the lava
race, to cover Gregg's first visit. Neither route skips the final film:
skipping it with L counts as a death, which leads back to the boss, or to a
game over on the last life. What is left is mostly fights, rides and waits for
the game itself. Both replay as fast as the machine allows, so give them a
quiet one. `all` leaves both out. Run them before a release. A failure names
the first room, event or 10-second waypoint that differs from the good run.

Apart from the opening film, both routes visit the same rooms, finish the same
story events and pick up the same cash, including the stacks at the top of The
Bluff and on the Windy ledge.

Add `--watch` to see either route in a window with sound, and move about in it
with the number keys. The window's title says which sub-chapter it is in.

```sh
python3 tools/playthrough.py whole-game --route quick --watch
python3 tools/playthrough.py whole-game --route long --watch
```

| Key | What it does |
| --- | --- |
| 1 | Next sub-chapter |
| 2 | Start of this sub-chapter, or the one before in its first three seconds |
| 3 | Pause |
| 4 | Play, at normal speed |
| 5 | Back about ten seconds, up to three minutes in all |
| 6 | Faster without sound: x2, x4, x8, then normal again |
| 7 | One frame, then pause |
| 8 | Mark this spot, listed when the window closes and kept in `marks.txt` |
| 9 | Smooth motion on or off |

Smooth motion is the game's FRAME INTERPOLATION: it draws pictures in between, up
to the display's rate, so a 60 Hz display shows 60 fps. The game still runs at 30
fps. The recordings have one input for each of those frames, so they cannot play
in the game's own 60 fps mode.

A jump puts a snapshot of the same run in place, so it goes on exactly as it
would have. Every headless `whole-game` run writes them, about 80 MB a route,
under `build/playthrough/stops/`. They hold game memory: never commit or share
them. A sub-chapter without one is reached by playing fast up to it. A run that
was moved or closed early is reported as watched, not checked.

The two routes share one file, `whole-game.xz`, written and read by
[whole_game.py](../../tools/whole_game.py). They are made from separate
recordings, with some fights and walks played by a script. To make each
recording's inputs fit in the longer run, the file also puts back what the game
had when it was recorded: the random seed, clocks, blink timers, health, camera,
sound position and Conker's movement, which corrects drifts of up to 80 units
in his position. Only what the game does not already have right is stored, so
the file fits the repository's 2 MB limit. It never sets an event, an item or
cash. His health is the
recording's in each section, so this run does not show that a player's would
last. Cutscenes are skipped where the recording skipped them.

The parts of `game` do not carry cash, lives and other state over, and
CHAPTERS skips these walks:

* Marvin to Mad Pitchfork, Mad Pitchfork to Sunny Days and Sunny Days to Barry + Co
* Slam Dunk to Poo Cabin, and Bullfish's Revenge to Sloprano
* The Bluff to Drunken Gits
* across Windy to Wasps' Revenge and to Mr Barrel

Most sections after Barn Boys are recordings. Their quick routes, the
`-quick.pad` fixtures, are the long ones with some of the walking left out.
Each teleport puts Conker further along the path he took, then the clock and
random seed move on to match. Everything he does between them still happens.
Every event and cutscene of the long route must still follow in the same order.

`wasps-revenge`, `drunken-gits`, `zombies`, `powers-off`, `casualty-dept`,
`countdown` and `peace-at-last` have only a long route. Every shortcut tried
in them but `zombies`, which was not tried, changed a later fight or race, and
the recorded inputs then missed. Shortening them needs steering that reacts to
the game, as the Hungover and Barn Boys routes have.

## Continuous Hungover route

```sh
python3 tools/playthrough.py hungover --route quick --watch
python3 tools/playthrough.py hungover --route long --watch --cutscenes keep
```

Travel and cutscenes are independent. The defaults are `--route quick` and
`--cutscenes skip`. Quick uses nine same-scene teleports between interactions.
Long steers the stick toward landmarks relative to the camera, swims, climbs,
jumps and hovers without test teleports. The game still moves Conker during
its own scripted sequences. Both runs select the first row once and require
the ordered scene path 41 → 46 → 41 → 24 → 6 after leaving the menu.

Both check the two pads, lessons, lever and doors, moving key, Gargoyle
conversation and pan strike, switch, and Windy entrance. The key can move
differently between runs. The runner follows its live position, presses B
and requires an unlinked rise after a swing, attachment to Conker, and the
return from the key room. It allows up to 900 gameplay inputs for this.
The route uses US fixed-step timings. A changed script duration or camera
can require updating the landmarks, input timing or memory samples.

`--watch` uses the standalone RT64 executable under `build/rt64` unless
`--binary` supplies another path. It opens one window and requests normal
speed with SDL audio from boot. Accelerating a fixed-step menu can produce
sound faster than the device plays it. Use `--keep` to inspect the five-second
audio queue statistics in `run.log`. These cannot verify perceived sync.

## Windy and the map unlock

`mrs-bee` starts at Windy → Mrs Bee. It supports the same `--route`,
`--cutscenes` and `--watch` options as Hungover. Quick makes one placement
on the approach to the hive. Teleporting with the hive can leave it behind.
Both routes check that the hive stays near Conker at two points on the way
back, event 10 completes, and cash increases by $100.

`dung-beetles` continues after route 4 (Mrs Bee) and before route 5 (Marvin).
It uses one CHAPTERS selection. Both travel modes walk to the B pad, equip
the slingshot, answer the lesson and use camera feedback to aim and press Z.
The check requires shots at all four targets, events 20, 19, 21 and 22,
the transition through scene 24 to scene 12, completion of The Experiment,
and Feed Marvin becoming active at the farmyard entrance. Skip mode lets
the short setup for The Experiment finish and skips the following film.
This route ends before feeding Marvin.

`marvin` starts at Barn Boys → Marvin. Quick uses four placements to reach
the conversation and the three approaches to the cheese pen. Long walks
the whole route. Both use stick and B inputs to chase moving cheese and
carry it back through the jumping boxes. Each trip must stun, pick up and
hand over the same piece. The final script and event 45 must complete.
Use `marvin-quick marvin-long` to run all four combinations. Changing the
cutscene timing of a raw recording can change where the boxes and cheese
are when its fixed inputs play.

`mad-pitchfork` starts at Barn Boys → Mad Pitchfork. Quick places Conker
near the platform once. Long runs and jumps there. Both steer toward the
nearest remaining hay enemy and jump on Frankie's thrust animation.
The check requires eight enemies cleared, victory (event 60), the high
jump follow-up (event 49) and the landing. Use
`mad-pitchfork-quick mad-pitchfork-long --jobs 4` for both cutscene modes.

`sunny-days` starts at Barn Boys → Sunny Days. Quick shortens the travel
between interactions. Long navigates the farmyard and climbs the tower
without placements. The runner checks that all five different swarms
target Conker before delivery and requires two separate $100 increases.
Both routes bounce on the sunflower and hover to the last stack. The test
ends only after event 57 and the second payment.

`barry-co` starts at Barn Boys → Barry + Co. Quick uses four placements.
Long walks the beams and jumps to the slingshot platform. Both time B
from each bat’s dive, aim at the rope and drop down to Frankie. The test
checks the three bats disappear, the slingshot is equipped, events 62–64
complete and Frankie reaches the floor. Run both cutscene modes with
`python3 tools/playthrough.py barry-co-quick barry-co-long --jobs 4`.

`buff-you` starts at Barn Boys → Buff You. Quick moves Conker closer to
Frankie once. Long walks from the chapter spawn. Both jump onto Frankie,
chase the giant haystack and attack with B. If Conker gets knocked off,
he returns to Frankie and jumps back on. The test requires mounted attacks,
the floor collapse, event 67 and the starting position in Haybot Wars.
Run all four variants with
`python3 tools/playthrough.py buff-you-quick buff-you-long --jobs 4`.

`haybot-wars` uses one placement at Frankie in quick mode. Both routes
lure Haybot to the three pipes, circle during missile volleys and jump
to hit the exposed button. Each damage sequence starts with a short
unskippable animation. A win requires all three hits and event 67.

`frying-tonight` starts in the flooding arena. Both routes climb to the
first slingshot pad. Quick shortens the trip to the upper pad and the
flipper cash. Long climbs and hovers between platforms. The runner checks
all six wires disappear, the escape and cash events fire and Conker
returns to the farmyard.

`slam-dunk` continues beyond the bucket. Quick places Conker near the
roof, the descent rope and the tunnel. Long climbs both ropes, avoids
the flying enemies and walks around the bridge. Both routes must collect
$100 in the lower passage, exit to Windy once, open Poo Cabin and reach
the next conversation. The test ends outside the cabin.

Run all twelve combinations with

```sh
python3 tools/playthrough.py haybot-wars-quick haybot-wars-long \
    frying-tonight-quick frying-tonight-long slam-dunk-quick slam-dunk-long --jobs 2
```

### Bats Tower

Both routes select Mrs Catfish once. They check the introductions, Barry’s
Mate and the cash separately, all three cog handoffs, the crank, dogfish,
combination, Blast Doors and the handoff to Clang’s Lair. Quick uses
teleports between interactions and one pan swing per cog. Use
`--cutscenes keep` on quick to play the extended sequences.

Long replays the original movement, including retries and timed L presses.
Changing the timing changes the bat and cog encounters, so long currently
supports only the recorded skips. The shared `bats-tower.pad` fixture stores
one line per controller change with duration in frames, hexadecimal buttons
and both stick pairs. No local recording directory or save is required.

### Pisstastic through Bullfish’s Revenge

Run both cases with `python3 tools/playthrough.py pisstastic-quick pisstastic-long --jobs 2`.
Each selects Pisstastic once. The quick case uses nine travel shortcuts in the
boiler room. Conker still slams all four switches, hits the boiler and rolls
both balls. Long uses the original movement throughout. Both use the recorded
skip timing because changing it alters the initial fire imp encounter.
Full cutscenes are currently unsupported for these two cases.

The shared `pisstastic.pad` ends on the return to Windy. Both tests check the
inside-safe cash, bullfish escape and final reward before accepting that exit.
Rebuild the executable for the quick case. Its teleport and steering files
use absolute input frames during offline trace replay.

`clangs-lair` plays the stretch between Blast Doors and Pisstastic, from the
helmet across the dark water to Pisstastic's boiler room.

### Poo Cabin and Sloprano

`poo-cabin` starts at the cabin after Slam Dunk and ends at the way down to
Bats Tower. `sloprano` plays the whole chapter, the fans and The Bluff, and
ends on the way into Uga Buga.

### Uga Buga

`drunken-gits` selects Drunken Gits once and plays through Sacrifice, Phlegm,
Worship, Rock Solid, Bomb Run and Mugged into the arena. It keeps the
recording's missteps, including two lost lava races. The take also held a long start-menu pause. The test leaves most of it out and moves
the game's clock and random seed on by the same amount, as if it had waited.
The club's bouncers follow the music, so changing the length of that cut
changes Rock Solid.

`raptor-food` selects Raptor Food once and plays Buga the Knut and the way out
of the volcano. Quick keeps the whole fight and uses five shortcuts for the
walk back to Windy. Long uses the recorded movement throughout.

These cases use the recorded skip timing, so full cutscenes are unsupported.

### Spooky

`wasps-revenge`, `mr-barrel`, `count-batula` and `zombies` each select their
chapter once and play a take with its own movement and skip timing. They have
no full-cutscene mode yet. `zombies` leaves out a
start-menu pause the same way `drunken-gits` does.

The mansion's camera follows the drawn picture, which the headless executable
does not have. `zombies` therefore opens a muted 4:3 game window, as recorded,
and uses `build/rt64` unless `--binary` names another executable. In widescreen
more of the mansion is in view and the zombies act differently.

```sh
python3 tools/playthrough.py wasps-revenge mr-barrel count-batula --jobs 2
python3 tools/playthrough.py zombies-long
```

These fixtures have three more columns, the mouse's motion (`-` while it is
free) and controller 1's recorded control settings, since aiming uses both.

### It's War

`powers-off` selects Power's Off once and plays TNT, The Assault, Sole
Survivor and Casualty Dept. It stops at the machine gun nest. The take's
start-menu pause is left out. `casualty-dept` starts over at Casualty Dept.
and plays the nest, Saving Private Rodent, Chemical Warfare, The Tower,
Little Girl and The Experiment. It keeps the recording's game over in the
tank section, after which it chooses The Tower from CHAPTERS and goes on.
`countdown` starts at the lasers and ends on the beach. It leaves out the
recording's two failed attempts by moving the clock and random seed on.

### Heist

`peace-at-last` selects Peace At Last! once and plays The Windmill's Dead,
Enter The Vertex and The Vault, then the ending back to the title. The
recorded skip timing also skips the start of the ending. The separate `ending` check watches it.

### Continuing a recording

To continue a trusted Mrs Bee recording
in the same game session, use a fresh output directory.

```sh
python3 tools/playthrough.py --binary build/rt64/ConkersBadFurDayRecompiled \
    --continue-from build/routes/windy-mrs-bee-01 --record build/routes/windy-dung-beetles-01
```

Wait for the original take to finish playing, then take control, unlock the
path and close the game after the result is visible. The new recording
includes the original inputs and the live continuation. It inherits the
initial profile and plays the original cutscenes exactly as recorded. The
runner checks the prefix on close. The built-in check runs without the take.

## What a pass means

* **Scaredy Birdy shortcut** goes through CHAPTERS → Hungover → Scaredy Birdy. The
  headless game uses the debug menu's same-scene teleport to place Conker
  near Birdy and each pad. Short stick inputs cross the conversation and
  tutorial triggers. Landing directly on the first pad misses the tutorial.
  B presses still have to work. The test requires the correct menu selection,
  all three placements, scripts 1–7 in order, actual skip fades in `skip`
  mode and none in `keep`, events 0, 2, 3 and 1 finishing in order and a
  final position on the second pad. It bypasses most travel and cannot
  catch a blocked path between the stops. The full walking route remains
  in `opening`.
* **Pan Handled shortcut** starts at the second Hungover row. It skips
  the climb, pulls the lever and checks both door panels open before using the normal entrance to the key room (scene 46).
  The two interactive tutorials need A presses even with early skips.
  The test checks the player state seen during each lesson and after the
  responses. It uses B to hit the moving key, checks that the key leaves
  the ground, and walks over to pick it up. A second sample must show the
  key attached to Conker. The test then approaches the door with the key.
  It checks the door cutscene, completed events 4, 5 and 8, and the exit
  back to scene 41. The door events can complete inside the room even if
  Conker never exits. This test covers the effect of the responses. It
  cannot tell whether the text or button icons were drawn correctly.
* **Gargoyle shortcut** walks into the conversation, swings the pan and
  checks that the gargoyle falls from the bridge. It skips the jumps to
  the switch and back. Conker must still use the switch and walk out.
  Event 6 finishes during the conversation. Placing Conker near the exit
  can get him to Windy without solving the puzzle. The test requires
  events 6, 7 and 192 in order, the throne room sequence (scene 24) and
  the correct arrival position in Windy (scene 6).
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
    --record build/routes/haybot --unlocked --cutscenes skip
python3 tools/playthrough.py --replay build/routes/haybot
python3 tools/playthrough.py --replay build/routes/haybot --cutscenes keep
```

Choose Barn Boys → Haybot Wars in CHAPTERS, play through the fight and
continue until the next checkpoint, then close the game normally after
control returns. Play at your usual pace. You can skip manually or let
the game handle it. Avoid unnecessary waits during gameplay because those
inputs are preserved. Omit
`--unlocked` for a continuous run from an empty save. Recording plays audio,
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

### Check a new take

Run all three replay checks together on a headless build. Each uses a
separate temporary profile. Reduce `--jobs` if resources are limited.

```sh
python3 tools/playthrough.py --replay build/routes/haybot --cutscenes all --jobs 3 --keep
```

This runs recorded timing, early skips and full scenes independently.
It checks the recorded route and does not establish that a new objective
was achieved. With `--keep`, the exact replay writes a compact JSON
`recording-recorded/route.log` alongside the detailed logs. It lists
scene changes, completed events, script starts, sampled player positions
every 60 frames and button holds (start frame, duration, buttons).
Times are one-based game frames. For new continuations this summary starts
at `live_start`, while verification still covers the complete take.

### Cutscene timing

Use `--cutscenes` with a named story route, `--record`, `--replay` or any one teleport shortcut.
Rebuild the standalone RT64 and headless binaries after updating the runner.

| Mode | Recording | Replay |
| --- | --- | --- |
| `recorded` (default for takes) | Capture your inputs, including manual skips | Use the original inputs and exact timing checks |
| `skip` (default for shortcuts) | Press L as soon as the script starts | Ask for skips as soon as scripts start |
| `keep` | Suppress L during scripts | Let scripts finish without skipping |

The game decides when it can skip. Short scripts may play through. The
runner reports how many scripts actually started a skip fade. `--keep`
retains logs and has no effect on cutscenes. Boot logos are still skipped.
The fixed opening, ending, entry and multiplayer tests keep their own inputs.

New takes include cutscene boundaries in `expected.json`. Exact replay also
compares the script numbers, start and end frames and skip outcomes. For an older take,
a timed replay first runs and verifies the exact take to find its boundaries.
It leaves the original files untouched. The runner removes only the inputs
inside the recorded cutscenes and pauses the gameplay input cursor while the
game runs each script. L presses during gameplay are preserved. The tests
use the game's active story script on the frame where it samples input.
They do not infer cutscenes from silence or the player's button timing.

For a timed replay, the runner checks script identities and their start
points in the gameplay inputs, scene and completed event order, and player
position every 300 gameplay frames and at the end. In retimed runs the two
Windy triggers on the approach to the B pad (6/5 and 6/21) and the farmyard
transition (24/21) allow one input of variation. Exact replay still checks
the original frame numbers. New Game has two valid
openings. Keeping it must include the pub and the walk home. Skipping it
must go directly from the throne to Hungover. The runner checks those paths
separately, including the start of training, and resumes comparison at
wake-up.

In Gargoyle, skipping the pan hit and the throne room also skips their
follow-up scripts. Full playback requires scripts 11 → 9 in scene 41 and
22 → 8 → 9 → 10 in scene 24, with no gameplay between parts of either
sequence. The runner compares the next playable input after each sequence.
Other route changes caused by a skip can fail the comparison. Check the
original take before accepting a new route. A take stopped mid-script
can still be replayed exactly. Use a complete take to switch timing.

## Local only, and remaining release checks

No CI workflow runs these tests. Run them on your own machine:
`python3 tests/playthrough/test_runner.py` needs no ROM, and
`python3 tools/playthrough.py all --jobs 3` needs the ROM and the headless build.

Keep manual review for graphics, audio, feel, platform differences, real
network conditions and unrecorded objectives. The isolated starts bypass
progression gates. They cannot establish a continuous 100% run, all cash,
later save continuity, lobby discovery, reconnects or long-session stability.
Use the existing [targeted regressions](../regress/README.md) for save
restores and [network harness](../../tools/net-test/README.md) for network
faults and rejoining.
