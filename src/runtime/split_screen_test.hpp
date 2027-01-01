// CONKER_SPLIT_SCREEN_TEST: sets up what a split-screen match rarely shows (tools/split_screen_test.py).
#pragma once

#include <cstdint>

#include "recomp.h"

namespace conker::split_screen_test {

// Once a game frame, on the game thread. Does nothing without the variable, or in a build for players.
void frame(uint8_t* rdram, recomp_context* ctx);

// Whether the variable is set, in a build that reads it.
bool running();

}  // namespace conker::split_screen_test
