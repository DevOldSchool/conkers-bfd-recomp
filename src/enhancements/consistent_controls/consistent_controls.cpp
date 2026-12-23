// Consistent controls: the same controls wherever Conker goes, as a modern pad's games have them: the
// left stick moves him, the right stick (and the mouse) turns the view or aims, and up is up. The
// debug menu's CONTROLS page can turn each part the other way for each controller (INVERT AIM,
// INVERT CAMERA, INVERT SWIMMING, INVERT FLYING: frame_input::Invert).
//
// The camera on the right stick: C-left and C-right are swapped (input::camera_swapped, also on
// J/L), so pushing the right stick left turns the view left, where the N64's C-left swings it right.
//
// Aiming. On the N64 the stick aims, pushed up to aim down. Here the right stick is that stick, up
// aiming up, wherever Conker aims:
//  * the guns with R held (the shotgun, the Uzis, the matches' guns), the left stick being the C
//    buttons, which walk and step sideways, so he still walks while aiming;
//  * everything with a sight (+0x197): the rocket launchers, It's War's from its B pads (item 0x0C)
//    and the matches' (0x16), the sniper (0x24), the knives (0x14), a tank's sight, and the mounted
//    machine guns (0x1B: the wasps' hive, scene 39; It's War's, scene 38). The left stick's up and
//    down walk or zoom where the game has C-up and C-down do so;
//  * everything aimed in first person (+0x198): R's look, the slingshot and what else B pads hand
//    out. The game does not let him walk then, so in the story the left stick does nothing;
//  * peeing (item 0x03);
//  * the sideways jump from Heist's B pads with the Uzis (scene 54), in slow motion: the stick moves
//    the aimer, not Conker, whose path is set when he takes off.
// Controller 1 on the keyboard alone, the mouse not captured, has no right stick: the stick's keys
// aim, up aiming up.
//
// A gun out but not aimed, and on foot in a match: the right stick's X and the mouse turn Conker
// (facing +0x40, +0x76, +0x7A of the actor) and the camera together (mouse_look::turn_camera). On the
// N64 C-left and C-right step sideways there; D-pad left and right do now (step_with_dpad), and with
// the mouse captured A and D, as in a shooter. In a match the camera is locked behind the player: its
// controls block's +0x84 has bit 21, so func_1512D390 does not swing it, and it eases back behind the
// facing (logged: turned with the mouse past the lock, it swung back within about 1.5 s). The left
// stick runs where the camera looks, so turning by it alone runs in a circle.
//
// Aiming through a sight zoomed in: the N64 slows the stick a little as the picture grows (hardly at
// all on a mounted gun), so the target crosses the screen faster and faster. Here zooming in keeps the
// speed on screen below what the sight opens with, down to half of it (conker_sight_zoom_aim), for
// the stick and the mouse. SLOW ZOOM AIM off (or CONKER_SLOW_ZOOM_AIM=0) keeps the N64's speed.
//
// Swimming under water and flying as the bat (Count Batula): the N64's stick is a plane's, pushed up
// to dive (func_1504B0FC and func_150F34F4). It is turned over, so up goes up. At the water's surface
// the stick moves him about as on land and is left alone, as it is on the hoverboard, the bull and
// everything else he rides, where up is forwards.
//
// The tanks (TANK in MULTI, any player): C-left and C-right turn the turret, C-left to the left,
// so the camera's swap turned it the wrong way; a player in a tank gets them back the N64's way,
// the right stick pushed left turning the turret left, and none of the above, as a tank's player
// block can read as holding a gun. A player's tank in TANK (scene 36) is an actor of model 0x77
// (logged in a match); 0x28 is what Rare's func_15075548 tests for too. Player n is actor n and
// reads the pad D_80084060[n] names.
// The story's tank (Saving Private Rodent, scene 14) is actor 1, model 0x28, and Conker stays
// actor 0 inside it: the tank's u8 +0x13C is 100 + its rider's index (as func_150BDB70 reads a
// mounted gun's), 100 for Conker, so a player riding a tank gets the tank's controls too.
// The mouse turns a tank's turret too: only C-left and C-right turn it, 3 degrees a step (TANK's
// turret is f32 +0x1BC of the player block, logged in a match), so the mouse's sideways motion is
// owed to the turret and paid off a C press a frame (mouse_look::take_turret_turn), moved right
// pressing C-right as the stick pushed right does. Online that is the pad every machine reads.
// Aiming its gun with R (+0x197 2 as on a mounted gun, item 0x1F), the right stick aims, as with the
// guns.
//
// The pads as the game reads them are rewritten in func_1501BBB8 (sp+0x38, four OSContPads, after
// osContGetReadData; the [[patches.hook]] in config/us.toml), so the game sees nothing else. Only
// while the game is played: the pause menu is steered with the stick.
// A recording made before all of this (without Port::kRightStickAims) plays with the controls it was
// made with (remap_old_recording).
// CONKER_CONSISTENT_CONTROLS=0 leaves the game's controls.
//
// Found in scene 60 (debug report scene60-20261025-081607, B to take the shotgun out): the item
// Conker holds is u8 +0x78 of his player block (*(Conker's actor + 0x31C)), 0x3B the shotgun, and
// u8 +0x11A how far: 1 coming out, 2 held, 3 going away (func_15065A5C sets both). The block's
// u8 +0x198 is 1 then 2 while R aims, with or without the shotgun, and 3 as it lets go (the
// camera's s16 +0x73C, copied there by func_1512317C, so the slingshot's aim sets it too); looking
// with it in scene 60, the stick pushed up turned the camera's forward vector (+0x130) down.
// The launcher was found by logging these through a VAULT match (scene 26): it is item
// 0x16, and u8 +0x197 is 2 while its scope is up (the mounted gun's "mounted" too).
// The slingshot by logging them in scene 6 (debug report scene6-20261023-133408, B on its pad):
// item 0x02, and +0x198 is 2 while it is out, R or not; the stick pushed up turned +0x130 down.
// The mounted gun by logging them in scene 38 (debug report scene38-20261027-213708, on the gun):
// +0x197 is 2 and the held item 0x1B; the stick pushed up turned +0x130 down and the gun's pitch
// (f32 +0x170, func_150BDB70 aims the gun with it) up to 50, its lowest.
// The Uzis' jump by logging them in scene 54 (debug report scene54-20261103-185231, on a B pad):
// the B pad's action is u8 +0x75 0x89, the Uzis item 0x09, and B plays animation 0x20F (0x20E the
// other way, func_15065A5C); the stick moved nothing but the aimer while it played.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "enhancements/consistent_controls/consistent_controls.hpp"
#include "enhancements/feel/feel.hpp"
#include "net/net_play.hpp"
#include "recomp.h"
#include "enhancements/consistent_controls/mouse_look.hpp"
#include "enhancements/status.hpp"
#include "enhancements/switches.hpp"
#include "platform/input.hpp"
#include "platform/input_config.hpp"
#include "runtime/exact_math.hpp"
#include "runtime/frame_input.hpp"
#include "runtime/test_off.hpp"

namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kConker = 0x80088720;  // D_80088720: Conker's actor
constexpr uint32_t kActorPlayer = 0x31C;  // the player's block
constexpr uint32_t kPlayerItem = 0x78;    // u8: the item he holds
constexpr uint32_t kPlayerItemState = 0x11A;  // u8
// The guns that aim with R, as Rare lists them in func_15121490: 0x3B the story's shotgun, 0x37
// the matches' (TEMPLE), the rest the matches' other guns.
constexpr uint8_t kGuns[] = {0x09, 0x15, 0x26, 0x37, 0x38, 0x39, 0x3A, 0x3B};
constexpr uint8_t kItemHeld = 2;
constexpr uint8_t kUzis = 0x09;
constexpr uint8_t kRocketLauncher = 0x16;
constexpr uint8_t kStoryRocketLauncher = 0x0C;  // It's War's, from its B pads; scoped the same way
constexpr uint8_t kScopedGun = 0x24;  // a match's gun with a scope on R, as the launcher's
constexpr uint8_t kSlingshot = 0x02;  // out with B on its pad, aimed without R
constexpr uint8_t kMountedGun = 0x1B;  // a mounted machine gun (the story's and a match's)
constexpr uint32_t kPlayerScoped = 0x197;  // u8: 2 while the launcher's scope is up, or mounted
constexpr uint8_t kScoped = 2;
constexpr uint32_t kActorAnimation = 0x84;  // u16: the animation Conker plays
constexpr uint16_t kUziJumps[] = {0x20E, 0x20F};  // the B pads' jump with the Uzis, to his left and right
constexpr uint32_t kPlayerLook = 0x198;  // u8: 1 going into R's look, 2 looking, 3 coming out
constexpr uint8_t kPeeing = 0x03;  // the item while he pees; +0x198 is set then too
constexpr uint32_t kPlayerRide = 0x4E;     // u8: 2 on the hoverboard, 0x81 on the bull, 0 on foot
constexpr uint32_t kPlayerSurface = 0x21;  // u8: nonzero swimming at the surface, 0 under water
constexpr uint32_t kPlayerLadder = 0x95;   // u8
constexpr uint32_t kPlayerRope = 0x98;     // u8

constexpr uint32_t kActors = 0x800CC2D0;       // D_800CC2D0: the actors; player n is actor n in a match
constexpr uint32_t kActorSize = 0x32C;
constexpr uint32_t kActorModel = 0x4;          // u8
constexpr int kActorCount = 25;
constexpr uint8_t kTankModels[] = {0x28, 0x77};
constexpr uint32_t kActorRider = 0x13C;  // u8: the actor riding it, as kRiderBias + its index
constexpr int kRiderBias = 100;
constexpr uint32_t kMultiplayer = 0x800BE616;  // D_800BE616: nonzero during a multiplayer match
constexpr uint32_t kPlayerPads = 0x80084060;   // D_80084060: u8 per player, the pad it reads
constexpr uint32_t kFrameDelta = 0x800BE9A4;   // D_800BE9A4: this frame's logic step, 1.0 = 1/30 s
constexpr uint32_t kActorFacing = 0x40;        // f32: degrees from +Z towards +X
constexpr uint32_t kActorFacingAngle = 0x76;   // s16: the facing it is made from, and the one it
constexpr uint32_t kActorFacingTarget = 0x7A;  // turns towards (0x10000 a turn, 90 degrees behind)
constexpr uint32_t kActorUpdate = 0x0;         // s32: which of Rare's updates runs it (D_80086014)
constexpr int32_t kBat = 0x15;                 // the bat's (Count Batula), func_150F34F4
constexpr uint32_t kActorFlying = 0x102;       // u8: the bat is in the air, not walking
constexpr uint32_t kActorInWater = 0xAD;       // u8
constexpr uint32_t kActorPadBlocked = 0x228;   // u8: func_1504ECE0 gives him no input while it is set,
constexpr uint32_t kActorScripted = 0x2F8;     // u16: or while this has bit 4
constexpr uint32_t kCutscenePlaying = 0x800C35EA;  // u8: 1 while a cutscene script runs
constexpr uint32_t kActorHealth = 0x1CA;       // u8: 0 from a match player's death to the respawn
// degrees a 1/30 s step, the right stick pushed fully (feel.cfg, built-in 6)
float match_turn() { return conker::feel::number("controls.match_turn"); }
// A tank's turret (TANK's: f32 +0x1BC of the player block, 0 to 360, which func_150ED748 copies to
// the actor's s16 +0x2E4) turns this many degrees a 1/30 s step while C-left or C-right is held
// (logged in a match).
float turret_step() { return conker::feel::number("controls.turret_step"); }  // built-in 3

