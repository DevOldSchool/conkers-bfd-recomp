// The menus' signs and headings are 32x32 RGBA32 tiles (src/enhancements/sharp_menus/menu_art.cpp),
// drawn unfiltered, so at high resolutions they show as blocks. This enlarges each lettered sign
// and heading, the joystick, the speakers and the pause menu's digits four times with straight,
// clean edges (redraw.cpp), and hands the tiles to RT64 as a texture pack in memory,
// keyed by the hash RT64 computes for each tile as the game loads it (TMEMHasher). Tiles drawn
// side by side are enlarged together, so no seams show between them. The button prompts and the
// multiplayer heads, player pieces and skulls are enlarged too, with the multiplayer menus' other icons
// and two of the small statistics icons; the rest are left as they are: they lose their detail when
// enlarged.
//
// The speech and thought bubbles are not menu art but come from the same resources. They are soft
// round shapes, drawn filtered, and are enlarged with Super-xBR (kBubbles below).
//
// The pause menu's SAVE and LOAD signs (src/enhancements/sharp_menus/pause_signs.cpp) are made at
// four times the size with the others, and keyed by the hash of the game-size tiles the pause
// menu draws.
//
// RT64 loads PNG replacements without mipmaps, so four times suits the menus' sizes at common
// resolutions better than more. CONKER_DUMP_SHARP_MENUS=<dir> writes the pack's files to <dir>;
// packs in conker-recomp-data/texture_packs load after this one and win where they replace the
// same tiles. CONKER_SHARP_MENUS=0 leaves the menus as they are.
#include "enhancements/sharp_menus/sharp_menus.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "hle/rt64_application.h"
#include "platform/user_textures.hpp"
#include "common/rt64_load_types.h"
#include "common/rt64_thread.h"
#include "common/rt64_tmem_hasher.h"
#include "enhancements/sharp_menus/menu_art.hpp"
#include "enhancements/sharp_menus/pause_signs.hpp"
#include "platform/memory_pack.hpp"
#include "json/json.hpp"
#include "stb/stb_image.h"  // implemented in RT64 (rt64_texture_cache.cpp)

