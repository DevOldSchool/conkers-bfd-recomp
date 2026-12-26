// VOLUME, CONTROLS and GRAPHICS rows under the sound row on the title menu's OPTIONS page. GRAPHICS
// (A, or a step either way) turns the same page into a GRAPHICS page, the engine drawing only its
// rows, until B: the display mode (WINDOWED, BORDERLESS, FULL SCREEN), the picture's shape (4:3 or
// WIDESCREEN), the resolution the picture is drawn at in that mode, the ANTIALIASING, whether the
// sharper text and menus are drawn (SHARP TEXT or ORIGINAL TEXT), DISTANT DETAIL, TEXTURE PACKS,
// the FRAME RATE and FRAME INTERPOLATION (src/enhancements/frame_rate), drawn in that order down the page. B there is
// taken from the page's buttons (D_8008FDD4 + 0x20, read by func_151DF1BC after the engine) so
// that it goes back to OPTIONS instead of leaving it. The GRAPHICS row borrows option 10, which
// the GRAPHICS page's SHARP TEXT row borrows too; opening the page selects its first row, the mode.
// Native helpers called from the [[patches.hook]] snippets in config/us.toml (func_151DF1BC,
// func_151E3344); CONKER_DISPLAY_OPTIONS=0 leaves the page as it was.
//
// func_151DF1BC draws the OPTIONS page with func_151E3344, the menu engine Rare also uses for the
// multiplayer set-up. Its first argument is a mask of the options to show, one bit for each of
// the 23 settings in D_800E0BE0 (0x200200 here: 9 sound, 21 CHEATS), and it lays out, draws and
// steers through those rows itself, in bit order. Option n's limits are D_8008FE6C[n] and
// D_8008FE84[n]; how it is drawn comes from its record in D_800AB64C: a label, then for a text
// option the index of each value's string in the language text table (D_800E0BD8). Values wrap
// around at either end.
//
// Each row borrows an option with text values that the page does not show, for the length of the
// call: its value, limits and label are swapped for the row's, and its strings for the row's
// words. Everything is put back when the call returns, so the multiplayer settings and the
// options saved to EEPROM never see these settings, which are kept in
// conker-recomp-data/display.cfg and audio.cfg instead (src/platform/display_mode.cpp,
// src/platform/audio.cpp).
//
// * The volume row borrows option 0 (three values) as a carousel: the volume is in the middle,
//   and a step left or right turns it down or up by 10%, stopping at OFF and 100%. Every text
//   option after the sound row's (9) is taken by a display row, so the engine puts this row
//   first; it is drawn under the sound row, and moving up or down follows the rows down the page. The volume scales the host's audio output only
//   (src/platform/audio.cpp), so it is the same in every game mode, multiplayer included.
// * The controls row borrows option 8 (PICTURE 4:3/16:9, two values, hidden on the US page and
//   read by nothing else; see the shape row), drawn under the volume row. A step either way, or A
//   on it, opens the controls page over this one (src/enhancements/debug_menu/debug_menu.hpp):
//   each controller's buttons and keys, the aim's inversion and MOUSE AIM. Not online, where the
//   row is left out.
// * The sharp row borrows option 10 (five values) as a carousel like the resolution row: the
//   setting is in the middle and the other one on either side, so a step either way switches it.
//   SHARP TEXT loads the built-in sharper font and menus (src/platform/renderer_rt64.cpp),
//   ORIGINAL TEXT drops them. The option keeps its five values because func_151E3344 finds each
//   option's record by adding up the records before it, whose lengths follow their values.
// * The mode row borrows option 12 (GOAL: three values), one value per mode.
// * The shape row borrows option 15 (two values): 4:3, or WIDESCREEN, where RT64 widens the view
//   to the window's or screen's shape, kept for each mode. The game has a PICTURE 4:3/16:9 setting of its own (option
//   8), hidden on the US OPTIONS page, but nothing in the US game reads it.
// * The resolution row borrows option 16 (AI LEVEL: five values) as a carousel, because how many
//   sizes there are depends on the display: before each call its value is put in the middle with
//   the neighbouring sizes on either side, and a step left or right afterwards moves along the
//   list. A window offers the multiples of the 292x216 picture (384x216 in widescreen) that fit
//   the display; covering the screen it offers the multiples up to the first that covers the
//   screen's height, as wide as the screen in widescreen.
// * The anti-aliasing row borrows option 0, the volume row's, which the GRAPHICS page does not
//   show, as the same kind of carousel: OFF, the multisample counts the GPU can draw with (2X, 4X,
//   8X), then SUPERSAMPLING (twice the resolution averaged down, with up to 4X as well), a step
//   either way moving along them.
// * The distant detail row borrows option 8, the controls row's, which the GRAPHICS page does not
//   show: DISTANT DETAIL ON, or OFF as the console drew it (src/platform/display_mode.hpp).
// * The texture pack row borrows option 19 (DIRECTION: two values): TEXTURE PACKS, the packs in
//   conker-recomp-data/texture_packs, or N64 TEXTURES, the game's own (src/platform/display_mode.hpp).
// * The frame rate row borrows option 22: 30 FPS or 60 FPS.
// * The frame interpolation row borrows option 11, a no/yes option, which draws language string 0 or 1
//   by its value: those two are swapped for the row's words, and its record stays as it is but for
//   the label.
//
// The two joysticks that flank the selected row are moved apart for these rows, since their
// longer words would run under them. The engine puts every row 34 pixels below the last; with
// these rows the page would reach the bottom of the picture, so the display rows are grouped
// closer together, with more room before CHEATS, and the joysticks follow the same rows.
#include <chrono>
#include <cstdint>
#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "recomp.h"
#include "platform/audio.hpp"
#include "platform/display_mode.hpp"
#include "platform/input.hpp"
#include "enhancements/debug_menu/debug_menu.hpp"
#include "enhancements/frame_rate/frame_rate.hpp"
#include "net/net_play.hpp"
#include "enhancements/status.hpp"
#include "runtime/frame_input.hpp"