constexpr int kPad = 0x38;  // func_1501BBB8's frame: controller 1's OSContPad
constexpr int kPadSize = 6;  // OSContPad, four of them
constexpr float kStickRange = 82.0f;  // the N64 stick's reach on an axis
// the left stick, half way, steps as a C button would (feel.cfg, built-in 41)
int step_at() { return static_cast<int>(conker::feel::number("controls.stick_step")); }

using namespace conker::input;

std::atomic<bool> g_enabled{[] {
    const char* value = std::getenv("CONKER_CONSISTENT_CONTROLS");
    return value == nullptr || value[0] != '0';
}()};  // the debug menu switches it

// The camera swap follows the switch from the start (input_sdl.cpp's flag is constant-initialized).
[[maybe_unused]] const bool g_camera_swap_applied = [] {
    set_camera_swapped(g_enabled.load());
    return true;
}();

bool consistent_controls_enabled() { return g_enabled.load(std::memory_order_relaxed); }

// SLOW ZOOM AIM: input.cfg's "slow_zoom_aim=0" turns it off, CONKER_SLOW_ZOOM_AIM sets it for one run.
bool kept_slow_zoom_aim() {
    if (const char* value = std::getenv("CONKER_SLOW_ZOOM_AIM"); value != nullptr && value[0] != '\0') {
        return value[0] != '0';
    }
    return conker::input_config::get("slow_zoom_aim") != "0";
}

std::atomic<bool> g_slow_zoom_aim{kept_slow_zoom_aim()};

// Online every player's own CONSISTENT CONTROLS and camera swap, from their port's record, so that
// every machine rewrites each pad alike; otherwise this machine's.
bool port_flag(int pad, uint16_t flag) {
    return (conker::frame_input::port(pad).flags & flag) != 0;
}

bool controls_on(int pad) {
    return conker::net::active() ? pad >= 0 && port_flag(pad, conker::frame_input::Port::kConsistentControls)
                                 : consistent_controls_enabled();
}

bool swapped(int pad) {
    return conker::net::active() ? pad >= 0 && port_flag(pad, conker::frame_input::Port::kCameraSwap) : camera_swapped();
}

void set_consistent_controls(bool on) {
    g_enabled.store(on);
    set_camera_swapped(on);
}

bool in_rdram(uint32_t address) { return address >= 0x80000000u && address < 0x80800000u; }

int8_t stick_axis(float value) {
    return static_cast<int8_t>(std::lround(std::fmax(-1.0f, std::fmin(value, 1.0f)) * kStickRange));
}

int players(uint8_t* rdram) { return MEM_BU(0, kseg0(kMultiplayer)) != 0 ? 4 : 1; }

// The pad player n reads, or -1 for none (a match's bots). Outside a match only Conker, on
// controller 1.
int player_pad(uint8_t* rdram, int player) {
    if (MEM_BU(0, kseg0(kMultiplayer)) == 0) {
        return player == 0 ? 0 : -1;
    }
    const uint8_t pad = MEM_BU(player, kseg0(kPlayerPads));
    return pad < 4 ? pad : -1;
}

// Player n's actor: Conker's for the first.
uint32_t player_actor(uint8_t* rdram, int player) {
    return player == 0 ? static_cast<uint32_t>(MEM_W(0, kseg0(kConker))) : kActors + player * kActorSize;
}

// Player n's block, or 0.
uint32_t player_block(uint8_t* rdram, int player) {
    const uint32_t actor = player_actor(rdram, player);
    if (!in_rdram(actor)) {
        return 0;
    }
    const uint32_t block = static_cast<uint32_t>(MEM_W(kActorPlayer, kseg0(actor)));
    return in_rdram(block) ? block : 0;
}

bool holding(uint8_t* rdram, uint32_t player, uint8_t item) {
    return MEM_BU(kPlayerItem, kseg0(player)) == item && MEM_BU(kPlayerItemState, kseg0(player)) == kItemHeld;
}

bool holding_gun(uint8_t* rdram, uint32_t player) {
    return std::any_of(std::begin(kGuns), std::end(kGuns), [&](uint8_t gun) { return holding(rdram, player, gun); });
}

bool launcher_scoped(uint8_t* rdram, uint32_t player) {
    return (holding(rdram, player, kRocketLauncher) || holding(rdram, player, kStoryRocketLauncher) ||
            holding(rdram, player, kScopedGun)) &&
           MEM_BU(kPlayerScoped, kseg0(player)) == kScoped;
}

float read_float(uint8_t* rdram, uint32_t address) {
    const uint32_t word = static_cast<uint32_t>(MEM_W(0, kseg0(address)));
    float value;
    std::memcpy(&value, &word, sizeof(value));
    return value;
}

void write_float(uint8_t* rdram, uint32_t address, float value) {
    uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    MEM_W(0, kseg0(address)) = static_cast<int32_t>(word);
}

// The player's INVERT AIM (the debug menu's CONTROLS page), from the port's record: the stick's aim
// the N64's way round, pushed up to aim down. The mouse has its own (frame_input.cpp).
bool invert_aim(int pad) { return port_flag(pad, conker::frame_input::Port::kInvertAim); }
bool invert_camera(int pad) { return port_flag(pad, conker::frame_input::Port::kInvertCamera); }

// Pads that aimed in this pad hook (cleared at its start): STICK AIM scales the right stick only for
// them, as it goes into the next frame's record (conker::consistent_controls::stick_aiming).
std::atomic<bool> g_stick_aimed[4] = {};

