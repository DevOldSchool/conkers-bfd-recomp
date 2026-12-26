// CONKER_SETTINGS_TEST: changes every setting while the game runs (tools/settings_test.py).
#pragma once

#include <cstdint>

namespace conker::settings_test {

// Once a game frame, on the game thread. Does nothing without the variable.
void frame(uint32_t frame);

}  // namespace conker::settings_test