namespace {

using conker::display::Mode;

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kOptionsPageMask = 0x200200;  // func_151DF1BC's options: sound and CHEATS
constexpr uint32_t kValues = 0x800E0BE0;         // D_800E0BE0[23]: the settings
constexpr uint32_t kMinimums = 0x8008FE6C;       // D_8008FE6C[23]
constexpr uint32_t kMaximums = 0x8008FE84;       // D_8008FE84[23]
constexpr uint32_t kRecords = 0x800AB64C;        // D_800AB64C: each option's record
constexpr uint32_t kTextTable = 0x800E0BD8;      // D_800E0BD8: the language's string pointers
constexpr uint32_t kSelected = 0x8008FE34;       // D_8008FE34: the selected option
constexpr uint32_t kMenuState = 0x8008FDD4;      // D_8008FDD4: the menus' state; +0x20 the buttons pressed
constexpr int kMenuButtons = 0x20;
constexpr uint16_t kMenuA = 0x10;                // A on CHEATS opens it
constexpr uint16_t kMenuB = 0x20;                // B leaves OPTIONS (func_15007668)
constexpr int8_t kNoLabel = -1;
constexpr int kStickSpread = 18;                 // extra room on each side of the rows, in pixels
constexpr int kWideWordSpread = 6;               // and more for the anti-aliasing row
constexpr int kDistantDetailSpread = 14;         // and for DISTANT DETAIL OFF
constexpr int kInterpolationSpread = 31;         // and for FRAME INTERPOLATION OFF, the longest
constexpr int kEngineRowSpacing = 0x22;          // func_151E3344's row pitch on this page
constexpr int kPageTop = 0x46;                   // the top row's y, as the engine has it: the sound icon clears the heading
constexpr int kRowYSlot = 0x138;                 // func_151E3344's stack: the row's y (low half)
constexpr uint32_t kStickFrom = 0x8008FDE4;      // D_8008FDE4: the row the joysticks move from
constexpr uint32_t kStickProgress = 0x8008FDE8;  // D_8008FDE8: how far they have moved (float)
constexpr int kStickToSlot = 0x108;              // func_151E3344's stack: the row they move to
constexpr int kMaxRows = 23;
constexpr uint32_t kStringArea = 0x807FA000;     // free RDRAM, see pause_save.cpp
constexpr uint32_t kStringStride = 0x20;
constexpr int kMaxValues = 5;

// A multiplayer option lent to a row. Its record is the label, then one string index per value.
struct Borrowed {
    int option;
    uint32_t record_offset;  // into D_800AB64C
    int value_count;
    int8_t record[1 + kMaxValues];  // as the game has it; checked before borrowing
    uint32_t strings;               // where the row's words go
    // The string indices the row's values use instead of the record's own, when another row
    // repoints one of those (option 0's BORDERLESS is also option 12's); none if empty.
    int8_t indices[kMaxValues];
    // A no/yes option (kind 127 after the label): the engine draws string 0 or 1, not one of the record's.
    bool no_yes = false;

    int record_length() const { return no_yes ? 2 : 1 + value_count; }