// The mouse's aim, the pad's port's mouse; false when it has none (not captured). Every aim asks
// it, so it notes that the pad aims.
bool mouse_aim(uint8_t* rdram, int pad, float* x, float* y) {
    if (pad >= 0 && pad < 4) {
        g_stick_aimed[pad].store(true, std::memory_order_relaxed);
    }
    return conker::mouse_look::take_aim(rdram, pad, x, y);
}

// Aims with the right stick (and the port's mouse), up aiming up, and walks with the left
// stick (or WASD) as the C buttons, on the pad at `at` in the frame. False, leaving the pad
// alone, when its controller has neither (the keyboard alone, the mouse not captured).
// `walk_with_c`: C-up and C-down step forward and back here (a gun, the launcher's scope). Through a
// match's knife sight they only zoom, so the stick's up and down (W and S) leave them alone there and
// D-pad up and down (the arrow keys) zoom. Through any sight C-up and C-down step its zoom
// (func_15126378, all but the story's launcher, 0x0C), and the mouse wheel (or R and T) zooms with
// them there.
bool twin_stick_aim(uint8_t* rdram, recomp_context* ctx, int pad, int at, uint16_t& buttons, bool walk_with_c = true,
                    bool sight = false) {
    float aim_x;
    float aim_y;
    float mouse_x;
    float mouse_y;
    const bool stick = conker::frame_input::right_stick(&aim_x, &aim_y, pad);
    if (!mouse_aim(rdram, pad, &mouse_x, &mouse_y) && !stick) {
        return false;
    }
    aim_x += mouse_x;
    aim_y = (invert_aim(pad) ? -aim_y : aim_y) + mouse_y;
    const int walk_x = MEM_B(at + 2, ctx->r29);
    const int walk_y = MEM_B(at + 3, ctx->r29);
    buttons &= static_cast<uint16_t>(~(kCUp | kCDown | kCLeft | kCRight));
    // C-up narrows a sight (zooms in), C-down widens it. The wheel turned away from you (and R) zooms in,
    // as it does the camera; recordings from before Port::kRightStickAims have it the other way round.
    int zoom = sight ? conker::mouse_look::take_sight_zoom(rdram, pad) : 0;
    if (!port_flag(pad, conker::frame_input::Port::kRightStickAims)) {
        zoom = -zoom;
    }
    if (walk_with_c) {
        if (walk_y > step_at() || zoom > 0) buttons |= kCUp;
        if (walk_y < -step_at() || zoom < 0) buttons |= kCDown;
    } else {
        if ((buttons & kDUp) || zoom > 0) buttons |= kCUp;
        if ((buttons & kDDown) || zoom < 0) buttons |= kCDown;
    }
    if (walk_x < -step_at()) buttons |= kCLeft;
    if (walk_x > step_at()) buttons |= kCRight;
    MEM_B(at + 2, ctx->r29) = stick_axis(aim_x);
    MEM_B(at + 3, ctx->r29) = stick_axis(-aim_y);
    return true;
}

uint16_t swap_c_left_right(uint16_t buttons) {
    const uint16_t c = buttons & (kCLeft | kCRight);
    return static_cast<uint16_t>((buttons & ~(kCLeft | kCRight)) | ((c & kCLeft) ? kCRight : 0) |
                                 ((c & kCRight) ? kCLeft : 0));
}

bool tank(uint8_t* rdram, uint32_t actor) {
    const uint8_t model = MEM_BU(kActorModel, kseg0(actor));
    return std::find(std::begin(kTankModels), std::end(kTankModels), model) != std::end(kTankModels);
}

// Whether player n drives a tank: is one (a match's) or rides one (the story's).
bool in_tank(uint8_t* rdram, int player) {
    if (tank(rdram, player_actor(rdram, player))) {
        return true;
    }
    for (int i = 0; i < kActorCount; i++) {
        const uint32_t actor = kActors + i * kActorSize;
        if (MEM_BU(kActorRider, kseg0(actor)) == kRiderBias + player && tank(rdram, actor)) {
            return true;
        }
    }
    return false;
}

bool looking(uint8_t* rdram, uint32_t player) {
    const uint8_t look = MEM_BU(kPlayerLook, kseg0(player));
    return look == 1 || look == 2;
}

// On a mounted gun (the binocular frame up): u8 +0x197 is 2 there too, whatever he held.
bool mounted(uint8_t* rdram, uint32_t player) { return MEM_BU(kPlayerScoped, kseg0(player)) == kScoped; }

// Aiming through a sight: the camera's sight mode (func_15128CB0) copies its state into u8 +0x197
// for whatever is held, and clears it when nothing is.
bool sighted(uint8_t* rdram, uint32_t player) { return MEM_BU(kPlayerScoped, kseg0(player)) != 0; }

// The stick, where the game aims down with it pushed up, turned round to aim up; the mouse adds
// to it.
void aim_upright(uint8_t* rdram, recomp_context* ctx, int pad, int at) {
    float mouse_x;
    float mouse_y;
    mouse_aim(rdram, pad, &mouse_x, &mouse_y);
    // STICK AIM scales this stick too (the right stick's is scaled in its record). Offline only: the
    // left stick goes into the record as it is, and online every machine must aim it alike.
    const float scale = conker::net::active() ? 1.0f : conker::frame_input::stick_aim(pad) / 100.0f;
    const float x = MEM_B(at + 2, ctx->r29) / kStickRange * scale + mouse_x;
    const float stick_y = MEM_B(at + 3, ctx->r29) / kStickRange * scale;
    const float y = (invert_aim(pad) ? stick_y : -stick_y) - mouse_y;
    MEM_B(at + 2, ctx->r29) = stick_axis(x);
    MEM_B(at + 3, ctx->r29) = stick_axis(y);
}

