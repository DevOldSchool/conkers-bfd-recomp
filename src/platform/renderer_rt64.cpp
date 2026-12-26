// RT64 renderer context for the runtime (CONKER_RENDERER=rt64).
//
// RT64 interprets the game's display lists in HLE; Conker's F3DEX2CBFD microcode is supported
// through tools/patches/rt64-f3dex2cbfd.patch. The context runs on ultramodern's gfx thread, the
// window it draws into is created on the main thread (src/platform/window_sdl.cpp).
//
// RT64 renders at the whole multiple of the game's picture that covers the window height (its
// WindowIntegerScale default), which follows the window when it is resized or made full screen.
// Instead it renders at the multiple chosen in OPTIONS for the mode (src/platform/display_mode.hpp)
// and scales it to fill the window or screen, or presents it at its own size, centered
// (presentation.nativeSize, tools/patches/rt64-native-size.patch). A window opens at its multiple,
// so the two differ there only once it is resized by hand.
//
// In widescreen RT64 expands the picture to the window's or screen's shape (AspectRatio::Expand): it
// widens the game's perspective projections and the frame buffer, so more of the scene shows at the
// sides rather than the picture being stretched. 2D rectangles stay centered in the 4:3 area unless
// they span the whole width, so the HUD and menus keep their place and full-screen fills reach the
// edges. An untextured rectangle that reaches only one side, like the black around the circle wipe
// that opens and closes a scene, is stretched to that side of the screen (rect.extendEdgeRects,
// tools/patches/rt64-edge-rects.patch). The pause menu shows the paused scene at its full width,
// without the game's blur (src/enhancements/display_options/widescreen_copies.cpp). The game still culls to its own 4:3
// view, so an object can appear late at the far sides.
//
// Texture packs in RT64's replacement format (a folder, .rtz or .zip with an rt64.json that maps
// texture hashes to images) load from mods (.rtz only) then texture_packs, in name order within
// each folder. Where two packs replace the same texture the later pack wins.
// CONKER_TEXTURE_PACKS=0 loads none. Before them come the built-in sharper font and menus, made from
// the ROM (src/enhancements/sharp_font/sharp_font.cpp, src/enhancements/sharp_menus/sharp_menus.cpp),
// so a pack can replace them. They load with the first graphics task, once the game has loaded the
// ROM, except the menus and button pictures: those take a second or two to make, so they join while
// the game starts (change_packs). With an Xbox or PlayStation pad or the keyboard, its button pictures come after the user's
// packs too, so they win over a pack's N64 buttons (src/enhancements/pad_icons/pad_icons.cpp),
// whatever the OPTIONS menu's text choice. When the pad changes only its pictures are replaced
// (change_packs), as loading an HD pack again stops the game for a moment. CONKER_DUMP_TEXTURES=<dir> writes each texture the game
// loads to <dir> once, as RT64's <hash>.v5.png, .tmem and .tile.json files, to start a pack from.
// With any of them loaded, the rectangles the game draws text glyphs with are widened so a replaced
// glyph is not cut off (src/platform/font_rects.cpp).
//
// Command buffers the GPU fails are logged with the RT64 worker that sent them and the renderer's
// recent resource changes, noted here (src/platform/gpu_faults.cpp).
#if defined(_WIN32)
// Before ultramodern's headers include a lean windows.h: RT64's D3D12 and DXC headers need the COM
// types it leaves out.
#include <windows.h>
#endif
#if defined(__linux__)
#include <dlfcn.h>
#include <link.h>
#endif
#include "platform/renderer_rt64.hpp"
#include "platform/data_folder.hpp"
#include "platform/texture_pack_paths.hpp"
#include "platform/present_focus.hpp"
#include "platform/render_debug.hpp"
#include "runtime/memory.hpp"
#include "runtime/perf_log.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <future>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

#include "enhancements/pad_icons/pad_icons.hpp"
#include "enhancements/sharp_font/sharp_font.hpp"
#include "enhancements/sharp_menus/sharp_menus.hpp"
#include "enhancements/frame_rate/frame_rate.hpp"
#include "enhancements/frame_rate/latency.hpp"
#include "fixes/frame_effects.hpp"
#include "fixes/soft_glows.hpp"
#include "gbi/rt64_gbi.h"
#include "common/rt64_thread.h"
#include "hle/rt64_application.h"
#include "render/rt64_render_target.h"
#include "hle/rt64_interpreter.h"
#include "hle/rt64_state.h"
#include "librecomp/game.hpp"
#include "ultramodern/error_handling.hpp"
#include "platform/font_rects.hpp"
#include "platform/gpu_faults.hpp"
#include "platform/input.hpp"
#include "platform/object_picker_rt64.hpp"
#include "render/rt64_texture_cache.h"
#include "rhi/rt64_render_hooks.h"
#include "runtime/frame_input.hpp"
#include "net/net_play.hpp"
#include "runtime/snapshot.hpp"
#include "platform/display_mode.hpp"
#include "plume_render_interface.h"

