// Turns RT64's exact textured rects on and off from a display list.
#pragma once

#include "recomp.h"

namespace conker {

// G_SPNOOP with RT64_EXACT_RECTS (rt64-exact-rects.patch): RT64 draws textured rects at their exact
// edges until it is turned off. FilterHD also smooths a pack's texture drawn smaller than its own
// size (rt64-filtered-rects.patch). Returns the display list past it.
constexpr uint32_t kExactRects = 0xE03C7A11;
enum class ExactRects : int32_t { Off = 0, On = 1, FilterHD = 2 };

inline gpr write_exact_rects(uint8_t* rdram, gpr list, ExactRects mode) {
    MEM_W(0, list) = static_cast<int32_t>(kExactRects);
    MEM_W(4, list) = static_cast<int32_t>(mode);
    return list + 8;
}

}  // namespace conker