// A match on foot, or the story's with a gun out: the right stick's X (and the port's mouse) turns the player and the camera
// together; the left stick moves the player as the game has it, but for A and D stepping sideways
// while the mouse is captured. The right stick's C buttons are taken off the pad (the keyboard's
// I, J, K and L stay); in a match D-pad down and Triangle give C-down, the grenade. False, leaving the pad alone, when the
// controller has neither a right stick nor a captured mouse (the keyboard alone).
bool turn_look(uint8_t* rdram, recomp_context* ctx, uint32_t actor, int pad, int at, uint16_t& buttons) {
    float right_x;
    float right_y;
    const bool stick = conker::frame_input::right_stick(&right_x, &right_y, pad);
    // Paused (or in a menu) the pad is left alone: the pause menu is steered with the stick.
    if ((!stick && !conker::frame_input::mouse_captured(pad)) || !conker::mouse_look::playing()) {
        return false;
    }
    // Dead, the game turns neither the body nor the camera: the mouse's motion is dropped, not kept
    // for the respawn.
    if (MEM_BU(kActorHealth, kseg0(actor)) == 0) {
        conker::mouse_look::take_turn(pad);
        return false;
    }
    if (stick) {
        buttons &= static_cast<uint16_t>(~(kCUp | kCDown | kCLeft | kCRight));
    }
    // C-down throws a grenade; with the right stick taken it is D-pad down or Triangle.
    if (MEM_BU(0, kseg0(kMultiplayer)) != 0 && (buttons & (kDDown | kExtra)) != 0) {
        buttons |= kCDown;
    }
    // Aiming with the mouse, A and D (the stick's X) step sideways as C-left and C-right do, as
    // in a shooter; on a pad the left stick moves the player as the game has it.
    if (conker::frame_input::mouse_captured(pad)) {
        const int walk_x = MEM_B(at + 2, ctx->r29);
        if (walk_x < -step_at()) buttons |= kCLeft;
        if (walk_x > step_at()) buttons |= kCRight;
        MEM_B(at + 2, ctx->r29) = 0;
    }
    if (invert_camera(pad)) {
        right_x = -right_x;
    }
    // Squared, for small turns near the middle.
    const float turn = right_x * std::fabs(right_x) * match_turn() * read_float(rdram, kFrameDelta) +
                       conker::mouse_look::take_turn(pad);
    if (turn == 0.0f) {
        return true;
    }
    // Turned right, the facing goes down.
    write_float(rdram, actor + kActorFacing, read_float(rdram, actor + kActorFacing) - turn);
    const auto angle = static_cast<int16_t>(std::lround(-turn * (65536.0f / 360.0f)));
    MEM_H(kActorFacingAngle, kseg0(actor)) = static_cast<int16_t>(MEM_H(kActorFacingAngle, kseg0(actor)) + angle);
    MEM_H(kActorFacingTarget, kseg0(actor)) = static_cast<int16_t>(MEM_H(kActorFacingTarget, kseg0(actor)) + angle);
    conker::mouse_look::turn_camera(pad, turn);
    return true;
}

// D-pad left and right step sideways, as C-left and C-right do wherever they step (a gun held or
// aimed, a match on foot): the right stick, which the C buttons are, turns or aims there, so a pad
// has no other way to step. `buttons` has the N64's C-left and C-right (C-left steps left). Only
// while the game is played: the pause menu has the D-pad.
uint16_t step_with_dpad(uint16_t buttons) {
    if (!conker::mouse_look::playing()) return buttons;
    if (buttons & kDLeft) buttons |= kCLeft;
    if (buttons & kDRight) buttons |= kCRight;
    return buttons;
}

bool uzi_jumping(uint8_t* rdram, uint32_t actor) {
    const uint16_t animation = MEM_HU(kActorAnimation, kseg0(actor));
    return std::find(std::begin(kUziJumps), std::end(kUziJumps), animation) != std::end(kUziJumps);
}

// The right stick (and the port's mouse) as the stick, up aiming up, the C buttons off. False,
// leaving the pad alone, when the controller has neither.
bool right_stick_aim(uint8_t* rdram, recomp_context* ctx, int pad, int at, uint16_t& buttons) {
    float aim_x;
    float aim_y;
    float mouse_x;
    float mouse_y;
    const bool stick = conker::frame_input::right_stick(&aim_x, &aim_y, pad);
    if (!mouse_aim(rdram, pad, &mouse_x, &mouse_y) && !stick) {
        return false;
    }
    buttons &= static_cast<uint16_t>(~(kCUp | kCDown | kCLeft | kCRight));
    MEM_B(at + 2, ctx->r29) = stick_axis(aim_x + mouse_x);
    MEM_B(at + 3, ctx->r29) = stick_axis(-((invert_aim(pad) ? -aim_y : aim_y) + mouse_y));
    return true;
}

// A tank's turret turned by the port's mouse, as the right stick turns it, through the C buttons:
// C-right turns it right (the N64's way round, as the stick has it here), so moved right the mouse
// presses C-right, a frame at a time, until the turret has turned as far as the mouse moved (take_turret_turn).
// The stick or the keys turning it already are left alone.
uint16_t turret_with_mouse(uint8_t* rdram, int pad, uint16_t buttons) {
    if (!conker::mouse_look::playing() || (buttons & (kCLeft | kCRight)) != 0) {
        return buttons;
    }
    const int turn = conker::mouse_look::take_turret_turn(pad, turret_step() * read_float(rdram, kFrameDelta));
    if (turn > 0) buttons |= kCRight;
    if (turn < 0) buttons |= kCLeft;
    return buttons;
}