    // Saved during the call.
    int8_t saved_value, saved_minimum, saved_maximum;
    int8_t saved_record[1 + kMaxValues];
    int32_t saved_pointers[kMaxValues];
};

Borrowed g_mode_row{12, 31, 3, {2, 28, 4, 29}, kStringArea};
Borrowed g_scale_row{16, 42, 5, {-6, 35, 36, 37, 38, 39}, kStringArea + 3 * kStringStride};
Borrowed g_packs_row{19, 52, 2, {-62, 43, 44}, kStringArea + 8 * kStringStride};
Borrowed g_shape_row{15, 39, 2, {31, 32, 33}, kStringArea + 10 * kStringStride};
Borrowed g_sharp_row{10, 23, 5, {21, 22, 25, 23, 24, 26}, kStringArea + 12 * kStringStride};
// Option 0 shares string 4 with option 12; string 2 is both options' label, unused while borrowed.
Borrowed g_volume_row{0, 0, 3, {2, 3, 4, 5}, kStringArea + 17 * kStringStride, {3, 2, 5}};
Borrowed g_mouse_row{8, 18, 2, {13, 14, 15}, kStringArea + 20 * kStringStride};  // CONTROLS
// FRAME RATE: option 22's record is two bytes (a special kind) and the table's last, followed by
// the zero padding before D_800AB690, so for the call it is made a two-value text record that
// runs a byte into that padding (saved and put back with the rest). Its strings are 40 and 41,
// which nothing on this page draws.
Borrowed g_rate_row{22, 59, 2, {-63, 127, 0}, kStringArea + 23 * kStringStride, {40, 41}};
Borrowed g_interpolation_row{11, 29, 2, {27, 127}, kStringArea + 25 * kStringStride, {}, true};
bool g_rate_shown = false;       // this call has the frame rate and frame interpolation rows
int8_t g_shown_rate = 0;
int8_t g_shown_interpolation = 0;  // 1 on
bool g_controls_shown = false;   // this call has the controls row
bool g_distance_shown = false;   // this call has the distant detail row (option 8 on GRAPHICS)
int8_t g_shown_distance = 0;     // 0 on, 1 off
int8_t g_shown_packs = 0;        // 0 on, 1 off
bool g_a_was_held = false;       // controller 1's A at the last call, for a press on that row
constexpr int8_t kCarouselMiddle = 2;
constexpr int8_t kVolumeMiddle = 1;

bool g_active = false;
int g_row_option[kMaxRows];   // each shown row's option, in the engine's (option) order
int g_row_count = 0;
int g_drawn_option[kMaxRows];  // the shown options in the order they are drawn down the page
int g_option_y[kMaxRows];      // where each shown option's row is drawn
int g_selected_before = 0;     // the selected option when the call began

// Which page the engine is drawing: OPTIONS itself, or the GRAPHICS page opened from its GRAPHICS
// row (option 10 on OPTIONS, the SHARP TEXT row on GRAPHICS).
bool g_graphics_open = false;
bool g_page_switched = false;  // the joysticks start on the selected row of the new page
std::chrono::steady_clock::time_point g_last_call;  // to start on OPTIONS when the page is opened again
constexpr int kGraphicsPageTop = 0x40;
constexpr int kGraphicsRowSpacing = 15;

// The gap below a row, by the option it shows.
int gap_after(int option) {
    if (g_graphics_open) {
        return kGraphicsRowSpacing;
    }
    switch (option) {
        case 9: return 26;    // the sound icon, then the volume
        case 0:               // the volume, the controls, then GRAPHICS
        case 8: return 19;
        case 10: return 28;   // GRAPHICS, then CHEATS
        default: return kEngineRowSpacing;
    }
}

// The GRAPHICS page's rows down the page, by option (the engine's own order is the options').
constexpr int kGraphicsOrder[] = {12, 15, 16, 0, 10, 8, 19, 22, 11};  // mode, shape, resolution, AA, text, distance, packs, rate, interpolation

// The engine places the rows in option order, which puts the volume row (option 0) and the mouse
// speed row (8) first; on OPTIONS they are drawn under the sound row instead, and the rest keep
// their order. GRAPHICS has an order of its own.
void lay_out(uint32_t mask) {
    g_row_count = 0;
    for (int option = 0; option < kMaxRows; option++) {
        if (mask & (1u << option)) {
            g_row_option[g_row_count++] = option;
        }
    }
    const int volume = g_volume_row.option;
    const bool has_volume = (mask & (1u << volume)) != 0;
    const int mouse = g_mouse_row.option;
    const bool has_mouse = (mask & (1u << mouse)) != 0;
    int drawn = 0;
    int y = g_graphics_open ? kGraphicsPageTop : kPageTop;
    auto place = [&](int option) {
        g_drawn_option[drawn++] = option;
        g_option_y[option] = y;
        y += gap_after(option);
    };
    if (g_graphics_open) {
        for (const int option : kGraphicsOrder) {
            if (mask & (1u << option)) {
                place(option);
            }
        }
        return;
    }
    for (int row = 0; row < g_row_count; row++) {
        const int option = g_row_option[row];
        if (option == volume || option == mouse) {
            continue;
        }
        place(option);
        if (option == 9 && has_volume) {
            place(volume);
        }
        if (option == 9 && has_mouse) {
            place(mouse);
        }
    }
}

int row_of(const int* options, int option);

// After a page switch the engine's joysticks would move from a row of the other page: they start
// on the selected row instead.
void start_sticks(uint8_t* rdram) {
    if (!g_page_switched) {
        return;
    }
    g_page_switched = false;
    const int row = row_of(g_row_option, MEM_BU(0, kseg0(kSelected)));
    if (row >= 0) {
        MEM_B(0, kseg0(kStickFrom)) = static_cast<int8_t>(row);
    }
}

int row_y(int row) {
    return g_option_y[g_row_option[row < 0 ? 0 : row >= g_row_count ? g_row_count - 1 : row]];
}

int row_of(const int* options, int option) {
    for (int row = 0; row < g_row_count; row++) {
        if (options[row] == option) {
            return row;
        }
    }
    return -1;
}

// The engine moves the selection a row up or down in its own order; move it the same way down
// the page instead.
int follow_page_order(int before, int after) {
    const int from = row_of(g_row_option, before);
    const int to = row_of(g_row_option, after);
    const int drawn = row_of(g_drawn_option, before);
    if (before == after || from < 0 || to < 0 || drawn < 0) {
        return after;
    }
    const int count = g_row_count;
    if (to == (from + 1) % count) {
        return g_drawn_option[(drawn + 1) % count];
    }
    if (to == (from + count - 1) % count) {
        return g_drawn_option[(drawn + count - 1) % count];
    }
    return after;
}
int8_t g_shown_mode = 0;
int8_t g_shown_shape = 0;
std::vector<int> g_scales;  // the resolution row's choices in this mode
int g_scale_index = 0;      // the one shown
struct AaChoice {
    int samples;        // multisample count, 1 = none
    bool supersample;   // SUPERSAMPLING
};
std::vector<AaChoice> g_aa_choices;  // the anti-aliasing row's choices
int g_aa_index = 0;             // the one shown
bool g_aa_shown = false;        // this call has the anti-aliasing row

bool display_options_enabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("CONKER_DISPLAY_OPTIONS");
        return value == nullptr || value[0] != '0';
    }();
    return enabled;
}