namespace conker::sharp_menus {

namespace {

constexpr int kScale = 4;
constexpr int kTile = 32;

// First resource and tile count of each lettered sign and heading, tiles left to right. The
// sprites the menus draw through the selector table D_800859E0, then the headings drawn on their
// own (both listed in the decomp's docs/evidence/assets/interface/us_hud_menu_assets.md).
struct Title {
    int first;
    int tiles;
    const char* name;
    menu_art::Look look = menu_art::Look::Painted;
};
constexpr menu_art::Look kGlowing = menu_art::Look::Glowing, kPicture = menu_art::Look::Picture;

constexpr Title kTitles[] = {
    // Selector table
    {2196, 1, "P1"}, {2197, 1, "P2"}, {2198, 1, "P3"}, {2199, 1, "P4"}, {2166, 1, "AI"},
    {2003, 2, "CONT... unlit", kGlowing}, {2005, 2, "CONT... lit", kGlowing}, {2044, 2, "QUIT unlit", kGlowing},
    {2046, 2, "QUIT lit", kGlowing},
    {1997, 2, "CHEATS"}, {1988, 1, "OFF"}, {1989, 1, "ON"},
    {2039, 2, "PLAY unlit", kGlowing}, {2041, 2, "PLAY lit", kGlowing}, {2007, 2, "ERASE unlit", kGlowing},
    {2009, 2, "ERASE lit", kGlowing},
    {2066, 2, "SET-UP unlit", kGlowing}, {2068, 2, "SET-UP lit", kGlowing}, {2033, 1, "N unlit", kGlowing},
    {2034, 1, "N lit", kGlowing},
    {2095, 1, "Y unlit", kGlowing}, {2096, 1, "Y lit", kGlowing}, {2062, 2, "RESTART unlit", kGlowing},
    {2064, 2, "RESTART lit", kGlowing},
    {2048, 2, "RACE A unlit", kGlowing}, {2050, 2, "RACE A lit", kGlowing}, {2052, 2, "RACE B unlit", kGlowing},
    {2054, 2, "RACE B lit", kGlowing},
    {2076, 2, "TEMPLE unlit", kGlowing}, {2078, 2, "TEMPLE lit", kGlowing},
    {2085, 2, "THE VAULT unlit", kGlowing}, {2087, 2, "THE VAULT lit", kGlowing},
    {1984, 2, "TOTAL WAR unlit", kGlowing}, {1986, 2, "TOTAL WAR lit", kGlowing},
    {1999, 2, "COLORS unlit", kGlowing}, {2001, 2, "COLORS lit", kGlowing},
    {1990, 2, "BUNKER unlit", kGlowing}, {1992, 2, "BUNKER lit", kGlowing}, {2030, 3, "NEW GAME", kGlowing},
    {2186, 1, "LAPS"}, {2185, 1, "KILLS"}, {2149, 1, "SCORE"},
    {2108, 3, "HUNGOVER"}, {2126, 3, "WINDY"}, {2102, 3, "BATS TOWER"}, {2099, 3, "BARN BOYS"},
    {2117, 3, "SLOPRANO"}, {2123, 3, "UGA BUGA"}, {2120, 3, "SPOOKY"}, {2111, 3, "IT'S WAR"},
    {2105, 3, "HEIST (chapter)"}, {2070, 2, "STATS"},
    {2147, 2, "REDS"}, {2129, 2, "BLUES"}, {2136, 3, "GREENS"}, {2159, 3, "YELLOWS"},
    {2150, 3, "SQUIRRELS"}, {2153, 2, "TEDIZ"}, {2162, 2, "YOU"}, {2155, 2, "UGAS"},
    {2144, 3, "RAPTORS"}, {2133, 3, "FRENCHYS"}, {2157, 2, "WIN"}, {2139, 2, "LOSE"}, {2131, 2, "DRAW"},
    // Headings
    {1977, 3, "BEACH"}, {1994, 3, "CHAPTERS"}, {2011, 3, "GAME1"}, {2014, 3, "GAME2"}, {2017, 3, "GAME3"},
    {2035, 3, "OPTIONS"}, {2056, 3, "RACE"}, {2059, 3, "RAPTOR"}, {2082, 3, "WAR"}, {2097, 2, "BACK"},
    {2180, 3, "HEIST"}, {2188, 3, "MULTI"}, {2193, 3, "PAUSED"}, {2212, 3, "TANK"},
    // Pictures that enlarge well: the menus' joystick (its six animation frames) and the OPTIONS
    // menu's speakers
    {2023, 1, "joystick 1", kPicture}, {2024, 1, "joystick 2", kPicture}, {2025, 1, "joystick 3", kPicture},
    {2026, 1, "joystick 4", kPicture}, {2027, 1, "joystick 5", kPicture}, {2028, 1, "joystick 6", kPicture},
    {2072, 2, "stereo", kPicture}, {2074, 2, "surround", kPicture}, {2029, 1, "mono", kPicture},
    // The coloured digits and dollar sign of the pause menu's money and lives (the digit table
    // D_80090074, drawn one tile per digit by func_151EADFC; the dollar sign by func_151EB06C)
    {2226, 1, "digit 0", kPicture}, {2192, 1, "digit 1", kPicture}, {2219, 1, "digit 2", kPicture},
    {2216, 1, "digit 3", kPicture},
    {2178, 1, "digit 4", kPicture}, {2177, 1, "digit 5", kPicture}, {2210, 1, "digit 6", kPicture},
    {2209, 1, "digit 7", kPicture},
    {2176, 1, "digit 8", kPicture}, {2191, 1, "digit 9", kPicture}, {2038, 1, "dollar", kPicture},
    // Button prompts: the A and B buttons dark and lit, START, the red button and the four arrows
    {2164, 1, "A unlit", kPicture}, {2165, 1, "A lit", kPicture}, {2168, 1, "B unlit", kPicture},
    {2169, 1, "B lit", kPicture},
    {2206, 1, "START", kPicture}, {2207, 1, "red button", kPicture}, {2167, 1, "arrows", kPicture},
    // The multiplayer heads
    {2215, 1, "Tediz head", kPicture}, {2211, 1, "SHC head", kPicture}, {2220, 1, "Uga Buga head", kPicture},
    {2203, 1, "Raptor head", kPicture},
    // The multiplayer player pieces: one purple figure and a group of blue ones
    {2171, 1, "purple figure", kPicture}, {2187, 1, "blue figures", kPicture},
    // The multiplayer menus' other icons (selectors 52, 56, 57 and 61 to 64; the scales and
    // C buttons enlarge poorly and are left out)
    {2172, 1, "rodent head", kPicture}, {2218, 1, "tank turret", kPicture}, {2202, 1, "radar", kPicture},
    {2222, 1, "stopwatch", kPicture},
    {2205, 1, "red arrows", kPicture}, {2116, 1, "mountains", kPicture}, {2114, 1, "money bag", kPicture},
};

// The titles (by first resource) of the title screen and the first menus behind it: Part::Title.
constexpr int kFirstSeen[] = {
    2011, 2014, 2017, 2188, 2035, 1994, 1997,  // GAME1 to GAME3, MULTI, OPTIONS, CHAPTERS, CHEATS
    2023, 2024, 2025, 2026, 2027, 2028,        // the joystick
    2030, 2039, 2041, 2007, 2009,              // NEW GAME, PLAY, ERASE
};

// The small statistics icons are the 16x16 corners of two tiles, top left, top right, bottom left,
// bottom right: 2183 the stopwatch, money bag, gravestone and roll; 2184 the skull, crosshair,
// projectile and purple head. Each chosen corner is enlarged on its own, so its neighbours do not
// bleed in; the others are enlarged by repeating pixels, which draws as it did. The skull (over the
// kills on a match's pause stats row) is left as Rare drew it: it looks better unsmoothed.
struct SmallIcons {
    int resource;
    bool sharp[4];
    const char* name;
};
constexpr SmallIcons kSmallIcons[] = {
    {2183, {false, true, false, false}, "small_stats_1"},
    {2184, {false, true, false, false}, "small_stats_2"},
};

// The Rare logo, a 16x16 RGBA32 tile of its own.
constexpr int kRareLogo = 2204;
constexpr int kRareLogoSize = 16;

// The small P1 to P4 badges (as on the multiplayer STATS screen) are the four 16x16 corners of one
// tile, drawn one corner at a time. At 16 pixels there is too little to go on, so each corner
// is the same badge's 32x32 version (resources 2196 to 2199) enlarged and fitted over the small
// one's outline.
constexpr int kSmallBadges = 2115;
constexpr int kLargeBadges = 2196;

// The multiplayer menus' skull is a 64x64 picture of four tiles in column order: 1980 top left, 1981
// bottom left, 1982 top right, 1983 bottom right.
constexpr int kSkull = 1980;

// The skull a multiplayer player out of lives sees over their blacked-out view is a narrower 32x32
// tile of its own, resource 3343, drawn at its own size.
constexpr int kDeathSkull = 3343;

// The speech and thought bubbles are 64x64 IA8 pictures, resources 4167 and 4168 (the literal
// descriptors at 0x8009055C and 0x8009056C), each drawn stretched over the text; the shadow is the
// same picture in black. They are stored as TMEM holds them: odd rows with the two four-byte halves
// of each eight bytes exchanged.
struct Bubble {
    int resource;
    const char* name;
};
constexpr Bubble kBubbles[] = {{4167, "speech_bubble"}, {4168, "thought_bubble"}};
constexpr int kBubbleSize = 64;

// RT64's hash for a tile loaded as the game loads them: LoadBlock to TMEM 0, which puts each
// texel's red and green in the lower half and its blue and alpha in the upper half.
uint64_t hash(const menu_art::StoredTile& tile, int size = kTile) {
    std::vector<uint8_t> tmem(4096, 0);
    for (int i = 0; i < size * size; i++) {
        tmem[i * 2] = tile[i * 4], tmem[i * 2 + 1] = tile[i * 4 + 1];
        tmem[2048 + i * 2] = tile[i * 4 + 2], tmem[2048 + i * 2 + 1] = tile[i * 4 + 3];
    }
    RT64::LoadTile load{};
    load.fmt = 0;  // G_IM_FMT_RGBA
    load.siz = 3;  // G_IM_SIZ_32b
    load.line = size * 2 / 8;
    return RT64::TMEMHasher::hash(tmem.data(), load, size, size, 0, RT64::TMEMHasher::CurrentHashVersion);
}

// The small badges' tile, four times larger.
std::optional<menu_art::Image> small_badges() {
    const std::optional<menu_art::Image> small_art = menu_art::load_row(kSmallBadges, 1);
    if (!small_art) return std::nullopt;
    menu_art::Image out(kTile * kScale, kTile * kScale);
    constexpr int kCorner = kTile / 2;
    for (int i = 0; i < 4; i++) {
        const int cx = (i % 2) * kCorner, cy = (i / 2) * kCorner;
        const std::optional<menu_art::Image> large = menu_art::load_row(kLargeBadges + i, 1);
        if (!large) return std::nullopt;
        menu_art::Image corner(kCorner, kCorner);
        for (int y = 0; y < kCorner; y++) std::copy_n(small_art->at(cx, y + cy), kCorner * 4, corner.at(0, y));
        const menu_art::Box to = menu_art::opaque_box(corner, 100);
        const menu_art::Box from = menu_art::opaque_box(*large, 100);
        if (to.x1 == 0 || from.x1 == 0) return std::nullopt;
        const menu_art::Image big = menu_art::redraw(*large, menu_art::Look::Painted);
        const menu_art::Image fitted = menu_art::resize(
            big, {from.x0 * kScale, from.x1 * kScale, from.y0 * kScale, from.y1 * kScale},
            (to.x1 - to.x0) * kScale, (to.y1 - to.y0) * kScale);
        for (int y = 0; y < fitted.height; y++) {
            std::copy_n(fitted.at(0, y), fitted.width * 4, out.at((cx + to.x0) * kScale, (cy + to.y0) * kScale + y));
        }
    }
    return out;
}

// `image` enlarged `kScale` times by repeating each pixel.
menu_art::Image blocky(const menu_art::Image& image) {
    menu_art::Image out(image.width * kScale, image.height * kScale);
    for (int y = 0; y < out.height; y++) {
        for (int x = 0; x < out.width; x++) std::copy_n(image.at(x / kScale, y / kScale), 4, out.at(x, y));
    }
    return out;
}

// A statistics icon tile four times larger, the chosen corners redrawn and the rest as blocks.
std::optional<menu_art::Image> small_icons(const SmallIcons& icons) {
    const std::optional<menu_art::Image> tile = menu_art::load_row(icons.resource, 1);
    if (!tile) return std::nullopt;
    menu_art::Image out(kTile * kScale, kTile * kScale);
    constexpr int kCorner = kTile / 2;
    for (int i = 0; i < 4; i++) {
        const int cx = (i % 2) * kCorner, cy = (i / 2) * kCorner;
        menu_art::Image corner(kCorner, kCorner);
        for (int y = 0; y < kCorner; y++) std::copy_n(tile->at(cx, y + cy), kCorner * 4, corner.at(0, y));
        const menu_art::Image big = icons.sharp[i] ? menu_art::redraw(corner, kPicture) : blocky(corner);
        for (int y = 0; y < big.height; y++) {
            std::copy_n(big.at(0, y), big.width * 4, out.at(cx * kScale, cy * kScale + y));
        }
    }
    return out;
}

struct Replacement {
    std::string path;
    uint64_t hash;
    std::vector<uint8_t> png;
};

// Rare's thought bubble reaches its picture's left and right sides: its soft rim stops there at
// under half its strength, which an N64 hid at the screen's edges. Drawn inside a widened picture
// (or by a screen that shows its edges) that showed as a straight cut on each side. Each row that
// touches a side is carried on past it by kBubbleRim pixels, its rim fading at the slope it
// had (at least kMinRimSlope a pixel), and the widened rows are squeezed back to the picture's
// width, so the bubble comes out a little narrower with its sides rounded off. A row that does not
// touch the sides is only squeezed.
constexpr int kBubbleRim = 2 * kScale;
constexpr float kMinRimSlope = 16.0f;

menu_art::Image finish_bubble_sides(const menu_art::Image& in) {
    const int wide = in.width + 2 * kBubbleRim;
    menu_art::Image padded(wide, in.height);
    for (int y = 0; y < in.height; y++) {
        std::copy_n(in.at(0, y), in.width * 4, padded.at(kBubbleRim, y));
        for (const int side : {0, 1}) {
            const int edge = side == 0 ? 0 : in.width - 1;
            const int step = side == 0 ? 1 : -1;  // inwards
            const float* rim = in.at(edge, y);
            const float alpha = rim[3];
            const float slope = std::max((in.at(edge + 4 * step, y)[3] - alpha) / 4.0f, kMinRimSlope);
            for (int i = 1; i <= kBubbleRim; i++) {
                float* p = padded.at(kBubbleRim + edge - i * step, y);
                std::copy_n(rim, 3, p);
                p[3] = alpha > 0.0f ? std::max(alpha - slope * float(i), 0.0f) : 0.0f;
            }
        }
    }
    menu_art::Image out(in.width, in.height);
    const float scale = float(wide) / float(in.width);
    for (int y = 0; y < in.height; y++) {
        for (int x = 0; x < in.width; x++) {
            const float source = std::clamp((float(x) + 0.5f) * scale - 0.5f, 0.0f, float(wide - 1));
            const int left = std::min(int(source), wide - 2);
            const float f = source - float(left);
            const float* a = padded.at(left, y);
            const float* b = padded.at(left + 1, y);
            float* p = out.at(x, y);
            for (int c = 0; c < 4; c++) p[c] = a[c] + (b[c] - a[c]) * f;
        }
    }
    return out;
}

// A bubble four times larger. RT64 reads an IA8 texel as its intensity in red, green and blue and
// its alpha on its own, not premultiplied, and the bubbles are white even where they are clear, so
// that filtering blends their edges towards white. The replacement keeps that: the four channels
// are enlarged as they are and written as they are.
std::optional<Replacement> bubble(const Bubble& bubble) {
    const std::vector<uint8_t> stored = menu_art::load_resource(bubble.resource);
    if (stored.size() != kBubbleSize * kBubbleSize) return std::nullopt;
    menu_art::Image image(kBubbleSize, kBubbleSize);
    for (int y = 0; y < kBubbleSize; y++) {
        for (int x = 0; x < kBubbleSize; x++) {
            const uint8_t texel = stored[size_t(y) * kBubbleSize + (x ^ ((y & 1) ? 4 : 0))];
            float* p = image.at(x, y);
            p[0] = p[1] = p[2] = float((texel >> 4) * 17);
            p[3] = float((texel & 15) * 17);
        }
    }
    const menu_art::Image big = finish_bubble_sides(menu_art::super_xbr(image, kScale));
    std::vector<uint8_t> rgba(big.pixels.size());
    for (size_t i = 0; i < rgba.size(); i++) rgba[i] = uint8_t(std::clamp(std::lround(big.pixels[i]), 0L, 255L));
    RT64::LoadTile load{};
    load.fmt = 3;  // G_IM_FMT_IA
    load.siz = 1;  // G_IM_SIZ_8b
    load.line = kBubbleSize / 8;
    const uint64_t hash = RT64::TMEMHasher::hash(stored.data(), load, kBubbleSize, kBubbleSize, 0,
                                                 RT64::TMEMHasher::CurrentHashVersion);
    return Replacement{std::string("menus/") + bubble.name + ".png", hash,
                       memory_pack::Pack::encode_png(big.width, big.height, rgba.data())};
}

// The Rare logo four times larger, keyed by its 16x16 tile's hash. Stored as the 32x32 tiles are,
// odd rows with the two 8-byte halves of each 16 bytes exchanged.
std::optional<Replacement> rare_logo() {
    const std::vector<uint8_t> stored = menu_art::load_resource(kRareLogo);
    constexpr int kSize = kRareLogoSize;
    if (stored.size() != size_t(kSize * kSize * 4)) return std::nullopt;
    menu_art::Image image(kSize, kSize);
    for (int y = 0; y < kSize; y++) {
        for (int x = 0; x < kSize; x++) {
            const uint8_t* p = &stored[size_t(y * kSize + ((y & 1) ? x ^ 2 : x)) * 4];
            float* q = image.at(x, y);
            const float a = p[3] / 255.0f;
            q[0] = p[0] * a, q[1] = p[1] * a, q[2] = p[2] * a, q[3] = p[3];
        }
    }
    const menu_art::Image big = menu_art::redraw(image, kPicture);
    const std::vector<uint8_t> rgba = menu_art::to_rgba8(big);
    return Replacement{"menus/rare_logo.png", hash(stored, kSize),
                       memory_pack::Pack::encode_png(big.width, big.height, rgba.data())};
}

// Each 32-pixel column of the enlarged `image`, as the replacement for the tile with that hash.
std::vector<Replacement> split(const std::string& name, const menu_art::Image& image, const std::vector<uint64_t>& hashes) {
    std::vector<Replacement> out;
    const std::vector<uint8_t> rgba = menu_art::to_rgba8(image);
    const int size = kTile * kScale;
    std::vector<uint8_t> tile(size_t(size) * size * 4);
    for (size_t i = 0; i < hashes.size(); i++) {
        for (int y = 0; y < size; y++) {
            const uint8_t* row = &rgba[(size_t(y) * image.width + i * size) * 4];
            std::copy(row, row + size * 4, &tile[size_t(y) * size * 4]);
        }
        out.push_back({"menus/" + name + "_" + std::to_string(i) + ".png", hashes[i],
                       memory_pack::Pack::encode_png(size, size, tile.data())});
    }
    return out;
}

// The whole 64x64 skull, and the hashes of its four tiles.
std::optional<menu_art::Image> large_skull(std::vector<uint64_t>& hashes) {
    menu_art::Image whole(kTile * 2, kTile * 2);
    for (int i = 0; i < 4; i++) {
        const std::optional<menu_art::StoredTile> tile = menu_art::load_tile(kSkull + i);
        if (!tile) return std::nullopt;
        hashes.push_back(hash(*tile));
        const menu_art::Image image = menu_art::decode_tile(*tile);
        const int x0 = (i / 2) * kTile, y0 = (i % 2) * kTile;
        for (int y = 0; y < kTile; y++) std::copy_n(image.at(0, y), kTile * 4, whole.at(x0, y0 + y));
    }
    return whole;
}

// `large`, the 64x64 skull enlarged `scale` times, fitted over the death skull's outline on a canvas
// of the death skull's size at that scale. On solid black: the game draws this tile over black with its
// alpha ignored, so a see-through pixel shows whatever colour it holds, and the nearly clear ones at
// the edges of the enlarged art hold stray bright ones (a box of specks around the skull).
std::optional<menu_art::Image> fit_death_skull(const menu_art::Image& large, int scale) {
    const std::optional<menu_art::Image> small_art = menu_art::load_row(kDeathSkull, 1);
    if (!small_art) return std::nullopt;
    const menu_art::Box to = menu_art::opaque_box(*small_art, 100);
    const menu_art::Box from = menu_art::opaque_box(large, 100);
    if (to.x1 == 0 || from.x1 == 0) return std::nullopt;
    const menu_art::Image fitted =
        menu_art::resize(large, from, (to.x1 - to.x0) * scale, (to.y1 - to.y0) * scale);
    menu_art::Image out(kTile * scale, kTile * scale);
    for (int y = 0; y < fitted.height; y++) {
        std::copy_n(fitted.at(0, y), fitted.width * 4, out.at(to.x0 * scale, to.y0 * scale + y));
    }
    for (size_t i = 3; i < out.pixels.size(); i += 4) out.pixels[i] = 255.0f;  // colours are already times alpha
    return out;
}

// The death skull, four times larger: the large skull enlarged and fitted over the small one's
// outline, as the small badges are, since at 32 pixels it has too little detail to enlarge well.
std::optional<menu_art::Image> death_skull() {
    std::vector<uint64_t> hashes;
    const std::optional<menu_art::Image> large = large_skull(hashes);
    if (!large) return std::nullopt;
    return fit_death_skull(menu_art::redraw(*large, kPicture), kScale);
}

// The skull's four tiles, enlarged together so no seams show where they meet.
std::vector<Replacement> skull() {
    std::vector<uint64_t> hashes;
    const std::optional<menu_art::Image> whole = large_skull(hashes);
    if (!whole) return {};
    const std::vector<uint8_t> rgba = menu_art::to_rgba8(menu_art::redraw(*whole, kPicture));
    const int size = kTile * kScale, width = size * 2;
    std::vector<Replacement> out;
    std::vector<uint8_t> tile(size_t(size) * size * 4);
    for (int i = 0; i < 4; i++) {
        const int x0 = (i / 2) * size, y0 = (i % 2) * size;
        for (int y = 0; y < size; y++) {
            const uint8_t* row = &rgba[(size_t(y0 + y) * width + x0) * 4];
            std::copy(row, row + size * 4, &tile[size_t(y) * size * 4]);
        }
        out.push_back({"menus/skull_" + std::to_string(i) + ".png", hashes[i],
                       memory_pack::Pack::encode_png(size, size, tile.data())});
    }
    return out;
}

std::string file_name(const char* title) {
    std::string out;
    for (const char* c = title; *c; c++) {
        if (*c >= 'A' && *c <= 'Z') out += char(*c - 'A' + 'a');
        else if ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9')) out += *c;
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

// A sign or heading's tiles, enlarged together; none if the ROM does not have it.
std::vector<Replacement> heading(const Title& title) {
    const std::optional<menu_art::Image> row = menu_art::load_row(title.first, title.tiles);
    if (!row) return {};
    std::vector<uint64_t> hashes;
    for (int k = 0; k < title.tiles; k++) hashes.push_back(hash(*menu_art::load_tile(title.first + k)));
    return split(file_name(title.name), menu_art::redraw(*row, title.look), hashes);
}

// SAVE or LOAD, unlit and lit.
std::vector<Replacement> pause_sign(pause_signs::Sign sign) {
    const pause_signs::Signs* signs = pause_signs::get();
    const std::optional<std::array<menu_art::Image, 2>> large = pause_signs::large(sign);
    if (!signs || !large) return {};
    std::vector<Replacement> out;
    for (const pause_signs::Variant variant : {pause_signs::kUnlit, pause_signs::kLit}) {
        const std::string name = std::string(sign == pause_signs::kSave ? "save" : "load") +
                                 (variant == pause_signs::kUnlit ? "_unlit" : "_lit");
        const auto& tiles = signs->tiles[sign][variant];
        for (Replacement& r : split(name, (*large)[variant], {hash(tiles[0]), hash(tiles[1])})) out.push_back(std::move(r));
    }
    return out;
}

// `image` as the replacement for the single tile `resource`.
std::vector<Replacement> tile_replacement(const char* name, const std::optional<menu_art::Image>& image, int resource) {
    if (!image) return {};
    return split(name, *image, {hash(*menu_art::load_tile(resource))});
}

std::vector<Replacement> only(std::optional<Replacement> replacement) {
    std::vector<Replacement> out;
    if (replacement) out.push_back(std::move(*replacement));
    return out;
}

} // namespace

bool enabled() {
    const char* value = std::getenv("CONKER_SHARP_MENUS");
    return value == nullptr || std::string(value) != "0";
}

void dump_packs(const std::shared_ptr<RT64::FileSystem>& title, const std::shared_ptr<RT64::FileSystem>& rest) {
    const char* dir = std::getenv("CONKER_DUMP_SHARP_MENUS");
    if (dir == nullptr || dir[0] == '\0') {
        return;
    }
    memory_pack::Pack both;
    for (const std::shared_ptr<RT64::FileSystem>& part : {title, rest}) {
        if (!part) continue;
        const auto& pack = static_cast<const memory_pack::Pack&>(*part);
        for (const auto& [path, hash] : pack.hashes) both.add(path, hash, pack.files.at(path));
    }
    both.finish();
    memory_pack::write_files(both, dir);
    std::printf("[conker] sharp menus written to %s\n", dir);
}

std::string sprite_name(int resource) {
    for (const Title& title : kTitles) {
        if (resource >= title.first && resource < title.first + title.tiles) {
            return title.tiles == 1 ? std::string(title.name)
                                    : std::string(title.name) + " " + std::to_string(resource - title.first + 1) + "/" +
                                          std::to_string(title.tiles);
        }
    }
    return "";
}

std::shared_ptr<RT64::FileSystem> make_pack(Part part, const std::atomic<bool>& stop) {
    // The pictures are independent, so each is a job, and several are made at once.
    using Made = std::vector<Replacement>;
    std::vector<std::function<Made()>> jobs;
    if (part == Part::Title) {
        jobs.push_back([] { return only(rare_logo()); });
    } else {
        for (const pause_signs::Sign sign : {pause_signs::kSave, pause_signs::kLoad}) {  // the longest first
            jobs.push_back([sign] { return pause_sign(sign); });
        }
        jobs.push_back(skull);
        jobs.push_back([] { return tile_replacement("death_skull", death_skull(), kDeathSkull); });
        jobs.push_back([] { return tile_replacement("small_badges", small_badges(), kSmallBadges); });
        for (const SmallIcons& icons : kSmallIcons) {
            jobs.push_back([&icons] { return tile_replacement(icons.name, small_icons(icons), icons.resource); });
        }
        for (const Bubble& b : kBubbles) jobs.push_back([&b] { return only(bubble(b)); });
    }
    const size_t first_title = jobs.size();
    for (const Title& title : kTitles) {
        const bool first_seen = std::find(std::begin(kFirstSeen), std::end(kFirstSeen), title.first) != std::end(kFirstSeen);
        if (first_seen == (part == Part::Title)) jobs.push_back([&title] { return heading(title); });
    }
    const size_t titles = jobs.size() - first_title;

    std::vector<Made> made(jobs.size());
    std::atomic<size_t> next{0};
    std::vector<std::thread> workers;
    // Two cores are left for the game, which is starting meanwhile.
    for (unsigned i = 0; i < std::max(3u, std::thread::hardware_concurrency()) - 2; i++) {
        workers.emplace_back([&] {
            RT64::Thread::setCurrentThreadPriority(RT64::Thread::Priority::Low);  // the game goes first (Windows only)
            for (size_t j = next++; j < jobs.size() && !stop; j = next++) made[j] = jobs[j]();
        });
    }
    for (std::thread& worker : workers) worker.join();
    if (stop) return nullptr;

    const size_t missing = size_t(std::count_if(made.begin() + first_title, made.end(), [](const Made& m) { return m.empty(); }));
    if (missing == titles) {
        std::fprintf(stderr, "[conker] sharp menus: no menu art in the ROM where it should be; left as it is\n");
        return nullptr;
    }
    if (missing > 0) {
        std::fprintf(stderr, "[conker] sharp menus: %zu of %zu signs missing from the ROM\n", missing, titles);
    }
    auto pack = std::make_shared<memory_pack::Pack>();
    for (Made& pictures : made) {
        for (Replacement& r : pictures) pack->add(r.path, r.hash, std::move(r.png));
    }
    pack->finish();
    return pack;
}

// The user's packs' own large skull fitted over the death skull, as the sharp menus fit theirs, for
// packs that replace the large skull and not the death skull: a pack upscales a 32-pixel tile with
// so little detail poorly or not at all. Each tile is taken from the last pack that has it, as RT64
// takes it. Nothing if a pack has its own death skull, or no pack has all four tiles at one size.
std::shared_ptr<RT64::FileSystem> pack_death_skull(const memory_pack::UserTextures& packs) {
    const std::optional<menu_art::StoredTile> death_tile = menu_art::load_tile(kDeathSkull);
    if (!death_tile) return nullptr;
    const uint64_t death_hash = hash(*death_tile);
    if (packs.contains(death_hash)) return nullptr;
    std::vector<uint8_t> bytes;
    std::vector<uint64_t> hashes;
    if (!large_skull(hashes)) return nullptr;
    std::vector<menu_art::Image> tiles;
    for (const uint64_t tile_hash : hashes) {
        if (!packs.load(tile_hash, bytes)) return nullptr;
        int width = 0, height = 0, channels = 0;
        unsigned char* rgba = stbi_load_from_memory(bytes.data(), int(bytes.size()), &width, &height, &channels, 4);
        if (rgba == nullptr) return nullptr;
        menu_art::Image image(width, height);
        for (size_t i = 0; i < size_t(width) * height; i++) {
            const float alpha = rgba[i * 4 + 3];
            for (int c = 0; c < 3; c++) image.pixels[i * 4 + c] = rgba[i * 4 + c] * alpha / 255.0f;
            image.pixels[i * 4 + 3] = alpha;
        }
        stbi_image_free(rgba);
        tiles.push_back(std::move(image));
    }
    const int size = tiles[0].width;
    if (size < kTile || size % kTile != 0) return nullptr;
    for (const menu_art::Image& tile : tiles) {
        if (tile.width != size || tile.height != size) return nullptr;
    }
    menu_art::Image whole(size * 2, size * 2);
    for (int i = 0; i < 4; i++) {
        const int x0 = (i / 2) * size, y0 = (i % 2) * size;
        for (int y = 0; y < size; y++) std::copy_n(tiles[i].at(0, y), size * 4, whole.at(x0, y0 + y));
    }
    const std::optional<menu_art::Image> death = fit_death_skull(whole, size / kTile);
    if (!death) return nullptr;
    auto pack = std::make_shared<memory_pack::Pack>();
    const std::vector<uint8_t> rgba = menu_art::to_rgba8(*death);
    pack->add("menus/pack_death_skull.png", death_hash, death->width, death->height, rgba.data());
    pack->finish();
    return pack;
}

} // namespace conker::sharp_menus