// The pads of a recording made before Port::kRightStickAims, as they were rewritten then: the
// mounted guns, R's look and the slingshot aim with the left stick, and nothing is done for swimming
// and flying. So recorded runs (tools/regress.py's cases among them) still play as they were made.
void remap_old_recording(uint8_t* rdram, recomp_context* ctx, uint32_t actor, uint32_t player, int pad) {
    const int at = kPad + pad * kPadSize;
    uint16_t buttons = MEM_HU(at, ctx->r29);
    const bool match = MEM_BU(0, kseg0(kMultiplayer)) != 0;
    if (!match && holding(rdram, player, kUzis) && uzi_jumping(rdram, actor)) {
        if (right_stick_aim(rdram, ctx, pad, at, buttons)) {
            MEM_H(at, ctx->r29) = static_cast<int16_t>(buttons);
        }
        return;
    }
    // In a match whatever aims with a sight (the knives, item 0x14, as much as the launcher) aims
    // as the launcher's scope does (a match's mounted gun, item 0x1B, aims as the story's, below); tanks
    // never get here.
    if (launcher_scoped(rdram, player) || (match && sighted(rdram, player))) {
        // The left stick's up and down give C-up and C-down through the launcher's scope (walking)
        // and on a match's mounted gun (zooming, as it always did); through the knife sight they
        // would zoom, so there the D-pad zooms instead.
        // On the gun the item is 0x1B but not held (+0x11A is 0, logged in COLORS), so only the item.
        // Which weapons get it is feel.cfg's controls.<weapon>.stick_c, built in for the launchers' and
        // the sniper's scopes and a mounted gun (as it always was), and the revolver's sight (its zoom).
        const std::string weapon = conker::feel::weapon_key(MEM_BU(kPlayerItem, kseg0(player)));
        // A match's mounted gun as the story's: the left stick aims (up aiming up, the mouse too) and the
        // right stick's C buttons zoom.
        if (MEM_BU(kPlayerItem, kseg0(player)) == kMountedGun && mounted(rdram, player)) {
            aim_upright(rdram, ctx, pad, at);
            return;
        }
        const bool stick_gives_c = conker::feel::number(("controls." + weapon + ".stick_c").c_str()) != 0.0f;
        if (twin_stick_aim(rdram, ctx, pad, at, buttons, stick_gives_c, true)) {
            MEM_H(at, ctx->r29) = static_cast<int16_t>(step_with_dpad(buttons));
        }
        return;
    }
    if (mounted(rdram, player)) {
        aim_upright(rdram, ctx, pad, at);
        return;
    }
    if (!holding_gun(rdram, player)) {
        const bool aiming = (buttons & kR) != 0 || holding(rdram, player, kSlingshot);
        if (aiming && looking(rdram, player)) {
            // In a match the right stick aims and the left stick walks, as with a gun.
            if (match && twin_stick_aim(rdram, ctx, pad, at, buttons)) {
                MEM_H(at, ctx->r29) = static_cast<int16_t>(step_with_dpad(buttons));
            } else {
                aim_upright(rdram, ctx, pad, at);
            }
        } else if (match && (buttons & kR) == 0 && turn_look(rdram, ctx, actor, pad, at, buttons)) {
            MEM_H(at, ctx->r29) = static_cast<int16_t>(step_with_dpad(buttons));
        }
        return;
    }
    const bool aimed = (buttons & kR) != 0 && twin_stick_aim(rdram, ctx, pad, at, buttons);
    if (!aimed && match && (buttons & kR) == 0 && turn_look(rdram, ctx, actor, pad, at, buttons)) {
        MEM_H(at, ctx->r29) = static_cast<int16_t>(step_with_dpad(buttons));
        return;
    }
    if (!aimed && swapped(pad)) {
        buttons = swap_c_left_right(buttons);
    }
    MEM_H(at, ctx->r29) = static_cast<int16_t>(step_with_dpad(buttons));
}

// The bat in the air: up on the stick dives in the game (func_150F34F4).
bool flying(uint8_t* rdram, uint32_t actor) {
    return static_cast<int32_t>(MEM_W(kActorUpdate, kseg0(actor))) == kBat && MEM_BU(kActorFlying, kseg0(actor)) != 0;
}

// Conker under water, where up on the stick dives in the game (func_1504B0FC). At the surface the
// stick moves him about as it does on land.
bool diving(uint8_t* rdram, uint32_t actor, uint32_t player) {
    return MEM_BU(kActorInWater, kseg0(actor)) != 0 && MEM_BU(kPlayerSurface, kseg0(player)) == 0 &&
           MEM_BU(kPlayerLadder, kseg0(player)) == 0 && MEM_BU(kPlayerRope, kseg0(player)) == 0;
}

void turn_stick_over(uint8_t* rdram, recomp_context* ctx, int at) {
    const int y = MEM_B(at + 3, ctx->r29);
    MEM_B(at + 3, ctx->r29) = static_cast<int8_t>(std::min(-y, 127));
}

// Whether the story leaves Conker to the player, on his feet: he may be turned.
bool free_to_turn(uint8_t* rdram, uint32_t actor, uint32_t player) {
    return MEM_BU(0, kseg0(kCutscenePlaying)) != 1 && MEM_BU(kActorPadBlocked, kseg0(actor)) == 0 &&
           (MEM_HU(kActorScripted, kseg0(actor)) & 0x10) == 0 && MEM_BU(kPlayerRide, kseg0(player)) == 0 &&
           MEM_BU(kPlayerLadder, kseg0(player)) == 0 && MEM_BU(kPlayerRope, kseg0(player)) == 0;
}

// Aims with the right stick and the mouse, or, with neither, the stick, all with up aiming up.
void aim_only(uint8_t* rdram, recomp_context* ctx, int pad, int at, uint16_t& buttons) {
    if (!right_stick_aim(rdram, ctx, pad, at, buttons)) {
        aim_upright(rdram, ctx, pad, at);
    }
}