uint32_t record_address(const Borrowed& row) { return kRecords + row.record_offset; }

int string_index(const Borrowed& row, int value) {
    if (row.no_yes) {
        return value;
    }
    return row.indices[0] != 0 ? row.indices[value] : row.record[1 + value];
}

uint32_t string_slot(uint8_t* rdram, int index) {
    return static_cast<uint32_t>(MEM_W(0, kseg0(kTextTable))) + static_cast<uint32_t>(index) * 4;
}

bool record_matches(uint8_t* rdram, const Borrowed& row) {
    for (int i = 0; i < row.record_length(); i++) {
        if (MEM_B(i, kseg0(record_address(row))) != row.record[i]) {
            return false;
        }
    }
    return true;
}

// Writes a row's words into its string slot. The menu draws them as a format string
// (func_15042ECC): a lone % reads on past the end for its format letter, into whatever an earlier,
// longer word left there ("VOLUME 50%" then the F of "ANTIALIASING OFF" was a %F that read a float
// through a junk pointer and crashed). So % is written %%, and the rest of the slot is cleared.
void write_string(uint8_t* rdram, uint32_t address, const std::string& text) {
    std::string escaped;
    for (const char c : text) {
        escaped += c;
        if (c == '%') {
            escaped += '%';
        }
    }
    escaped.resize(kStringStride - 1 < escaped.size() ? kStringStride - 1 : escaped.size());
    for (uint32_t c = 0; c < kStringStride; c++) {
        MEM_B(c, kseg0(address)) = c < escaped.size() ? escaped[c] : '\0';
    }
}

