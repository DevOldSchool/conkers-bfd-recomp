// Controls for watching a replay (tools/playthrough.py whole-game --watch): the number keys pause it and
// move between its sub-chapters. A move puts a snapshot of the same replay in place (runtime/snapshot.hpp),
// so the run goes on from there as it would have. Offline with CONKER_FIXED_STEP=1 only.
//
//   1 next sub-chapter      2 this sub-chapter again, or the one before when it has only just begun
//   3 pause                 4 play, at normal speed
//   5 back ten seconds      6 faster (x2, x4, x8, then normal), without sound
//   7 one frame             8 mark this spot in marks.txt
//   9 frame interpolation on or off: 60 fps or more to look at, the same 30 fps replay underneath
//
// CONKER_REPLAY_CONTROLS=<folder> turns them on. Its stops.txt names the sub-chapters, a line each:
// "<input> <name>". Beside it the game keeps a snapshot of each, <input>.stop: a headless run writes them all
// again, one with a window only those that are missing. A sub-chapter without one is reached by playing fast.
// They hold game memory, so they never go into the repository.
//
// CONKER_REPLAY_KEYS=<when>:<key>[,...] presses keys by script, in that order: <when> is an input number, or
// +<ms> after the press before, which also works while paused.
#pragma once

#include <cstdint>
#include <string>

#include "recomp.h"

namespace conker::replay_controls {

// Whether the variable is set and the run can take the controls.
bool enabled();

// A number key, from the window's thread.
void press(int key);

// Often, from the window's thread: the timed presses of CONKER_REPLAY_KEYS.
void update();

// On the game thread at the start of each frame, where a snapshot can be taken. `input` is the replay's input
// about to be played, `last` its last. Holds the game while paused. True once a snapshot was put in place.
bool frame(uint8_t* rdram, recomp_context* ctx, uint32_t input, uint32_t last);

// For the window's title: where the replay is, or empty.
std::string title();

}  // namespace conker::replay_controls