// The same, the left stick walking (or zooming a sight) as the C buttons.
void aim_and_walk(uint8_t* rdram, recomp_context* ctx, int pad, int at, uint16_t& buttons, bool walk_with_c = true,
                  bool sight = false) {
    if (twin_stick_aim(rdram, ctx, pad, at, buttons, walk_with_c, sight)) {
        buttons = step_with_dpad(buttons);
        return;
    }
    // The keyboard alone: C-left and C-right (J and L) step, the N64's way round.
    if (swapped(pad)) {
        buttons = swap_c_left_right(buttons);
    }
    aim_upright(rdram, ctx, pad, at);
}

// Rewrites the pad of the player whose block this is, read from controller `pad`, while the game is
// played.
void remap(uint8_t* rdram, recomp_context* ctx, uint32_t actor, uint32_t player, int pad) {
    const int at = kPad + pad * kPadSize;
    uint16_t buttons = MEM_HU(at, ctx->r29);
    const bool match = MEM_BU(0, kseg0(kMultiplayer)) != 0;
    const bool gun = holding_gun(rdram, player);
    const bool aiming = (buttons & kR) != 0;
    if (!match && holding(rdram, player, kUzis) && uzi_jumping(rdram, actor)) {
        aim_only(rdram, ctx, pad, at, buttons);
    } else if (sighted(rdram, player)) {
        // Any sight or mounted gun. On a mounted gun the item is 0x1B but not held (+0x11A is 0, logged
        // in COLORS), and the story's launcher keeps its sight as it is put away, so only +0x197 counts.
        // The left stick's up and down give C-up and C-down where feel.cfg's controls.<weapon>.stick_c says.
        const uint8_t item = MEM_BU(kPlayerItem, kseg0(player));
        const std::string weapon = conker::feel::weapon_key(item);
        // The rocket launchers' sights do not zoom, C-up and C-down walk: the wheel does nothing there.
        const bool zooms = item != kRocketLauncher && item != kStoryRocketLauncher;
        if (!zooms) {
            conker::mouse_look::take_sight_zoom(rdram, pad);
        }
        aim_and_walk(rdram, ctx, pad, at, buttons, conker::feel::number(("controls." + weapon + ".stick_c").c_str()) != 0.0f,
                     zooms);
    } else if (gun && aiming) {
        aim_and_walk(rdram, ctx, pad, at, buttons);
    } else if (MEM_BU(kPlayerItem, kseg0(player)) == kPeeing && looking(rdram, player)) {
        aim_only(rdram, ctx, pad, at, buttons);
    } else if (looking(rdram, player)) {
        // R's look, the slingshot and whatever else is aimed in first person.
        if (match) {
            aim_and_walk(rdram, ctx, pad, at, buttons);
        } else {
            aim_only(rdram, ctx, pad, at, buttons);
        }
    } else if (gun || match) {
        // C-left and C-right step here: the N64's way round, not the camera's.
        if (swapped(pad)) {
            buttons = swap_c_left_right(buttons);
        }
        if (!aiming && (match || free_to_turn(rdram, actor, player))) {
            turn_look(rdram, ctx, actor, pad, at, buttons);
        }
        buttons = step_with_dpad(buttons);
    } else {
        if (diving(rdram, actor, player) && !port_flag(pad, conker::frame_input::Port::kInvertSwimming)) {
            turn_stick_over(rdram, ctx, at);
        }
        if (invert_camera(pad)) {
            buttons = swap_c_left_right(buttons);
        }
    }
    MEM_H(at, ctx->r29) = static_cast<int16_t>(buttons);
}

}  // namespace

// In func_1501BBB8 just after the pads are read ($sp is its frame), before the debug menu empties
// them while it is open.
extern "C" void conker_consistent_controls(uint8_t* rdram, recomp_context* ctx) {
    conker::mouse_look::frame(rdram);
    for (auto& aimed : g_stick_aimed) {
        aimed.store(false, std::memory_order_relaxed);
    }
    if (!conker::net::active() && !consistent_controls_enabled()) {
        return;
    }
    for (int player = 0; player < players(rdram); player++) {
        const int pad = player_pad(rdram, player);
        if (!controls_on(pad)) {
            continue;
        }
        // A recording from before the right stick aimed everything plays with the controls it was made with.
        const bool old_recording = !port_flag(pad, conker::frame_input::Port::kRightStickAims);
        // The pause menu is steered with the stick: only the game's own pad is rewritten.
        if (!old_recording && !conker::mouse_look::playing()) {
            continue;
        }
        if (pad >= 0 && in_tank(rdram, player)) {
            const int at = kPad + pad * kPadSize;
            const uint32_t block = player_block(rdram, player);
            if (block != 0 && mounted(rdram, block)) {
                // Aiming (R): the right stick aims, up aiming up, or the stick turned upright. The left
                // stick's up and down and the wheel zoom.
                uint16_t buttons = MEM_HU(at, ctx->r29);
                if (twin_stick_aim(rdram, ctx, pad, at, buttons, true, !old_recording)) {
                    MEM_H(at, ctx->r29) = static_cast<int16_t>(buttons);
                } else {
                    aim_upright(rdram, ctx, pad, at);
                }
                continue;
            }
            uint16_t buttons = MEM_HU(at, ctx->r29);
            if (swapped(pad)) {
                buttons = swap_c_left_right(buttons);
            }
            MEM_H(at, ctx->r29) = static_cast<int16_t>(turret_with_mouse(rdram, pad, buttons));
            continue;
        }
        const uint32_t actor = player_actor(rdram, player);
        if (!old_recording && in_rdram(actor) && flying(rdram, actor)) {
            if (!port_flag(pad, conker::frame_input::Port::kInvertFlying)) {
                turn_stick_over(rdram, ctx, kPad + pad * kPadSize);
            }
            continue;
        }
        const uint32_t block = pad >= 0 ? player_block(rdram, player) : 0;
        if (block != 0 && old_recording) {
            remap_old_recording(rdram, ctx, actor, block, pad);
        } else if (block != 0) {
            remap(rdram, ctx, actor, block, pad);
        }
    }
}