// Lends the option to the row: value, limits, no label, and the given words for its values.
void borrow(uint8_t* rdram, Borrowed& row, int8_t value, const std::vector<std::string>& words) {
    row.saved_value = MEM_B(row.option, kseg0(kValues));
    row.saved_minimum = MEM_B(row.option, kseg0(kMinimums));
    row.saved_maximum = MEM_B(row.option, kseg0(kMaximums));
    for (int i = 0; i < row.record_length(); i++) {
        row.saved_record[i] = MEM_B(i, kseg0(record_address(row)));
    }
    MEM_B(row.option, kseg0(kValues)) = value;
    MEM_B(row.option, kseg0(kMinimums)) = 0;
    MEM_B(row.option, kseg0(kMaximums)) = static_cast<int8_t>(row.value_count - 1);
    MEM_B(0, kseg0(record_address(row))) = kNoLabel;
    for (int i = 0; i < row.value_count; i++) {
        // The string indices are repointed, so the record keeps its length.
        const int index = string_index(row, i);
        if (!row.no_yes) {
            MEM_B(1 + i, kseg0(record_address(row))) = static_cast<int8_t>(index);
        }
        const uint32_t slot = string_slot(rdram, index);
        row.saved_pointers[i] = MEM_W(0, kseg0(slot));
        const uint32_t text = row.strings + static_cast<uint32_t>(i) * kStringStride;
        write_string(rdram, text, words[static_cast<size_t>(i)]);
        MEM_W(0, kseg0(slot)) = static_cast<int32_t>(kseg0(text));
    }
}

// Gives the option back and returns the value the row was left at.
int8_t give_back(uint8_t* rdram, Borrowed& row) {
    const int8_t value = MEM_B(row.option, kseg0(kValues));
    MEM_B(row.option, kseg0(kValues)) = row.saved_value;
    MEM_B(row.option, kseg0(kMinimums)) = row.saved_minimum;
    MEM_B(row.option, kseg0(kMaximums)) = row.saved_maximum;
    for (int i = 0; i < row.record_length(); i++) {
        MEM_B(i, kseg0(record_address(row))) = row.saved_record[i];
    }
    for (int i = 0; i < row.value_count; i++) {
        MEM_W(0, kseg0(string_slot(rdram, string_index(row, i)))) = row.saved_pointers[i];
    }
    return value;
}

std::string volume_words(int volume) {
    volume = volume < 0 ? 0 : volume > conker::audio::kMaxVolume ? conker::audio::kMaxVolume : volume;
    if (volume == 0) {
        return "VOLUME OFF";
    }
    char text[32];
    std::snprintf(text, sizeof(text), "VOLUME %d%%", volume * 10);
    return text;
}

std::string scale_words(Mode mode, int scale) {
    const int width = mode == Mode::Windowed ? conker::display::window_picture_width(scale)
                                             : conker::display::screen_picture_width(scale);
    char text[32];
    std::snprintf(text, sizeof(text), "%d X %d", width, conker::display::kPictureHeight * scale);
    return text;
}

// The resolution row's choices for the mode, and which one is in use.
void list_scales(Mode mode) {
    g_scales.clear();
    int current;
    if (mode == Mode::Windowed) {
        for (int scale = conker::display::kMinScale; scale <= conker::display::window_max(); scale++) {
            g_scales.push_back(scale);
        }
        current = conker::display::window_scale();
    } else {
        for (int scale = conker::display::kMinScale; scale <= conker::display::screen_max(); scale++) {
            g_scales.push_back(scale);
        }
        current = conker::display::screen_scale();
    }
    g_scale_index = 0;
    for (size_t i = 0; i < g_scales.size(); i++) {
        if (g_scales[i] == current) {
            g_scale_index = static_cast<int>(i);
        }
    }
}

int wrap(int index) {
    const int count = static_cast<int>(g_scales.size());
    return ((index % count) + count) % count;
}

std::string aa_words(const AaChoice& choice) {
    if (choice.supersample) {
        return "SUPERSAMPLING";
    }
    return choice.samples <= 1 ? "ANTIALIASING OFF" : "ANTIALIASING " + std::to_string(choice.samples) + "X";
}

// The anti-aliasing row's choices on this GPU, and which one is in use.
void list_aa() {
    g_aa_choices.clear();
    g_aa_index = 0;
    const uint32_t supported = conker::display::antialiasing_supported();
    const int current = conker::display::antialiasing();
    const bool supersampled = conker::display::supersampling();
    int best = 1;  // the most samples up to 4, used with supersampling
    for (int samples : {1, 2, 4, 8}) {
        if ((supported & static_cast<uint32_t>(samples)) != 0) {
            if (samples == current && !supersampled) {
                g_aa_index = static_cast<int>(g_aa_choices.size());
            }
            g_aa_choices.push_back({samples, false});
            if (samples <= 4) {
                best = samples;
            }
        }
    }
    if (supersampled) {
        g_aa_index = static_cast<int>(g_aa_choices.size());
    }
    g_aa_choices.push_back({best, true});
}

