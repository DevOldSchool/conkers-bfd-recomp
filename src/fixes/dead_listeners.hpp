// The listener a view had before src/fixes/dead_listeners.cpp gave it another's.
#pragma once
#include <array>
#include <cstdint>

namespace conker::dead_listeners {

using Listener = std::array<uint32_t, 7>;  // a D_80041F68 entry

// The view's own listener if its player is out of lives and it was replaced this frame, or nullptr.
const Listener* own(int view);

}  // namespace conker::dead_listeners