// In func_15126378 (the camera looking through a sight), $s0 its controls block and $t1 the weapon,
// once the stick is turned into this step's yaw ($f14) and pitch ($f12), in degrees. The game divides
// them by (low + (high - low) * zoom) squared, zoom going from 0 (the view's own angle) to 1 (5
// degrees), and on a mounted gun then limits them to 3. Zoomed in past where the weapon's sight
// opens, they become what the same stick gives there, cut by how much narrower the view is now, which
// keeps the speed on screen, and by the root of that again (to half at most), for finer aim.
extern "C" void conker_sight_zoom_aim(uint8_t* rdram, recomp_context* ctx) {
    constexpr uint32_t kViews = 0x800BE628;  // D_800BE628: a pointer to the views' records
    constexpr uint32_t kViewSize = 0x180;
    constexpr uint32_t kViewAngle = 0x6C;          // f32: the view's own angle across, degrees
    constexpr uint32_t kCameraView = 0x23D;        // u8: the view, which is the player's number
    constexpr uint32_t kCameraNarrowing = 0x19C;   // f32: added to the view's angle, 0 or less
    constexpr float kHalfDegrees = 0.008726646f;   // degrees to radians, halved
    const uint32_t camera = static_cast<uint32_t>(ctx->r16);
    const int view = MEM_BU(kCameraView, kseg0(camera));
    const int pad = view < 4 ? player_pad(rdram, view) : -1;
    if (pad < 0 || !controls_on(pad) || !port_flag(pad, conker::frame_input::Port::kRightStickAims) ||
        !conker::consistent_controls::slow_zoom_aim() || conker::test_off("sight_zoom_aim")) {
        return;
    }
    const float angle = read_float(rdram, static_cast<uint32_t>(MEM_W(0, kseg0(kViews))) + view * kViewSize + kViewAngle);
    const float range = angle - 5.0f;
    if (!(range > 0.0f && angle < 175.0f)) {
        return;
    }
    const bool mounted_gun = static_cast<int32_t>(ctx->r9) == kMountedGun;
    const float zoom = std::fmin(-read_float(rdram, camera + kCameraNarrowing) / range, 1.0f);
    // Where the sight opens: a mounted gun's all the way out, the others' that zoom half way in.
    const float opening = mounted_gun ? 0.0f : 0.5f;
    if (!(zoom > opening)) {
        return;
    }
    const float low = mounted_gun ? 19.0f : 25.0f;
    const float high = mounted_gun ? 31.0f : 90.0f;
    const float divisor = (low + (high - low) * zoom) / (low + (high - low) * opening);
    const float narrower = conker::exact_math::tan((angle - range * zoom) * kHalfDegrees) /
                           conker::exact_math::tan((angle - range * opening) * kHalfDegrees);
    const float slow = std::fmax(0.0f, conker::feel::number("controls.sight_zoom_slow"));
    for (float* turn : {&ctx->f14.fl, &ctx->f12.fl}) {
        float wanted = *turn * divisor * divisor;
        if (mounted_gun) {
            wanted = std::clamp(wanted, -3.0f, 3.0f);
        }
        wanted *= narrower * std::fmax(std::sqrt(narrower), 0.5f);
        // Never faster than the game, nor turned round by a large sight_zoom_slow.
        const float left = *turn + (wanted - *turn) * slow;
        *turn = left * *turn <= 0.0f ? 0.0f : std::clamp(left, -std::fabs(*turn), std::fabs(*turn));
    }
}

nlohmann::json conker::status::consistent_controls() {
    return enhancement("consistent_controls", "Consistent controls", consistent_controls_enabled(),
                       "CONKER_CONSISTENT_CONTROLS", {{"slow_zoom_aim", conker::consistent_controls::slow_zoom_aim()}});
}

bool conker::consistent_controls::enabled() { return consistent_controls_enabled(); }

bool conker::consistent_controls::stick_aiming(int pad) {
    return pad >= 0 && pad < 4 && g_stick_aimed[pad].load(std::memory_order_relaxed);
}

bool conker::consistent_controls::slow_zoom_aim() { return g_slow_zoom_aim.load(std::memory_order_relaxed); }

void conker::consistent_controls::keep_slow_zoom_aim(bool on) {
    if (g_slow_zoom_aim.exchange(on) == on) {
        return;
    }
    std::printf("[conker] slow zoom aim %s\n", on ? "on" : "off");
    conker::input_config::set("slow_zoom_aim", on ? "" : "0");
}

void conker::consistent_controls::reload_slow_zoom_aim() { g_slow_zoom_aim.store(kept_slow_zoom_aim()); }

conker::switches::Switch conker::switches::slow_zoom_aim() {
    // The host's online, as it changes how fast everyone's sight turns. Setting it here does not keep
    // it, so a session does not write over this machine's own.
    return {"SLOW ZOOM AIM", conker::consistent_controls::slow_zoom_aim, [](bool on) { g_slow_zoom_aim.store(on); }};
}

conker::switches::Switch conker::switches::consistent_controls() {
    // Each player's own online: it goes with their port (frame_input::Port::kConsistentControls).
    return {"CONSISTENT CONTROLS", consistent_controls_enabled, set_consistent_controls, true};
}