const AaChoice& aa_at(int index) {
    const int count = static_cast<int>(g_aa_choices.size());
    return g_aa_choices[static_cast<size_t>(((index % count) + count) % count)];
}

}  // namespace

// Before func_151DF1BC's `jal func_151E3344` ($a0 = the options to show).
extern "C" void conker_display_options_begin(uint8_t* rdram, recomp_context* ctx) {
    // Not online, where the page is the game's own: every machine runs it with the host's pad, so these
    // rows put each machine's own words (its volume, its window's sizes) into the frame's text, which is
    // game memory, and the host's stick changed every guest's volume, window and resolution.
    if (conker::net::active() || conker::net::in_place()) {
        return;
    }
    if (!display_options_enabled() || static_cast<uint32_t>(ctx->r4) != kOptionsPageMask ||
        !record_matches(rdram, g_mode_row) || !record_matches(rdram, g_scale_row) ||
        !record_matches(rdram, g_shape_row) || !record_matches(rdram, g_packs_row) ||
        !record_matches(rdram, g_sharp_row) || !record_matches(rdram, g_volume_row) ||
        !record_matches(rdram, g_mouse_row)) {
        return;
    }
    // The page opened again (not drawn for a while; B, the only way out of the GRAPHICS page, comes
    // back here first): it starts on OPTIONS. Long enough not to be a hitch.
    const auto now = std::chrono::steady_clock::now();
    if (now - g_last_call > std::chrono::seconds(5)) {
        g_graphics_open = false;
    }
    g_last_call = now;
    g_controls_shown = false;
    g_distance_shown = false;
    g_rate_shown = false;
    g_aa_shown = false;

    if (!g_graphics_open) {
        const int volume = conker::audio::volume();
        borrow(rdram, g_volume_row, kVolumeMiddle, {volume_words(volume - 1), volume_words(volume), volume_words(volume + 1)});
        ctx->r4 |= 1u << g_volume_row.option;

        g_controls_shown = conker::debug_menu::controls_available();
        if (g_controls_shown) {
            borrow(rdram, g_mouse_row, 0, {"CONTROLS", "CONTROLS"});
            ctx->r4 |= 1u << g_mouse_row.option;
        }
        // GRAPHICS: option 10's five values all say it; a step either way, or A, opens the page.
        borrow(rdram, g_sharp_row, kCarouselMiddle, {"GRAPHICS", "GRAPHICS", "GRAPHICS", "GRAPHICS", "GRAPHICS"});
        ctx->r4 |= 1u << g_sharp_row.option;
        lay_out(static_cast<uint32_t>(ctx->r4));
        start_sticks(rdram);
        g_selected_before = MEM_BU(0, kseg0(kSelected));
        g_active = true;
        return;
    }

    // The GRAPHICS page: only its rows, without the sound row and CHEATS. The engine's options are
    // set up in its order here; lay_out draws them in kGraphicsOrder.
    ctx->r4 = 0;
    const bool sharp = conker::display::sharp();
    const char* const same = sharp ? "SHARP TEXT" : "ORIGINAL TEXT";
    const char* const other = sharp ? "ORIGINAL TEXT" : "SHARP TEXT";
    borrow(rdram, g_sharp_row, kCarouselMiddle, {same, other, same, other, same});
    ctx->r4 |= 1u << g_sharp_row.option;

    const Mode mode = conker::display::current();
    g_shown_mode = static_cast<int8_t>(mode);
    borrow(rdram, g_mode_row, g_shown_mode, {"WINDOWED", "BORDERLESS", "FULL SCREEN"});

    g_shown_shape = conker::display::widescreen(mode) ? 1 : 0;
    borrow(rdram, g_shape_row, g_shown_shape, {"4:3", "WIDESCREEN"});

    list_scales(mode);
    std::vector<std::string> words;
    for (int i = -kCarouselMiddle; i < g_scale_row.value_count - kCarouselMiddle; i++) {
        words.push_back(scale_words(mode, g_scales[static_cast<size_t>(wrap(g_scale_index + i))]));
    }
    borrow(rdram, g_scale_row, kCarouselMiddle, words);

    ctx->r4 |= (1u << g_mode_row.option) | (1u << g_shape_row.option) | (1u << g_scale_row.option);

    list_aa();
    g_aa_shown = true;
    if (g_aa_shown) {
        borrow(rdram, g_volume_row, kVolumeMiddle,
               {aa_words(aa_at(g_aa_index - 1)), aa_words(aa_at(g_aa_index)), aa_words(aa_at(g_aa_index + 1))});
        ctx->r4 |= 1u << g_volume_row.option;
    }

    g_distance_shown = true;
    g_shown_distance = conker::display::distant_detail() ? 0 : 1;
    borrow(rdram, g_mouse_row, g_shown_distance, {"DISTANT DETAIL ON", "DISTANT DETAIL OFF"});
    ctx->r4 |= 1u << g_mouse_row.option;

    g_shown_packs = conker::display::texture_packs() ? 0 : 1;
    borrow(rdram, g_packs_row, g_shown_packs, {"TEXTURE PACKS", "N64 TEXTURES"});
    ctx->r4 |= 1u << g_packs_row.option;

    // Not online: the session plays at the host's frame rate.
    g_rate_shown = !conker::net::active() && !conker::net::in_place() && record_matches(rdram, g_rate_row) &&
                   record_matches(rdram, g_interpolation_row);
    if (g_rate_shown) {
        g_shown_rate = conker::frame_rate::sixty_fps() ? 1 : 0;
        borrow(rdram, g_rate_row, g_shown_rate, {"30 FPS", "60 FPS"});
        g_shown_interpolation = conker::frame_rate::smooth() ? 1 : 0;
        borrow(rdram, g_interpolation_row, g_shown_interpolation, {"FRAME INTERPOLATION OFF", "FRAME INTERPOLATION ON"});
        ctx->r4 |= (1u << g_rate_row.option) | (1u << g_interpolation_row.option);
    }
    lay_out(static_cast<uint32_t>(ctx->r4));
    start_sticks(rdram);
    g_selected_before = MEM_BU(0, kseg0(kSelected));
    g_active = true;
}

