// The pause menu's SAVE and LOAD signs (src/enhancements/pause_save), lettered with Rare's own
// letters from the game's other green signs.
#pragma once

#include <array>
#include <optional>

#include "enhancements/sharp_menus/menu_art.hpp"

namespace conker::pause_signs {

enum Sign { kSave = 0, kLoad = 1 };
enum Variant { kUnlit = 0, kLit = 1 };

// The signs at the game's size: the left and right 32x32 tiles, as stored for the game to load.
struct Signs {
    std::array<menu_art::StoredTile, 2> tiles[2][2];  // [sign][variant]
};

// Made from the ROM on first use; null if its signs are not what they should be.
const Signs* get();

// A sign at 4x (256x128), unlit and lit, for the sharper menus' texture pack. Made anew each time.
std::optional<std::array<menu_art::Image, 2>> large(Sign sign);

} // namespace conker::pause_signs