namespace conker::renderer {

namespace {

#if defined(__linux__)
// Keeps every library loaded now (the Vulkan loader and its GPU driver among them) loaded until the
// process ends. When RT64 shuts down, the loader unloads the driver, and a driver that set a
// thread-local value on the gfx thread (Mesa's do) leaves a destructor behind that runs from the
// unloaded library as the thread exits: a crash on every quit, which the next start reports.
void keep_libraries_loaded() {
    std::vector<std::string> names;
    dl_iterate_phdr([](dl_phdr_info* info, size_t, void* out) -> int {
        if (info->dlpi_name != nullptr && info->dlpi_name[0] != '\0') {
            static_cast<std::vector<std::string>*>(out)->push_back(info->dlpi_name);
        }
        return 0;
    }, &names);
    // Not from inside dl_iterate_phdr, which holds the loader's lock.
    for (const std::string& name : names) {
        dlopen(name.c_str(), RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
    }
}
#endif

uint8_t dmem[0x1000];
uint8_t imem[0x1000];
uint32_t mi_intr_reg = 0;
uint32_t dpc_start_reg = 0;
uint32_t dpc_end_reg = 0;
uint32_t dpc_current_reg = 0;
uint32_t dpc_status_reg = 0;
uint32_t dpc_clock_reg = 0;
uint32_t dpc_bufbusy_reg = 0;
uint32_t dpc_pipebusy_reg = 0;
uint32_t dpc_tmem_reg = 0;
unsigned char dummy_rom_header[0x40];

void dummy_check_interrupts() {}

// CONKER_RENDER_SELFTEST=<task>:<kind>: at that graphics task, a display list or task of the kind a
// hostile host's snapshot could leave in game memory is drawn, and RT64 must refuse it:
//   ucode     the task names microcode that is not Conker's: the game stops (Q2)
//   vertex    vertices, a full sync, then a modify and a triangle on the old slots: both dropped (Q1)
//   extended  the extended GBI's RDRAM-extending and vertex-segment commands: ignored (Q5)
//   dlstack   a list that calls itself: stopped at the depth limit, nothing left behind (Q6)
//   loadtile  a texture load with its rows reversed: skipped at once (Q7)
//   image     drawn as the online "my view" draws, from a copy of the game's memory: vertices and a
//             texture at the last of the 16 MiB of offsets RT64 takes, which are the copy's own memory
// The lists are written to RDRAM above the game's 4 MiB, which it does not use.
struct RenderSelfTest {
    uint64_t task = 0;
    std::string kind;
};

const RenderSelfTest& render_self_test() {
    static const RenderSelfTest test = [] {
        RenderSelfTest t;
        const char* spec = std::getenv("CONKER_RENDER_SELFTEST");
        char* end = nullptr;
        if (spec != nullptr) {
            t.task = std::strtoull(spec, &end, 0);
            if (*end == ':') {
                t.kind = end + 1;
            }
        }
        return t;
    }();
    return test;
}

constexpr uint32_t kTestList = 0x80600000;     // the lists
constexpr uint32_t kTestData = 0x80610000;     // vertices and texels (zero)
constexpr uint32_t kTestZeroes = 0x80620000;   // not any microcode RT64 knows

struct TestList {
    uint8_t* rdram;
    uint32_t at = kTestList;
    void command(uint32_t w0, uint32_t w1) {
        std::memcpy(rdram + (at - 0x80000000u), &w0, 4);  // RDRAM holds host-order 32-bit words
        std::memcpy(rdram + (at - 0x80000000u) + 4, &w1, 4);
        at += 8;
    }
};

void report_self_test(const char* kind, bool pass, const std::string& detail) {
    std::printf("[conker] render self-test (%s): %s, %s\n", kind, pass ? "PASS" : "FAIL", detail.c_str());
    std::fflush(stdout);
}

// Runs the self-test's list after the game's for the task (the RDP state is then the game's).
void run_render_self_test(RT64::Application& app, const std::string& kind) {
    uint8_t* rdram = app.core.RDRAM;
    std::memset(rdram + (kTestData - 0x80000000u), 0, 0x10000);
    TestList list{rdram};
    RT64::State& state = *app.state;
    RT64::RSP& rsp = *state.rsp;
    if (kind == "vertex") {
        for (int i = 0; i < 64; i++) {
            list.command(0x01010020u, kTestData);  // G_VTX: 16 vertices into slots 0-15
        }
        list.command(0xE9000000u, 0);              // G_RDPFULLSYNC: the workload moves on
        list.command(0x02100000u, 0xDEADBEEFu);    // G_MODIFYVTX: slot 0's colour
        list.command(0x05000204u, 0);              // G_TRI1: slots 0, 1, 2
        list.command(0xE9000000u, 0);
        list.command(0xDF000000u, 0);              // G_ENDDL
        const uint32_t dropped = rsp.droppedVertexCommands;
        app.processDisplayLists(rdram, kTestList & 0x3FFFFFF, 0, true);
        const uint32_t now = rsp.droppedVertexCommands - dropped;
        report_self_test("vertex", now >= 2, std::to_string(now) + " commands on old vertex slots dropped");
    }
    if (kind == "extended") {
        list.command(0xE0525464u, 0x10000064u);    // G_SPNOOP hook: enable the extended GBI as 0x64
        list.command(0x6400002Cu, 1);              // G_EX_SETRDRAMEXTENDED_V1 on
        list.command(0x64000031u, 1u | (15u << 1)); // G_EX_SETVERTEXSEGMENT_V1: element 15 on
        list.command(0xFFFFFFF0u, 0);
        list.command(0x01010020u, 0xC0000000u);    // G_VTX from an extended address (1 GiB in)
        list.command(0xE0525464u, 0x20000000u);    // disable the extended GBI
        list.command(0xE9000000u, 0);
        list.command(0xDF000000u, 0);
        app.processDisplayLists(rdram, kTestList & 0x3FFFFFF, 0, true);
        bool segments = false;
        for (bool on : rsp.extended.vertexSegmentEnabled) {
            segments = segments || on;
        }
        report_self_test("extended", !state.extended.extendRDRAM && !segments,
                         std::string("extended RDRAM ") + (state.extended.extendRDRAM ? "on" : "off") + ", vertex segments " +
                             (segments ? "on" : "off"));
    }
    if (kind == "dlstack") {
        list.command(0xDE000000u, kTestList & 0x3FFFFFF);  // G_DL (called): itself
        list.command(0xDF000000u, 0);
        app.processDisplayLists(rdram, kTestList & 0x3FFFFFF, 0, true);
        const size_t depth = state.returnAddressStack.size();
        report_self_test("dlstack", depth <= RT64::State::ReturnAddressStackLimit,
                         std::to_string(depth) + " return addresses left after the list");
    }
    if (kind == "loadtile") {
        list.command(0xFD100000u, kTestData);      // G_SETTIMG: RGBA16, 1 texel wide
        list.command(0xF5100000u, 0x07000000u);    // G_SETTILE: load tile, line 0
        list.command(0xF4000400u, 0x0703C000u);    // G_LOADTILE: rows 256 down to 0
        list.command(0xE9000000u, 0);
        list.command(0xDF000000u, 0);
        const auto start = std::chrono::steady_clock::now();
        app.processDisplayLists(rdram, kTestList & 0x3FFFFFF, 0, true);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        report_self_test("loadtile", ms < 1000.0, "the list took " + std::to_string(static_cast<int>(ms)) + " ms");
    }
    if (kind == "image") {
        // conker::memory::reserve_draw_image says why: a heap buffer of RDRAM's size ended 8 MiB short
        // of these offsets.
        uint8_t* const image = conker::memory::reserve_draw_image();  // kept: the test runs once
        if (image == nullptr) {
            report_self_test("image", false, "no draw image");
            return;
        }
        std::memcpy(image, rdram, 0x800000);
        TestList in_image{image};
        in_image.command(0x01010020u, 0x00FFFF00u);  // G_VTX: 16 vertices, the 16 MiB's last 256 bytes
        in_image.command(0xFD100000u, 0x00FFFFF8u);  // G_SETTIMG: RGBA16, at its last word
        in_image.command(0xF5100000u, 0x07000000u);  // G_SETTILE: the load tile
        in_image.command(0xF3000000u, 0x073FF000u);  // G_LOADBLOCK: 1024 texels, on past the 16 MiB
        in_image.command(0xE9000000u, 0);
        in_image.command(0xDF000000u, 0);
        uint8_t* const own = state.RDRAM;
        state.RDRAM = image;
        app.processDisplayLists(image, kTestList & 0x3FFFFFF, 0, true);
        state.RDRAM = own;
        const bool zero = std::all_of(image + 0x00FFFF00u, image + 0x01001000u, [](uint8_t b) { return b == 0; });
        report_self_test("image", zero, "a list drawn from a copy of the game's memory read offsets 0xFFFF00 to 0x10007F8 "
                                        "of the copy's own reservation");
    }
}

// Graphics tasks run Conker's own microcode (F3DEX2CBFD) only. The task's microcode pointer is game
// data, and RT64 picks its command handlers by the bytes there, so any other microcode, or none, comes
// from memory this run cannot trust.
void require_conker_microcode(RT64::Application& app, const OSTask* task) {
    const RT64::GBI* gbi = app.interpreter->hleGBI;
    if (gbi == nullptr || gbi->ucode != RT64::GBIUCode::F3DEX2CBFD) {
        std::fprintf(stderr, "[conker] The graphics task names microcode at 0x%08X that is not the game's own: the game's "
                             "memory is not one this run can trust. Stopping.\n",
                     static_cast<uint32_t>(task->t.ucode));
        ULTRAMODERN_QUICK_EXIT();
    }
}

std::mutex g_texture_packs_mutex;
// draw_next_frame_from's images (conker::memory::reserve_draw_image, never a heap buffer: see there),
// under g_frame_memory_mutex: the one filled for the next frame sent, and those free to fill again.
std::mutex g_frame_memory_mutex;
uint8_t* g_frame_memory = nullptr;
std::vector<uint8_t*> g_free_images;

// The next frame's image, the renderer's while it draws from it and free to fill again after.
struct TakenImage {
    uint8_t* memory = nullptr;
    TakenImage() {
        std::lock_guard lock(g_frame_memory_mutex);
        std::swap(memory, g_frame_memory);
    }
    ~TakenImage() {
        if (memory != nullptr) {
            std::lock_guard lock(g_frame_memory_mutex);
            g_free_images.push_back(memory);
        }
    }
    TakenImage(const TakenImage&) = delete;
    TakenImage& operator=(const TakenImage&) = delete;
};
std::timed_mutex g_game_memory_mutex;  // hold_game_memory's
std::vector<std::string> g_texture_packs;  // in use, for texture_packs()
std::string g_gpu_name;                    // after setup, for gpu_name() and graphics_api()
std::string g_graphics_api;

// Whether the C-left and C-right pictures show the right stick swapped (pad_icons::shown): as the
// camera has it, turned back by controller 1's INVERT CAMERA.
bool shown_swap() {
    return conker::input::camera_swapped() != conker::frame_input::inverted(conker::frame_input::Invert::Camera, 0);
}

// The choices the packs in use follow.
struct PackChoice {
    bool sharp = true;  // the OPTIONS menu's text choice
    conker::pad_icons::Style pad = conker::pad_icons::Style::Original;
    bool swapped = true;  // the camera swap the pictures show
    conker::pad_icons::Shown shown{};  // the controls the pictures show, which the CONTROLS page's mapping changes
    bool user = true;  // display::texture_packs()

    bool operator==(const PackChoice&) const = default;
};

PackChoice current_pack_choice() {
    PackChoice choice;
    choice.sharp = conker::display::sharp();
    choice.pad = conker::pad_icons::style();
    choice.swapped = shown_swap();
    choice.shown = conker::pad_icons::shown(choice.pad, choice.swapped);
    choice.user = conker::display::texture_packs();
    return choice;
}

using PadKey = std::tuple<int, bool, conker::pad_icons::Shown>;

// The built-in packs, made once from the ROM, and the user's packs.
struct Packs {
    std::shared_ptr<conker::soft_glows::Pack> glows;
    std::shared_ptr<RT64::FileSystem> font;
    // The menus' two parts (sharp_menus::Part), being made while the game starts.
    std::shared_future<std::shared_ptr<RT64::FileSystem>> title;
    std::shared_future<std::shared_ptr<RT64::FileSystem>> menus;
    // By Style, camera swap and the controls shown (pad_icons::shown), made when first wanted.
    std::map<PadKey, std::shared_ptr<RT64::FileSystem>> buttons;
    // The user's packs' pictures of the B pads in those, the same way (made while the packs are on).
    std::map<PadKey, std::shared_ptr<RT64::FileSystem>> pack_pads;
    std::vector<std::filesystem::path> user;
    // The user's packs' large skull fitted over the death skull (sharp_menus::pack_death_skull),
    // made when first wanted.
    std::shared_ptr<RT64::FileSystem> pack_death_skull;
    std::shared_ptr<RT64::FileSystem> pack_glows;
    bool pack_art_made = false;
};

// How much of the art that takes long to make is in use. The game starts with none of it; then come
// the title's menus, the button pictures and the rest of the menus.
enum class Art { None, Title, Buttons, All };

Art next_art(Art art) { return art == Art::All ? art : static_cast<Art>(static_cast<int>(art) + 1); }

// `closing`, set when the game closes, stops the making of the menus; it outlives the packs.
Packs find_packs(const std::atomic<bool>& closing) {
    using conker::sharp_menus::Part;
    Packs packs;
    packs.title = std::async(std::launch::async, [&closing]() -> std::shared_ptr<RT64::FileSystem> {
        return conker::sharp_menus::enabled() ? conker::sharp_menus::make_pack(Part::Title, closing) : nullptr;
    }).share();
    packs.menus = std::async(std::launch::async, [&closing, title = packs.title] {
        std::shared_ptr<RT64::FileSystem> menus;
        title.wait();  // it has the processor first
        if (conker::sharp_menus::enabled()) menus = conker::sharp_menus::make_pack(Part::Rest, closing);
        if (menus) conker::sharp_menus::dump_packs(title.get(), menus);
        return menus;
    }).share();
    packs.glows = conker::soft_glows::make_pack();
    if (conker::sharp_font::enabled()) {
        packs.font = conker::sharp_font::make_pack(recomp::get_rom());
        if (packs.font) conker::sharp_font::dump_pack(*packs.font);
    }
    const char* setting = std::getenv("CONKER_TEXTURE_PACKS");
    if (setting == nullptr || std::string(setting) != "0") {
        packs.user = conker::renderer::texture_pack_paths(conker::data_folder());
    }
    return packs;
}

// A pack in its place in the order RT64 loads them. Every pack that can come or go while the game
// runs keeps its place, held by an empty pack (with no name) while it is out, so that it can be
// replaced without loading the others again.
struct PackSlot {
    RT64::ReplacementDirectory directory;
    std::string name;
};

PackSlot memory_slot(const std::shared_ptr<RT64::FileSystem>& pack, const std::string& name) {
    static const std::shared_ptr<RT64::FileSystem> empty = [] {
        auto made = std::make_shared<conker::memory_pack::Pack>();
        made->finish();
        return made;
    }();
    return pack ? PackSlot{{pack, name}, name} : PackSlot{{empty, "none"}, ""};
}

// The packs for `choice`: the built-in font and menus only if it is sharp, and its pad's button
// pictures (the redrawn N64 ones also only if sharp; an Xbox or PlayStation pad's and the
// keyboard's always, as they say which button to press). The menus and buttons are left
// out unless `art` asks for them: it waits for the menus, and makes buttons not in `packs` yet, which
// can take seconds in all.
std::vector<PackSlot> pack_slots(Packs& packs, const PackChoice& choice, Art art) {
    using conker::pad_icons::Style;
    Style pad = choice.pad;
    if (pad == Style::N64 && !choice.sharp) pad = Style::Original;
    // The N64 set shows the C buttons themselves, so the camera swap does not change it.
    const bool swapped = choice.swapped || pad == Style::N64;
    const conker::pad_icons::Shown shown = conker::pad_icons::shown(pad, swapped);
    const PadKey key{int(pad), swapped, shown};
    std::shared_ptr<RT64::FileSystem>& buttons = packs.buttons[key];
    if (art >= Art::Buttons && !buttons) buttons = conker::pad_icons::make_pack(pad, shown);
    const std::string buttons_name = std::string("built-in ") + conker::pad_icons::name(pad) + " buttons";
    // An Xbox, PlayStation or keyboard set says which button to press, so it goes after the user's
    // packs and wins over their redrawn N64 buttons (an HD pack replaces most of them); the redrawn
    // N64 set goes before them, so a pack can restyle it.
    const bool buttons_last = pad != Style::N64;
    const std::vector<std::filesystem::path> user_list = choice.user ? packs.user : std::vector<std::filesystem::path>();

    std::vector<PackSlot> slots;
    slots.push_back(memory_slot(packs.glows, "built-in soft glows"));
    slots.push_back(memory_slot(choice.sharp ? packs.font : nullptr, "built-in sharp font"));
    slots.push_back(memory_slot(choice.sharp && art >= Art::Title ? packs.title.get() : nullptr, "built-in sharp title"));
    slots.push_back(memory_slot(choice.sharp && art >= Art::All ? packs.menus.get() : nullptr, "built-in sharp menus"));
    slots.push_back(memory_slot(buttons_last ? nullptr : buttons, buttons_name));
    for (const std::filesystem::path& pack : user_list) {
        slots.push_back({pack, "texture pack " + pack.filename().string()});
    }
    if (!user_list.empty() && !packs.pack_art_made) {
        const conker::memory_pack::UserTextures textures(user_list);
        packs.pack_death_skull = conker::sharp_menus::pack_death_skull(textures);
        if (packs.glows) packs.pack_glows = conker::soft_glows::pack_glows(textures);
        packs.pack_art_made = true;
    }
    slots.push_back(memory_slot(user_list.empty() ? nullptr : packs.pack_glows, "texture packs' soft glows"));
    slots.push_back(memory_slot(user_list.empty() ? nullptr : packs.pack_death_skull, "texture packs' death skull"));
    slots.push_back(memory_slot(buttons_last ? buttons : nullptr, buttons_name));
    // A pack's own pictures of those B pads, loaded after them (pad_icons::pack_pads).
    std::shared_ptr<RT64::FileSystem> pads;
    if (buttons && buttons_last && !user_list.empty()) {
        std::shared_ptr<RT64::FileSystem>& made = packs.pack_pads[key];
        if (!made) made = conker::pad_icons::pack_pads(buttons, user_list);
        pads = made;
    }
    slots.push_back(memory_slot(pads, std::string("texture packs' ") + conker::pad_icons::name(pad) + " B pads"));
    return slots;
}

// Notes the packs now in use, for texture_packs(), the GPU fault log and, if `report`, the log.
void note_packs(const std::vector<PackSlot>& slots, bool loaded, bool report) {
    std::vector<std::string> names;
    for (const PackSlot& slot : slots) {
        if (!slot.name.empty()) names.push_back(slot.name);
    }
    if (names.empty()) {
        conker::gpu_faults::note("texture packs cleared");
    } else {
        std::string event = "texture packs replaced:";
        for (const std::string& name : names) {
            event += (event.back() == ':' ? " " : ", ") + name;
        }
        conker::gpu_faults::note(event + (loaded ? "" : " (not loaded)"));
    }
    if (report) {
        for (const std::string& name : names) {
            std::printf("[conker] %s%s\n", name.c_str(), loaded ? "" : " (not loaded)");
        }
    }
    std::lock_guard lock(g_texture_packs_mutex);
    g_texture_packs = loaded ? names : std::vector<std::string>();
}

// Whether the font's glyphs may be replaced: the built-in font or any user pack is in.
bool font_replaced(const Packs& packs, const PackChoice& choice) {
    return (choice.sharp && packs.font) || (choice.user && !packs.user.empty());
}

// Another choice's packs, made on a thread of their own (Rt64Renderer::change_packs).
struct PackChange {
    PackChoice choice;
    Art art;
    Packs packs;  // with the pictures drawn for it
    std::vector<PackSlot> slots;
    std::vector<RT64::ReplacementSwap> swaps;  // the slots that differ from those in use
};

// `slots` are those in use, and stay so until the change is made.
PackChange prepare_pack_change(RT64::TextureCache& cache, Packs packs, const std::vector<PackSlot>& slots, const PackChoice& choice, Art art) {
    RT64::Thread::setCurrentThreadPriority(RT64::Thread::Priority::Low);  // the game goes first (Windows only: RT64 leaves other systems' alone)
    PackChange change;
    change.choice = choice;
    change.art = art;
    change.packs = std::move(packs);
    change.slots = pack_slots(change.packs, choice, art);
    for (size_t i = 0; i < change.slots.size(); i++) {
        const RT64::ReplacementDirectory& directory = change.slots[i].directory;
        if (i >= slots.size() || directory.fileSystem != slots[i].directory.fileSystem) {
            change.swaps.push_back({static_cast<uint32_t>(i), cache.prepareReplacementDirectory(directory)});
        }
    }
    return change;
}

void start_texture_dump(RT64::Application& app) {
    if (const char* path = std::getenv("CONKER_DUMP_TEXTURES"); path != nullptr && path[0] != '\0') {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        app.state->dumpingTexturesDirectory = path;
        std::printf("[conker] dumping textures to %s\n", path);
    }
}

ultramodern::renderer::SetupResult map_setup_result(RT64::Application::SetupResult result) {
    switch (result) {
        case RT64::Application::SetupResult::Success: return ultramodern::renderer::SetupResult::Success;
        case RT64::Application::SetupResult::DynamicLibrariesNotFound: return ultramodern::renderer::SetupResult::DynamicLibrariesNotFound;
        case RT64::Application::SetupResult::InvalidGraphicsAPI: return ultramodern::renderer::SetupResult::InvalidGraphicsAPI;
        case RT64::Application::SetupResult::GraphicsAPINotFound: return ultramodern::renderer::SetupResult::GraphicsAPINotFound;
        case RT64::Application::SetupResult::GraphicsDeviceNotFound: return ultramodern::renderer::SetupResult::GraphicsDeviceNotFound;
    }
    return ultramodern::renderer::SetupResult::GraphicsDeviceNotFound;
}

class Rt64Renderer final : public ultramodern::renderer::RendererContext {
public:
    Rt64Renderer(uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode) {
        RT64::Application::Core core{};
#if defined(_WIN32)
        core.window = window_handle.window;
#elif defined(__APPLE__)
        core.window.window = window_handle.window;
        core.window.view = window_handle.view;
#else
        core.window = window_handle;
#endif
        core.checkInterrupts = dummy_check_interrupts;
        core.HEADER = dummy_rom_header;
        core.RDRAM = rdram;
        core.DMEM = dmem;
        core.IMEM = imem;
        core.MI_INTR_REG = &mi_intr_reg;
        core.DPC_START_REG = &dpc_start_reg;
        core.DPC_END_REG = &dpc_end_reg;
        core.DPC_CURRENT_REG = &dpc_current_reg;
        core.DPC_STATUS_REG = &dpc_status_reg;
        core.DPC_CLOCK_REG = &dpc_clock_reg;
        core.DPC_BUFBUSY_REG = &dpc_bufbusy_reg;
        core.DPC_PIPEBUSY_REG = &dpc_pipebusy_reg;
        core.DPC_TMEM_REG = &dpc_tmem_reg;

        ultramodern::renderer::ViRegs* vi = ultramodern::renderer::get_vi_regs();
        core.VI_STATUS_REG = &vi->VI_STATUS_REG;
        core.VI_ORIGIN_REG = &vi->VI_ORIGIN_REG;
        core.VI_WIDTH_REG = &vi->VI_WIDTH_REG;
        core.VI_INTR_REG = &vi->VI_INTR_REG;
        core.VI_V_CURRENT_LINE_REG = &vi->VI_V_CURRENT_LINE_REG;
        core.VI_TIMING_REG = &vi->VI_TIMING_REG;
        core.VI_V_SYNC_REG = &vi->VI_V_SYNC_REG;
        core.VI_H_SYNC_REG = &vi->VI_H_SYNC_REG;
        core.VI_LEAP_REG = &vi->VI_LEAP_REG;
        core.VI_H_START_REG = &vi->VI_H_START_REG;
        core.VI_V_START_REG = &vi->VI_V_START_REG;
        core.VI_V_BURST_REG = &vi->VI_V_BURST_REG;
        core.VI_X_SCALE_REG = &vi->VI_X_SCALE_REG;
        core.VI_Y_SCALE_REG = &vi->VI_Y_SCALE_REG;

        conker::gpu_faults::start(rdram);
        plume::renderCommandErrorCallback().store([](const plume::RenderCommandError& error) {
            conker::gpu_faults::report(error.queueName, error.code, error.description, error.faultedEncoders);
        });

        RT64::ApplicationConfiguration app_config;
        app_config.useConfigurationFile = false;
        app_ = std::make_unique<RT64::Application>(core, app_config);

#if defined(__APPLE__)
        app_->userConfig.graphicsAPI = RT64::UserConfiguration::GraphicsAPI::Metal;
#endif
        app_->userConfig.developerMode = developer_mode;
        app_->userConfig.resolution = RT64::UserConfiguration::Resolution::WindowIntegerScale;
        // Multisample anti-aliasing from the GRAPHICS page (4X until the player chooses); RT64's
        // setup turns it off if the GPU cannot draw with that many samples.
        app_->userConfig.antialiasing = rt64_antialiasing(conker::display::antialiasing());
        // Frame interpolation (conker::frame_rate::smooth): RT64 draws pictures between two of the game's
        // frames by matching their draw calls and blending the transforms, at the display's refresh
        // rate, or with CONKER_REFRESH=<hz> at that rate (no faster than the display). It can be
        // switched while the game runs (apply_frame_interpolation).
        if (const char* refresh = std::getenv("CONKER_REFRESH"); refresh != nullptr && refresh[0] != '\0') {
            if (const int hz = std::atoi(refresh); hz > 0) {
                smooth_rate_ = RT64::UserConfiguration::RefreshRate::Manual;
                app_->userConfig.refreshRateTarget = hz;
            }
        }
        // RT64's own teleport check stops blending a transform that speeds up from rest or turns
        // back, which Conker's bones and its camera-relative level pieces do all the time: they
        // snapped in the pictures between frames (flicker). Only a jump of this many world units
        // in one game frame counts as a teleport (CONKER_INTERP_TELEPORT overrides it).
        float teleport = 500.0f;
        if (const char* value = std::getenv("CONKER_INTERP_TELEPORT"); value != nullptr && value[0] != '\0') {
            teleport = static_cast<float>(std::atof(value));
        }
        RT64::SetInterpolationTeleportDistance(teleport);
        // RT64 blends every camera move, so a cut to another shot (a cutscene starting, its shot
        // changes) showed a picture from a camera halfway between the two shots: a flash of a view
        // the game never had, often from inside a wall. A camera whose eye jumps more than this
        // many world units, or that turns more than this many degrees, in one game frame has cut;
        // the fastest camera moves seen are about 45 units a frame at 60 fps.
        // CONKER_INTERP_CUT=<units>,<degrees> overrides them (0,0 blends every move again).
        float cut_distance = 300.0f;
        float cut_degrees = 45.0f;
        if (const char* value = std::getenv("CONKER_INTERP_CUT"); value != nullptr && value[0] != '\0') {
            std::sscanf(value, "%f,%f", &cut_distance, &cut_degrees);
        }
        RT64::SetInterpolationCameraCut(cut_distance, cut_degrees);
        // At 60 fps the game starts a frame in the retrace its predecessor was swapped in, into the
        // other of its two frame buffers, so RT64 can be drawing a newer frame (cleared to black
        // first) into the frame buffer of the picture it is presenting: whole black pictures. Each
        // frame's own picture is presented from a copy (CONKER_INTERP_PRIVATE=0 turns that off).
        const char* private_targets = std::getenv("CONKER_INTERP_PRIVATE");
        RT64::SetInterpolationPrivateTargets(private_targets == nullptr || private_targets[0] != '0');
        applied_smooth_ = conker::frame_rate::smooth();
        app_->userConfig.refreshRate = applied_smooth_ ? smooth_rate_ : RT64::UserConfiguration::RefreshRate::Original;
        if (applied_smooth_) {
            std::printf("[conker] frame interpolation on\n");
        }
        // Every present is counted (the debug menu's SHOW FPS) and, with CONKER_LATENCY_LOG, logged.
        RT64::SetPresentHook([](uint64_t tag, int index, int count) { conker::latency::presented(tag, index, count); });

        uint32_t thread_id = 0;
#if defined(_WIN32)
        thread_id = window_handle.thread_id;
#endif
        setup_result = map_setup_result(app_->setup(thread_id));
        chosen_api = ultramodern::renderer::GraphicsApi::Auto;
        if (setup_result != ultramodern::renderer::SetupResult::Success) {
            std::fprintf(stderr, "[conker] RT64 setup failed (%d)\n", static_cast<int>(setup_result));
            app_ = nullptr;
            return;
        }
#if defined(__linux__)
        keep_libraries_loaded();
#endif
        {
            // The sample counts both of RT64's colour formats and its depth format can be drawn with.
            // RT64 places the samples itself and draws single-sampled without programmable sample
            // positions (SAMPLE_LOCATIONS_REQUIRED), so then there are none.
            uint32_t counts =
                app_->device->getSampleCountsSupported(RT64::RenderTarget::colorBufferFormat(false)) &
                app_->device->getSampleCountsSupported(RT64::RenderTarget::colorBufferFormat(true)) &
                app_->device->getSampleCountsSupported(RT64::RenderTarget::depthBufferFormat());
            if (!app_->device->getCapabilities().sampleLocations) {
                counts = 1;
            }
            conker::display::set_antialiasing_supported(counts);
            // The default: 4X (no measurable cost on Apple silicon, and every GPU RT64 runs on
            // offers it), else 2X, and off on a software renderer, where each sample is CPU work.
            // apply_antialiasing switches to it if setup turned the 4X asked for off.
            int fallback = 1;
            if (app_->device->getDescription().type != plume::RenderDeviceType::CPU) {
                fallback = (counts & 4u) != 0 ? 4 : (counts & 2u) != 0 ? 2 : 1;
            }
            conker::display::set_antialiasing_default(fallback);
            std::printf("[conker] anti-aliasing %dx (default %dx, GPU sample counts mask 0x%x)\n",
                        conker::display::antialiasing(), fallback, counts);
            applied_samples_ = static_cast<int>(app_->userConfig.msaaSampleCount());
        }
        start_texture_dump(*app_);
        install_object_picker();
        conker::frame_effects::use_gpu(true);
        {
            std::lock_guard lock(g_texture_packs_mutex);
            g_gpu_name = app_->device->getDescription().name;
            switch (app_->chosenGraphicsAPI) {
                case RT64::UserConfiguration::GraphicsAPI::D3D12: g_graphics_api = "D3D12"; break;
                case RT64::UserConfiguration::GraphicsAPI::Vulkan: g_graphics_api = "Vulkan"; break;
                case RT64::UserConfiguration::GraphicsAPI::Metal: g_graphics_api = "Metal"; break;
                default: g_graphics_api = "unknown"; break;
            }
        }
    }

    ~Rt64Renderer() override = default;

    bool valid() override { return app_ != nullptr; }

    bool update_config(const ultramodern::renderer::GraphicsConfig& /*old_config*/,
                       const ultramodern::renderer::GraphicsConfig& /*new_config*/) override {
        return true;
    }

    void enable_instant_present() override {
        app_->enhancementConfig.presentation.mode = RT64::EnhancementConfiguration::Presentation::Mode::PresentEarly;
        app_->updateEnhancementConfig();
    }

    void send_dl(const OSTask* task) override {
        conker::perf::Timer task_timer(conker::perf::Part::RendererTask);
        // Not while the game thread holds the game's memory (hold_game_memory). A hold is a frame's
        // drawing at most; one never let go is waited out rather than stopping the picture for good.
        std::unique_lock memory_lock(g_game_memory_mutex, std::defer_lock);
        {
            conker::perf::Timer wait_timer(conker::perf::Part::RendererWait);
            (void)memory_lock.try_lock_for(std::chrono::milliseconds(250));
        }
        // Online, nothing drawn is written back into game memory on any machine: each GPU draws a little
        // differently, and the game reads depth back for the camera (func_1512B1B8), so the games parted
        // at once between two Macs (rt64-online-writeback.patch). The frame buffers above stay written.
        app_->state->protectedRDRAMEnd.store(conker::net::game_memory_end(), std::memory_order_relaxed);
        if (const uint32_t skipped = app_->state->protectedWritesSkipped.load(std::memory_order_relaxed);
            skipped != 0 && reported_skips_ == 0) {
            reported_skips_ = skipped;
            std::printf("[conker] net: the renderer keeps what it draws out of game memory (first at 0x%08X)\n",
                        0x80000000u | app_->state->protectedLastSkipped.load(std::memory_order_relaxed));
        }
        if (conker::snapshot::take_framebuffer_discard()) {
            app_->forgetFramebuffers();
        }
        // The online "my view" may have drawn this frame again in a copy of the game's memory.
        const TakenImage frame_memory;
        // A guest catching up to a session draws one frame in kCatchUpDrawEvery. Online nothing drawn goes
        // back into the game's memory (above), so its game needs no frame drawn, only to be told each is
        // done; drawing them all held a game catching up in a match to about 60 frames a second, twice a
        // 30 fps host's pace and no faster than a 60 fps host's, which it then never caught up with (the
        // host waited a second or more for it at the frame it was to play from). Drawing none left
        // every texture and pipeline of the scene for the first frame after: 225 ms on an M1, which
        // every player then waited out at the frame the one coming back was to play from. The first is
        // drawn, while only this machine waits, and the rest keep up with what comes into view.
        if (conker::net::catching_up()) {
            if (catch_up_tasks_++ % kCatchUpDrawEvery != 0) {
                conker::frame_input::gfx_task_done();
                return;
            }
        } else {
            catch_up_tasks_ = 0;
        }
        const uint32_t task_list = task->t.data_ptr;
        uint8_t* const memory = frame_memory.memory == nullptr ? app_->core.RDRAM : frame_memory.memory;
        // Whether the game drew a frame copy for this task (see apply_display_scale).
        const uint32_t copies = conker::display::frame_copy_count();
        tasks_without_copy_ = copies != seen_copies_ ? 0 : tasks_without_copy_ + 1;
        seen_copies_ = copies;
        // See conker::display::distant_detail: a pack's smaller levels are made when it first loads
        // with the setting on, and kept, so that later switches only change the sampler.
        const bool mips = conker::display::distant_detail();
        const bool prepare_mips = mips && !app_->textureCache->preparePNGMipmaps.exchange(true);
        app_->textureCache->usePNGMipmaps.store(mips);
        update_packs(prepare_mips);
        if (widen_font_rects_) {
            widen_font_rects(memory, task_list);
        }
        update_object_picker();
        const RenderSelfTest& self_test = render_self_test();
        const bool self_test_now = !self_test.kind.empty() && ++tasks_sent_ == self_test.task;
        OSTask test_task;
        if (self_test_now && self_test.kind == "ucode") {
            test_task = *task;
            test_task.t.ucode = static_cast<int32_t>(kTestZeroes);
            std::memset(app_->core.RDRAM + (kTestZeroes - 0x80000000u), 0, 0x2000);
            std::printf("[conker] render self-test (ucode): a task with unknown microcode; the game must stop now\n");
            std::fflush(stdout);
            task = &test_task;
        }
        app_->state->rsp->reset();
        app_->interpreter->loadUCodeGBI(task->t.ucode & 0x3FFFFFF, task->t.ucode_data & 0x3FFFFFF, true);
        require_conker_microcode(*app_, task);
        // The effects the game makes on the CPU over a frame at its swap are made by RT64 after the
        // frame's last draw (src/fixes/frame_effects.cpp).
        if (const uint32_t frame = conker::frame_effects::frame_effects(memory, task_list, &frame_effects_)) {
            request_frame_effects(frame);
        }
        // Online, the session's status in the corner, drawn after the game's frame from a list of its
        // own (net_play.cpp), so the game's memory never holds it.
        const uint32_t list = conker::net::overlay_display_list(app_->core.RDRAM, task_list & 0x3FFFFFF);
        // With frame interpolation, the game's own rate: RT64 otherwise reads it from the VI history,
        // where a frame that took one retrace too many reads as no steady rate and switches
        // interpolation off for a few frames (often under load, as when turning the camera fast).
        apply_frame_interpolation();
        if (applied_smooth_) {
            app_->state->setRefreshRate(conker::frame_rate::sixty_fps() ? 60 : 30);
        }
        if (conker::latency::enabled()) {
            app_->state->nextWorkloadTag.store(conker::latency::take_task_sample(), std::memory_order_relaxed);
        }
        {
            conker::perf::Timer draw_timer(conker::perf::Part::RendererDraw);
            conker::soft_glows::GlowPass light(memory, task_list, packs_.glows.get());
            if (frame_memory.memory == nullptr) {
                app_->processDisplayLists(app_->core.RDRAM, list, 0, true);
            } else {
                draw_from(frame_memory.memory, list);
            }
        }
        if (widen_font_rects_) {
            put_back_font_rects(memory);
        }
        if (self_test_now && self_test.kind != "ucode") {
            run_render_self_test(*app_, self_test.kind);
        }
        conker::frame_input::gfx_task_done();
    }

    void send_dummy_workload(uint32_t /*fb_address*/) override {}

    // The frame's list drawn from a copy of the game's memory (the online "my view"): RT64 reads and
    // writes the copy instead, which has RDRAM's own memory above the game's 4 MiB (the status
    // overlay's list) put in first. What RT64 writes into the copy (frame buffers, and offline the depth
    // the game reads back) goes to RDRAM after, as it would have been written there.
    // `memory` is one of draw_next_frame_from's images: RT64 takes any address in the list as an offset
    // from it, unchecked.
    void draw_from(uint8_t* memory, uint32_t list) {
        constexpr size_t kGame = 0x400000;          // the game's 4 MiB
        constexpr size_t kScratch = 0x7D0000;       // RDRAM's own lists up to 8 MiB (net_play's overlay from 0x7D0000)
        std::memcpy(memory + kScratch, app_->core.RDRAM + kScratch, 0x800000 - kScratch);
        drawn_before_.assign(memory, memory + kGame);
        uint8_t* const rdram = app_->state->RDRAM;
        app_->state->RDRAM = memory;
        app_->processDisplayLists(memory, list, 0, true);
        app_->state->RDRAM = rdram;
        const uint32_t* before = reinterpret_cast<const uint32_t*>(drawn_before_.data());
        const uint32_t* after = reinterpret_cast<const uint32_t*>(memory);
        uint32_t* out = reinterpret_cast<uint32_t*>(rdram);
        for (size_t i = 0; i < kGame / 4; i++) {
            if (after[i] != before[i]) {
                out[i] = after[i];
            }
        }
    }

    void request_frame_effects(uint32_t frame) {
        using conker::frame_effects::Type;
        for (const conker::frame_effects::Effect& effect : frame_effects_) {
            RT64::FramebufferOperation op;
            if (effect.type == Type::Grey) {
                app_->state->requestGreyFromGreen(frame);
                continue;
            }
            if (effect.type == Type::Mosaic) {
                op.type = RT64::FramebufferOperation::Type::FrameMosaic;
                op.frameMosaic = {frame, effect.mosaic.left, effect.mosaic.top, effect.mosaic.right, effect.mosaic.bottom,
                                  effect.mosaic.step};
            } else {
                op.type = RT64::FramebufferOperation::Type::FrameLens;
                op.frameLens = {frame, effect.lens.center_x, effect.lens.center_y, effect.lens.source_x,
                                effect.lens.source_y, effect.lens.radius, effect.lens.strength};
            }
            app_->state->requestFrameEffect(op);
        }
    }

    void update_screen() override {
        apply_display_scale();
        // Catching up to rejoin a session the game runs many frames a retrace: the display lists are
        // still drawn (the game reads the depth back), but the picture is shown twice a second.
        if (conker::net::catching_up()) {
            const auto now = std::chrono::steady_clock::now();
            if (now - last_catch_up_present_ < std::chrono::milliseconds(500)) {
                return;
            }
            last_catch_up_present_ = now;
        }
        // The game culls what lies outside its own 4:3 view; a widened picture needs it to cull to
        // the wider view (src/enhancements/display_options/widescreen_culling.cpp).
        conker::display::set_rendered_aspect(
            !applied_wide_ ? kPictureAspect
            : holding_     ? app_->userConfig.aspectTarget
                           : expanded_aspect());
        app_->updateScreen();
    }

    void shutdown() override {
        if (app_ != nullptr) {
            closing_ = true;
            pack_change_ = {};  // waits for it: it loads textures with the renderer's device
            app_->end();
        }
    }

    uint32_t get_display_framerate() const override {
        return app_->presentQueue->ext.sharedResources->swapChainRate;
    }

    // The scale RT64 picked for the last frame (resolutionMultiplier is only used in Manual mode).
    float get_resolution_scale() const override {
        float scale;
        uint32_t width, height;
        {
            RT64::SharedQueueResources* shared = app_->sharedQueueResources.get();
            std::scoped_lock lock(shared->configurationMutex);
            scale = shared->resolutionScale.y;
            width = shared->swapChainWidth;
            height = shared->swapChainHeight;
        }
        if (scale != reported_scale_) {
            // A new scale resizes the framebuffers, which keep their old contents; discard them, or the
            // two columns at each side of Conker's frame buffer that the game never draws show a stale
            // picture.
            if (reported_scale_ != 0.0f) {
                app_->updateUserConfig(true);
                char event[64];
                std::snprintf(event, sizeof(event), "RT64 scale %gx: frame buffers discarded", scale);
                conker::gpu_faults::note(event);
            }
        }
        // The window's size reaches RT64 a frame after a new scale, so report either change.
        if (scale != reported_scale_ || width != reported_width_ || height != reported_height_) {
            reported_scale_ = scale;
            reported_width_ = width;
            reported_height_ = height;
            std::printf("[conker] RT64 renders at %gx for a %ux%u window\n", scale, width, height);
            char event[64];
            std::snprintf(event, sizeof(event), "RT64 renders at %gx for a %ux%u window", scale, width, height);
            conker::gpu_faults::note(event);
        }
        return scale;
    }

private:
    RT64::UserConfiguration::RefreshRate smooth_rate_ = RT64::UserConfiguration::RefreshRate::Display;
    bool applied_smooth_ = false;

    // Frame interpolation switched on or off (the GRAPHICS page's row, the debug menu).
    void apply_frame_interpolation() {
        const bool smooth = conker::frame_rate::smooth();
        if (smooth == applied_smooth_) {
            return;
        }
        applied_smooth_ = smooth;
        app_->userConfig.refreshRate = smooth ? smooth_rate_ : RT64::UserConfiguration::RefreshRate::Original;
        app_->updateUserConfig(false);
        std::printf("[conker] frame interpolation %s\n", smooth ? "on" : "off");
    }

    static RT64::UserConfiguration::Antialiasing rt64_antialiasing(int samples) {
        switch (samples) {
            case 2: return RT64::UserConfiguration::Antialiasing::MSAA2X;
            case 4: return RT64::UserConfiguration::Antialiasing::MSAA4X;
            case 8: return RT64::UserConfiguration::Antialiasing::MSAA8X;
            default: return RT64::UserConfiguration::Antialiasing::None;
        }
    }

    // Anti-aliasing changed on the GRAPHICS page. RT64 remakes its shaders and render targets for
    // the new sample count (as its own inspector does), waiting for its queues to go idle first, so
    // this runs where updateScreen does; the frame buffers start again empty, like a new resolution.
    int applied_samples_ = 1;
    // See conker::display::distant_detail: RT64's texture LOD scale.
    void apply_distant_detail() {
        const bool sharp = conker::display::distant_detail();
        if (sharp == app_->enhancementConfig.textureLOD.scale) {
            return;
        }
        app_->enhancementConfig.textureLOD.scale = sharp;
        app_->updateEnhancementConfig();
    }

    void apply_antialiasing() {
        int samples = conker::display::antialiasing();
        if ((conker::display::antialiasing_supported() & static_cast<uint32_t>(samples)) == 0) {
            samples = 1;
        }
        if (samples == applied_samples_) {
            return;
        }
        applied_samples_ = samples;
        app_->userConfig.antialiasing = rt64_antialiasing(samples);
        app_->updateMultisampling();
        app_->updateUserConfig(true);
        char event[64];
        std::snprintf(event, sizeof(event), "anti-aliasing %dx: render targets remade", samples);
        conker::gpu_faults::note(event);
        std::printf("[conker] %s\n", event);
    }

    static constexpr float kPictureAspect = float(conker::display::kPictureWidth) / conker::display::kPictureHeight;

    // The picture's shape when Expand widens it to the swap chain's: the swap chain's shape, made up
    // for the columns left out at the sides as Expand does, and never narrower than the picture.
    float expanded_aspect() const {
        float target;
        {
            RT64::SharedQueueResources* shared = app_->sharedQueueResources.get();
            std::scoped_lock lock(shared->configurationMutex);
            target = shared->swapChainHeight > 0
                         ? float(shared->swapChainWidth) / float(shared->swapChainHeight)
                         : 16.0f / 9.0f;
        }
        target *= float(conker::display::kPictureWidth) / (conker::display::kPictureWidth - 2.0f * kUndrawnColumns);
        return target > kPictureAspect ? target : kPictureAspect;
    }

    // RT64 renders at the multiple chosen for the mode, in 4:3 or widened to the window's shape, and
    // either scales it to fill the window or screen or presents it at its own size.
    void apply_display_scale() {
        // While the pause menu draws its copy of the last frame, keep the frame buffers as they are,
        // or the copy is lost (see conker::display::note_frame_copy). Expand follows the swap chain's
        // shape, so a widened picture is pinned to the shape it has for the time being. The hold
        // lasts until the game's frames go by without a copy (send_dl counts them); counting the
        // game's frames rather than time or screen refreshes keeps it through the stall of leaving
        // or entering full screen.
        if (tasks_without_copy_ < kHoldTasks) {
            if (!holding_) {
                holding_ = true;
                conker::gpu_faults::note("pause frame copy: display settings held");
                if (applied_wide_) {
                    app_->userConfig.aspectRatio = RT64::UserConfiguration::AspectRatio::Manual;
                    app_->userConfig.aspectTarget = expanded_aspect();
                    app_->updateUserConfig(false);
                }
            }
            return;
        }
        if (holding_) {
            holding_ = false;
            conker::gpu_faults::note("pause frame copy over: display settings let go");
            applied_scale_ = -1;  // apply whatever is asked for now
        }
        // Nor while the window changes mode: new frame buffers in the middle of leaving or entering
        // a full-screen Space stalled everything (see conker::display::window_changing).
        if (conker::display::window_changing()) {
            return;
        }
        apply_antialiasing();
        apply_distant_detail();
        const conker::display::Mode mode = conker::display::current();
        const bool windowed = mode == conker::display::Mode::Windowed;
        const int scale = windowed ? conker::display::window_scale() : conker::display::screen_scale();
        const bool native = !conker::display::fill(mode);
        const bool wide = conker::display::widescreen();
        const bool supersample = conker::display::supersampling();
        if (scale == applied_scale_ && native == applied_native_ && wide == applied_wide_ &&
            supersample == applied_supersample_) {
            return;
        }
        applied_scale_ = scale;
        applied_native_ = native;
        applied_wide_ = wide;
        applied_supersample_ = supersample;
        conker::display::set_rendered_widescreen(wide);
        app_->userConfig.aspectRatio = wide ? RT64::UserConfiguration::AspectRatio::Expand
                                            : RT64::UserConfiguration::AspectRatio::Original;
        app_->userConfig.resolution = scale > 0 ? RT64::UserConfiguration::Resolution::Manual
                                                : RT64::UserConfiguration::Resolution::WindowIntegerScale;
        // Supersampling: twice the resolution, each 2x2 block averaged down when the picture is presented
        // (tools/patches/rt64-supersampling.patch keeps it in place).
        const int factor = supersample ? 2 : 1;
        app_->userConfig.resolutionMultiplier = (scale > 0 ? scale : 2.0) * factor;
        app_->userConfig.downsampleMultiplier = factor;
        app_->enhancementConfig.presentation.nativeSize = native;
        app_->enhancementConfig.rect.extendEdgeRects = true;  // only acts on a widened picture
        // The game never draws the two frame-buffer columns at each side (in 4:3 they are the picture's
        // black edges). Widened, nothing draws there either, so they are left out of the picture
        // (tools/patches/rt64-edge-rects.patch) instead of showing as thin bars of black or stale pixels.
        app_->enhancementConfig.presentation.expandCropSides = kUndrawnColumns;
        // The picture covers the whole 292x216 frame buffer, but the VI shows only its rows 1 to 214. In a
        // split-screen match nothing redraws rows 0 and 215, so they kept whatever was last drawn there, such as
        // the rocket launcher's scope, as a band at the bottom. They show black instead
        // (tools/patches/rt64-hidden-rows.patch).
        app_->enhancementConfig.presentation.hideEdgeRows = 1;
        app_->updateUserConfig(true);  // see get_resolution_scale
        app_->updateEnhancementConfig();
        conker::gpu_faults::note("display applied: scale " + std::to_string(scale) + (wide ? ", widescreen" : ", 4:3") + (supersample ? ", supersampled" : "") +
                                 (native ? ", native size" : ", filled") + "; frame buffers discarded");
    }

    // Loads every pack again. With an HD pack this takes long enough to see, so it is only for the
    // start and for what changes the user's packs.
    void load_packs(const PackChoice& choice, bool report) {
        pack_change_stale_ = true;
        used_packs_ = choice;
        pack_slots_ = pack_slots(packs_, choice, art_);
        const bool any = std::any_of(pack_slots_.begin(), pack_slots_.end(), [](const PackSlot& slot) { return !slot.name.empty(); });
        bool loaded = false;
        if (any) {
            std::vector<RT64::ReplacementDirectory> directories;
            for (const PackSlot& slot : pack_slots_) directories.push_back(slot.directory);
            loaded = app_->textureCache->loadReplacementDirectories(directories);
        } else {
            app_->textureCache->clearReplacementDirectories();
        }
        note_packs(pack_slots_, loaded, report || (any && !loaded));
        if (!loaded) pack_slots_.clear();
        widen_font_rects_ = loaded && font_replaced(packs_, choice);
    }

    // Follows the pad, the OPTIONS menu's text choice and the controls' mapping. Drawing a pad's
    // pictures takes up to a second, so another thread makes them and loads their textures, and the
    // pictures in use stay until they are ready. The first ones, and the menus', are made the same
    // way while the game starts: nothing shows them before the title.
    void change_packs(const PackChoice& choice) {
        if (!pack_change_.valid()) {
            if (choice == used_packs_ && art_ == Art::All) return;
            pack_change_stale_ = false;
            pack_change_ = std::async(std::launch::async, prepare_pack_change, std::ref(*app_->textureCache), packs_, pack_slots_, choice,
                                      next_art(art_));
            return;
        }
        if (pack_change_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        PackChange change = pack_change_.get();
        packs_.buttons.merge(change.packs.buttons);
        packs_.pack_pads.merge(change.packs.pack_pads);
        if (pack_change_stale_ || !(change.choice == choice)) return;  // changed since: the next frame starts again
        const bool report = change.art == Art::All &&
                            (art_ != Art::All || choice.pad != used_packs_.pad || choice.shown != used_packs_.shown);
        art_ = change.art;
        if (!app_->textureCache->swapReplacementDirectories(change.swaps)) {
            load_packs(choice, report);
            return;
        }
        used_packs_ = choice;
        pack_slots_ = std::move(change.slots);
        widen_font_rects_ = font_replaced(packs_, choice);
        note_packs(pack_slots_, true, report);
    }

    // `load_again`: the user's packs need loading again whatever the choice.
    void update_packs(bool load_again) {
        const PackChoice choice = current_pack_choice();
        if (!packs_loaded_) {
            packs_loaded_ = true;
            packs_ = find_packs(closing_);
            load_packs(choice, false);  // reported when the menus and buttons join them
        } else if (load_again || choice.user != used_packs_.user) {
            load_packs(choice, choice.pad != used_packs_.pad || choice.shown != used_packs_.shown || choice.user != used_packs_.user);
        } else {
            change_packs(choice);
        }
    }

    std::unique_ptr<RT64::Application> app_;
    std::atomic<bool> closing_{false};  // before packs_, whose menus are made with it
    bool packs_loaded_ = false;      // the packs were found (with the first graphics task)
    Packs packs_;
    Art art_ = Art::None;            // moved on by change_packs
    PackChoice used_packs_;          // the choice whose packs are in use
    std::vector<PackSlot> pack_slots_;  // those packs, empty when RT64 has none
    // The change being prepared, and whether every pack was loaded again since it was started, which
    // makes it out of date. After app_, whose device it uses, so it goes first.
    std::future<PackChange> pack_change_;
    bool pack_change_stale_ = false;
    bool widen_font_rects_ = false;  // the built-in font or a texture pack is in use
    std::vector<conker::frame_effects::Effect> frame_effects_;  // the effects on the task's frame
    mutable float reported_scale_ = 0.0f;
    mutable uint32_t reported_width_ = 0;
    mutable uint32_t reported_height_ = 0;
    int applied_scale_ = 0;
    bool applied_supersample_ = false;
    std::chrono::steady_clock::time_point last_catch_up_present_{};
    static constexpr uint32_t kCatchUpDrawEvery = 8;
    uint32_t catch_up_tasks_ = 0;  // the tasks sent while catching up (send_dl)
    bool applied_native_ = false;
    bool applied_wide_ = false;
    static constexpr float kUndrawnColumns = 2.0f;
    bool holding_ = false;  // settings held while the pause menu draws its frame copy
    uint32_t seen_copies_ = 0;
    uint64_t tasks_sent_ = 0;  // graphics tasks so far, for CONKER_RENDER_SELFTEST
    int tasks_without_copy_ = 1 << 20;  // graphics tasks since the last frame copy
    uint32_t reported_skips_ = 0;  // write-backs kept out of game memory (online), once reported
    std::vector<uint8_t> drawn_before_;  // draw_from's copy before RT64 drew from it
    static constexpr int kHoldTasks = 4;
};

} // namespace

void set_present_focus(float x, float y, float width, float height) { RT64::SetPresentFocus({x, y, width, height}); }

void draw_next_frame_from(const uint8_t* rdram, size_t size) {
    std::lock_guard lock(g_frame_memory_mutex);
    // The image a frame never sent was to be drawn from, one drawn from before, or a new one.
    uint8_t* image = g_frame_memory;
    if (image == nullptr && !g_free_images.empty()) {
        image = g_free_images.back();
        g_free_images.pop_back();
    }
    if (image == nullptr) {
        image = conker::memory::reserve_draw_image();
    }
    if (image == nullptr) {
        static bool told = false;
        if (!told) {
            told = true;
            std::fprintf(stderr, "[conker] no memory to draw this player's own view from: the frames show the "
                                 "game's own picture\n");
        }
        return;
    }
    std::memcpy(image, rdram, std::min(size, conker::memory::kDrawImageSize));
    g_frame_memory = image;
}

void hold_game_memory() { g_game_memory_mutex.lock(); }
void release_game_memory() { g_game_memory_mutex.unlock(); }

std::vector<std::string> texture_packs() {
    std::lock_guard lock(g_texture_packs_mutex);
    return g_texture_packs;
}

std::string gpu_name() {
    std::lock_guard lock(g_texture_packs_mutex);
    return g_gpu_name;
}

std::string graphics_api() {
    std::lock_guard lock(g_texture_packs_mutex);
    return g_graphics_api;
}

std::unique_ptr<ultramodern::renderer::RendererContext> create_rt64_render_context(
    uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode) {
    return std::make_unique<Rt64Renderer>(rdram, window_handle, developer_mode);
}

} // namespace conker::renderer