// After that call: take the rows' values and give the options back.
extern "C" void conker_display_options_end(uint8_t* rdram, recomp_context* /*ctx*/) {
    if (!g_active) {
        return;
    }
    g_active = false;
    MEM_B(0, kseg0(kSelected)) =
        static_cast<int8_t>(follow_page_order(g_selected_before, MEM_BU(0, kseg0(kSelected))));
    uint16_t buttons;
    float x;
    float y;
    conker::frame_input::read(&buttons, &x, &y, 0);
    const bool a_pressed = (buttons & conker::input::kA) != 0 && !g_a_was_held;
    g_a_was_held = (buttons & conker::input::kA) != 0;
    // The page's own buttons this frame, which func_151DF1BC reads after this call: B leaves OPTIONS.
    const uint32_t menu = static_cast<uint32_t>(MEM_W(0, kseg0(kMenuState)));
    const bool menu_ok = menu >= 0x80000000u && menu < 0x80800000u;

    if (!g_graphics_open) {
        const int8_t volume_step = static_cast<int8_t>(give_back(rdram, g_volume_row) - kVolumeMiddle);
        const bool controls_stepped = g_controls_shown && give_back(rdram, g_mouse_row) != 0;
        const bool graphics_stepped = give_back(rdram, g_sharp_row) != kCarouselMiddle;
        const int selected = MEM_BU(0, kseg0(kSelected));
        if (volume_step != 0) {
            conker::audio::set_volume(conker::audio::volume() + (volume_step > 0 ? 1 : -1));
        } else if (controls_stepped || (g_controls_shown && a_pressed && selected == g_mouse_row.option)) {
            conker::debug_menu::open_controls();
        } else if (graphics_stepped || (a_pressed && selected == g_sharp_row.option)) {
            g_graphics_open = true;
            g_page_switched = true;
            MEM_B(0, kseg0(kSelected)) = static_cast<int8_t>(g_mode_row.option);  // its first row
            if (menu_ok) {
                MEM_HU(kMenuButtons, kseg0(menu)) &= static_cast<uint16_t>(~(kMenuA | kMenuB));
            }
        }
        return;
    }

    // B on the GRAPHICS page goes back to OPTIONS, on its GRAPHICS row, instead of leaving.
    if (menu_ok && (MEM_HU(kMenuButtons, kseg0(menu)) & kMenuB) != 0) {
        MEM_HU(kMenuButtons, kseg0(menu)) &= static_cast<uint16_t>(~(kMenuA | kMenuB));
        g_graphics_open = false;
        g_page_switched = true;
        MEM_B(0, kseg0(kSelected)) = static_cast<int8_t>(g_sharp_row.option);
    }
    const int8_t mode = give_back(rdram, g_mode_row);
    const int8_t shape = give_back(rdram, g_shape_row);
    const int8_t step = static_cast<int8_t>(give_back(rdram, g_scale_row) - kCarouselMiddle);
    const int8_t sharp_step = static_cast<int8_t>(give_back(rdram, g_sharp_row) - kCarouselMiddle);
    int8_t aa_step = 0;
    if (g_aa_shown) {
        g_aa_shown = false;
        aa_step = static_cast<int8_t>(give_back(rdram, g_volume_row) - kVolumeMiddle);
    }
    const int8_t packs = give_back(rdram, g_packs_row);
    int8_t distance = g_shown_distance;
    if (g_distance_shown) {
        g_distance_shown = false;
        distance = give_back(rdram, g_mouse_row);
    }
    if (g_rate_shown) {
        g_rate_shown = false;
        const int8_t rate = give_back(rdram, g_rate_row);
        if (rate != g_shown_rate) {
            conker::frame_rate::request_sixty_fps(rate == 1);
        }
        const int8_t interpolation = give_back(rdram, g_interpolation_row);
        if (interpolation != g_shown_interpolation) {
            conker::frame_rate::request_smooth(interpolation == 1);
        }
    }
    if (sharp_step != 0) {
        conker::display::request_sharp(!conker::display::sharp());
    } else if (mode != g_shown_mode && mode >= 0 && mode < conker::display::kModeCount) {
        conker::display::request(static_cast<Mode>(mode));
    } else if (shape != g_shown_shape) {
        conker::display::request_widescreen(static_cast<Mode>(g_shown_mode), shape == 1);
    } else if (step != 0 && g_scales.size() > 1) {
        const int scale = g_scales[static_cast<size_t>(wrap(g_scale_index + (step > 0 ? 1 : -1)))];
        if (static_cast<Mode>(g_shown_mode) == Mode::Windowed) {
            conker::display::request_window_scale(scale);
        } else {
            conker::display::request_screen_scale(scale);
        }
    } else if (aa_step != 0) {
        const AaChoice& choice = aa_at(g_aa_index + (aa_step > 0 ? 1 : -1));
        conker::display::request_antialiasing(choice.samples);
        conker::display::request_supersampling(choice.supersample);
    } else if (distance != g_shown_distance) {
        conker::display::request_distant_detail(distance == 0);
    } else if (packs != g_shown_packs) {
        conker::display::request_texture_packs(packs == 0);
    }
}

