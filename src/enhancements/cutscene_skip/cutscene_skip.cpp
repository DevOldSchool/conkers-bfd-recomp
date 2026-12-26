// Cutscenes can be skipped with L: ones not watched before, and ones the game never lets you skip,
// such as the new game's opening. Only the ending and the game over film are left to play. Native
// helpers called from the [[patches.hook]] snippets in config/us.toml (func_1501E05C).
// CONKER_SKIP_CUTSCENES=0 keeps the game's rule, where only cutscenes already watched can be
// skipped, and some not at all.
#include <atomic>
#include <cstdint>
#include <cstdlib>

#include "recomp.h"
#include "enhancements/status.hpp"
#include "enhancements/switches.hpp"

namespace {

std::atomic<bool> g_enabled{[] {
    const char* value = std::getenv("CONKER_SKIP_CUTSCENES");
    return value == nullptr || value[0] != '0';
}()};  // the debug menu switches it

bool skip_cutscenes_enabled() { return g_enabled.load(std::memory_order_relaxed); }

constexpr uint32_t kScene = 0x800BE9F0;     // D_800BE9F0: current scene
constexpr uint32_t kScript = 0x800C35E8;    // D_800C35E8[0]: the cutscene script in slot 0
constexpr int32_t kThroneRoom = 0x18;       // the opening (script 1), the ending and game over
constexpr uint8_t kFirstEndingScript = 16;  // 16 to 19 are the final film, each leading to the next
constexpr uint8_t kGameOverScript = 20;

gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

// The final film and the game over film end by holding their last picture, and once the screen has
// stayed faded out for 161 ticks func_151E8214 starts the credits. A skip runs through all of the
// film, ends it and fades back in, so the credits never start. Conker is left in play with no floor
// under him, and func_1506D538 soon counts the fall as a death: a life gone and back to the last
// boss, or a game over. The game over film has its own way out: func_151E4DD8 goes to the title menu
// on L or A.
bool leads_to_credits(uint8_t* rdram) {
    const uint8_t script = MEM_BU(0, kseg0(kScript));
    return MEM_W(0, kseg0(kScene)) == kThroneRoom && script >= kFirstEndingScript &&
           script <= kGameOverScript;
}

}  // namespace

// func_1501E05C decides whether the running cutscene script may be skipped this frame. The intro
// (scene 0x21) has a rule of its own, left alone (see intro_skip.cpp). Otherwise it wants a new L press
// (D_800BE710 & 0x20), D_800C3C9C clear, and then func_1501D2C4(scene, script) to say the script
// has been watched: its bit in the scene's 64-bit mask at D_800C3A60, which func_1501D258 sets as
// a script plays. The remaining conditions stay: more than 30 ticks of the script left (unless
// D_800C3C99), and in func_1501E1B4, which runs the skip, at least 91. The skip (func_1501DF04)
// runs the script's remaining events and ends it, so a skipped cutscene leaves the game as a watched
// one would, except where the game waits on the script's last picture (see leads_to_credits).

// In the title scene, 0x1D, only script 5 reaches the L check; the others return 0. Scripts 2 to 4
// are part of the new game's opening (Conker telling the story in the bar), and script 1 is the
// title's own opening, which the intro skip already passes over (intro_skip.cpp). Called at
// 0x1501E0A4 with the script in $t7, compared with 5 next: it becomes 5, so every title scene
// script goes on to the L check.
extern "C" void conker_skip_title_scripts(uint8_t* /*rdram*/, recomp_context* ctx) {
    if (skip_cutscenes_enabled()) {
        ctx->r15 = 5;
    }
}

// D_800C3C9C makes the running script unskippable, watched or not. func_1501DAAC sets it when a
// script starts with an event 0xE, which every script of the new game's opening has, and
// func_1509C440 can set it during one. Called at 0x1501E128 with it in $t4: it becomes 0.
// Skipped, the opening's scripts still end through their skip handlers (func_1501E81C with code
// 0xF), which go to scene 0x29 where Conker wakes up, from the throne room (0x18 script 1) or the
// bar (0x1D scripts 2 to 4). The scripts passed over are not marked watched, as they never ran.
// The ending and game over have the event too, and there the game's rule stays.
extern "C" void conker_skip_unskippable(uint8_t* rdram, recomp_context* ctx) {
    if (skip_cutscenes_enabled() && !leads_to_credits(rdram)) {
        ctx->r12 = 0;
    }
}

// Called at 0x1501E158, after the call to func_1501D2C4, with its answer in $v0: it becomes 1.
extern "C" void conker_skip_unwatched(uint8_t* /*rdram*/, recomp_context* ctx) {
    if (skip_cutscenes_enabled()) {
        ctx->r2 = 1;
    }
}

nlohmann::json conker::status::cutscene_skip() {
    return enhancement("cutscene_skip", "Skip any cutscene", skip_cutscenes_enabled(), "CONKER_SKIP_CUTSCENES");
}

conker::switches::Switch conker::switches::cutscene_skip() {
    return {"SKIP CUTSCENES", skip_cutscenes_enabled, [](bool on) { g_enabled.store(on); }};
}
