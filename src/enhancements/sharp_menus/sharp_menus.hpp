// Sharper menus: the menus' lettered signs and headings, enlarged from the player's ROM, as a
// built-in RT64 texture pack.
#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace RT64 {
struct FileSystem;
}

namespace conker::memory_pack { class UserTextures; }

namespace conker::sharp_menus {

// Whether the built-in menus pack is wanted (CONKER_SHARP_MENUS, on unless "0").
bool enabled();

// The art is made in two parts, so that what a player sees first does not wait for the rest: the
// title's, with the legal screen's logo and the first menus behind it, then everything else.
enum class Part { Title, Rest };

// An RT64 texture pack, in memory, that replaces the part's tiles with versions four times larger,
// made from the ROM. Null if the ROM's menu art is not where it should be, or if `stop` was set
// before it was done (the game is closing): then only the pictures being made are finished.
std::shared_ptr<RT64::FileSystem> make_pack(Part part, const std::atomic<bool>& stop);

// With CONKER_DUMP_SHARP_MENUS=<dir>, writes both parts to <dir> as one pack (a pack to start from).
void dump_packs(const std::shared_ptr<RT64::FileSystem>& title, const std::shared_ptr<RT64::FileSystem>& rest);

// The user's packs' large skull fitted over the death skull, for packs without a death skull of
// their own: loaded after them. Nothing if it is not wanted or cannot be made.
std::shared_ptr<RT64::FileSystem> pack_death_skull(const memory_pack::UserTextures& packs);

// The menu sign or picture sprite resource `resource` is a tile of, as "GAME1 2/3": its name and
// which tile of it. Empty if it is none of the ones this pack knows. For the object inspector.
std::string sprite_name(int resource);

} // namespace conker::sharp_menus