// In func_151E3344 before it draws the joysticks at 0x94 +- $s0: further apart for these rows.
extern "C" void conker_display_options_sticks(uint8_t* rdram, recomp_context* ctx) {
    const int selected = MEM_BU(0, kseg0(kSelected));
    if (g_active && (selected == g_mode_row.option || selected == g_shape_row.option ||
                     selected == g_scale_row.option || selected == g_packs_row.option ||
                     selected == g_sharp_row.option || selected == g_volume_row.option ||
                     selected == g_mouse_row.option || selected == g_rate_row.option ||
                     selected == g_interpolation_row.option)) {
        ctx->r16 += kStickSpread;
        // SUPERSAMPLING and DISTANT DETAIL OFF run under them too.
        if (g_graphics_open && selected == g_volume_row.option) {
            ctx->r16 += kWideWordSpread;
        }
        if (g_graphics_open && selected == g_mouse_row.option) {
            ctx->r16 += kDistantDetailSpread;
        }
        if (selected == g_interpolation_row.option) {
            ctx->r16 += kInterpolationSpread;
        }
    }
}

// In func_151E3344 before `addiu $s2, $s2, 0x22`, which moves $s2 to the next row's y ($s0 = the
// option just placed). The row is drawn at the y just stored from $s2, which is replaced by the
// row's place on this page.
extern "C" void conker_display_options_row_y(uint8_t* rdram, recomp_context* ctx) {
    const int option = static_cast<int>(ctx->r16);
    if (g_active && option >= 0 && option < kMaxRows) {
        MEM_W(kRowYSlot, ctx->r29) = g_option_y[option];
    }
}

// In func_151E3344 once it has placed the joysticks ($s1 = 0x46 + 0x22 * the row they are moving
// through, from D_8008FDE4 towards the selected row): the same rows' y.
extern "C" void conker_display_options_stick_y(uint8_t* rdram, recomp_context* ctx) {
    if (!g_active) {
        return;
    }
    const int from = MEM_B(0, kseg0(kStickFrom));
    const int to = MEM_W(kStickToSlot, ctx->r29);
    const uint32_t bits = static_cast<uint32_t>(MEM_W(0, kseg0(kStickProgress)));
    float progress;
    std::memcpy(&progress, &bits, sizeof(progress));
    const float y = static_cast<float>(row_y(from)) + progress * static_cast<float>(row_y(to) - row_y(from));
    ctx->r17 = static_cast<int32_t>(y);
}

nlohmann::json conker::status::display_options() {
    return enhancement("display_options", "Display options", display_options_enabled(), "CONKER_DISPLAY_OPTIONS");
}
