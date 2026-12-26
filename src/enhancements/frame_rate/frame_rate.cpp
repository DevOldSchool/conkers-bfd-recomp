// Experimental 60 fps: CONKER_60FPS=1 lets Rare's scheduler start a frame on every retrace instead
// of every second one. Off by default. The [[patches.hook]] entries in config/us.toml identify
// the scheduler, timer, input, motion and audio sites that call these helpers.
//
// The game logic already steps by the retraces its frame took: func_80004F00 copies the count since
// the last frame started (D_8003B238) to D_800BE9E4, and the logic scales by it (D_800BE9A4 =
// count * 0.5). What holds it to 30 fps is the scheduler thread (func_800049E0), which looks at the
// game's task queue only on a retrace. A recompiled frame takes about a millisecond, so it is done
// before the next retrace, waits for it to swap (state 6), and the frame after it is then picked up
// one retrace later still: always 2 retraces. Here the scheduler is woken when a frame is swapped
// and when the game queues its next one, so the next frame starts in the retrace its predecessor
// was swapped in, and the count reads 1.
//
// CONKER_FRAME_LOG=<file> (either mode) writes a line per frame: VI, the frame's retrace count,
// scene, logic delta (D_800BE9A4), Conker's position and the camera's eye, for comparing the two
// rates.
#include <atomic>
#include "net/net_play.hpp"
#include "platform/config_line.hpp"
#include "platform/data_folder.hpp"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

#include "recomp.h"
#include "ultramodern/ultra64.h"
#include "enhancements/frame_rate/frame_rate.hpp"
#include "enhancements/frame_rate/latency.hpp"
#include "enhancements/status.hpp"
#include "enhancements/switches.hpp"
#include "runtime/game.hpp"
#include "runtime/test_off.hpp"

extern "C" void func_80004DB0(uint8_t* rdram, recomp_context* ctx);

namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kSchedulerQueue = 0x8003B218;  // D_8003B218: the scheduler thread's messages
constexpr uint32_t kAudioTaskRunning = 0x8003A581;  // D_8003A581
// func_800049E0's jump table covers messages 0 to 6 and ignores the rest; 7 is free.
constexpr int32_t kWakeMessage = 7;
constexpr int kMessageSlot = 0x64;  // func_800049E0 receives into sp+0x64
constexpr uint32_t kFrameTicks = 0x800BE9E4;    // D_800BE9E4: retraces this frame steps by
constexpr uint32_t kHalfSteps = 0x800BE9A0;     // D_800BE9A0: 30 Hz steps this frame (u8), 0 or 1 at 60 fps
constexpr uint32_t kSceneCountdown = 0x800C3A58;  // D_800C3A58 (u8), counted down by func_1501E400
constexpr uint32_t kFrameDelta = 0x800BE9A4;    // D_800BE9A4: the same as a float, 1.0 = 1/30 s
constexpr uint32_t kScene = 0x800BE9F0;         // D_800BE9F0
constexpr uint32_t kPlayerObject = 0x80088720;  // D_80088720: Conker's object, position at +0x14

// --- settings: the GRAPHICS page's last two rows, kept in conker-recomp-data/frame_rate.cfg --------
// "fps=<30|60>" and "smooth=<0|1>"; the original 30 fps without frame interpolation unless the file says
// otherwise (not every machine holds 60).
// CONKER_60FPS and CONKER_SMOOTH (0 or 1) override them for one run, and CONKER_REFRESH (see the
// renderer) turns interpolation on. The debug menu's switches change them until the game is closed;
// only the rows save them.
struct Settings {
    std::atomic<bool> sixty{false};
    std::atomic<bool> smooth{false};
};

std::mutex g_save_mutex;

std::filesystem::path config_path() {
    return conker::data_folder() / "frame_rate.cfg";
}

bool env_flag(const char* name, bool* value) {
    const char* text = std::getenv(name);
    if (text == nullptr || text[0] == '\0') {
        return false;
    }
    *value = text[0] == '1';
    return true;
}

// A function-local static: the first call (in play, after main has set the data folder) loads it.
Settings& settings() {
    static Settings* loaded = [] {
        auto* result = new Settings;
        std::ifstream file(config_path());
        for (std::string line; std::getline(file, line);) {
            const auto [key, value] = conker::config_line(line);
            if (key == "fps") {
                result->sixty.store(value == "60");
            } else if (key == "smooth") {
                result->smooth.store(value == "1");
            }
        }
        bool value;
        if (env_flag("CONKER_60FPS", &value)) {
            result->sixty.store(value);
        }
        if (env_flag("CONKER_SMOOTH", &value)) {
            result->smooth.store(value);
        }
        if (const char* refresh = std::getenv("CONKER_REFRESH"); refresh != nullptr && refresh[0] != '\0') {
            result->smooth.store(true);
        }
        return result;
    }();
    return *loaded;
}

void save_settings() {
    std::lock_guard lock(g_save_mutex);
    std::ofstream file(config_path());
    file << "fps=" << (settings().sixty.load() ? 60 : 30) << '\n'
         << "smooth=" << (settings().smooth.load() ? 1 : 0) << '\n';
    if (!file) {
        std::fprintf(stderr, "[conker] could not write %s\n", config_path().string().c_str());
    }
}

// An online match plays at 30 fps whatever the setting: not every machine in one keeps 60, and every
// player waits for the slowest. Every peer turns it off on the same frame, the session's first.
bool enabled() { return settings().sixty.load(std::memory_order_relaxed) && !conker::net::active(); }

void wake_scheduler(uint8_t* rdram) {
    osSendMesg(rdram, static_cast<int32_t>(kSchedulerQueue), kWakeMessage, OS_MESG_NOBLOCK);
}

float read_float(uint8_t* rdram, uint32_t address) {
    const int32_t bits = MEM_W(0, kseg0(address));
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void log_frame(uint8_t* rdram) {
    static FILE* file = [] {
        const char* path = std::getenv("CONKER_FRAME_LOG");
        FILE* opened = path != nullptr && path[0] != '\0' ? std::fopen(path, "w") : nullptr;
        if (opened != nullptr) {
            // Line buffered, as runs end by being killed. Windows' C runtime refuses a size of 0 (the
            // game stops: an invalid parameter) and buffers _IOLBF fully, so each line is flushed there.
            std::setvbuf(opened, nullptr, _IOLBF, BUFSIZ);
        }
        return opened;
    }();
    if (file == nullptr) {
        return;
    }
    const uint32_t object = static_cast<uint32_t>(MEM_W(0, kseg0(kPlayerObject)));
    float position[3] = {}, eye[3] = {};
    if (object >= 0x80000000u && object < 0x80800000u) {
        const uint32_t camera = static_cast<uint32_t>(MEM_W(0, kseg0(object + 0x31C)));
        for (int i = 0; i < 3; i++) {
            position[i] = read_float(rdram, object + 0x14 + 4 * i);
            if (camera >= 0x80000000u && camera < 0x80800000u) {
                eye[i] = read_float(rdram, camera + 0x13C + 4 * i);
            }
        }
    }
    std::fprintf(file, "%llu %d %x %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",
                 static_cast<unsigned long long>(conker::current_vi()), static_cast<int>(MEM_W(0, kseg0(kFrameTicks))),
                 static_cast<unsigned>(MEM_W(0, kseg0(kScene))), read_float(rdram, kFrameDelta), position[0],
                 position[1], position[2], eye[0], eye[1], eye[2]);
#if defined(_WIN32)
    std::fflush(file);
#endif
}

}  // namespace

// func_1511E780 moves a door (or another sliding or turning piece) towards open or closed (+0x80: 1
// open, 0 closed) by 3 or 6 units times the retraces of the frame, and keeps its state in the low 2
// bits of +0x73 (0 closed, 2 opening, 3 open, 1 closing). Its sound plays when the state turns: from
// 0 or 1 to 2 as it starts opening, from 2 or 3 to 1 as it starts closing. A door moved past either
// end is put back at that end with the state to match, open or closed. The intro cutscene pushes a
// door (kind 6, its open end at -82) out to -87 while the door asks to be closed, and the door steps
// back towards closed each frame. At 30 fps that step is 6, so the door never ends a frame past -82
// and stays closed as far as its state goes: no sound. At 60 fps the step is 3: once the cutscene has
// it past -85 the door is put back at its open end, open, and the next frame starts closing it, with
// its sound, every frame until the cutscene lets go: an echo. Here, at the end of func_1511E780
// (before its epilogue; $t7 still holds +0x73 as it was on entry, $t1 as it is now), a door that
// asks to be closed is never made open by that, nor one that asks to be open made closed: it keeps
// the state it had, or closing (opening) if it was open (closed).
extern "C" void conker_60fps_door_state(uint8_t* rdram, recomp_context* ctx) {
    if (!enabled()) {
        return;
    }
    constexpr int kWanted = 0x80;
    constexpr int kStateByte = 0x73;
    const gpr door = ctx->r4;
    const uint32_t before = static_cast<uint32_t>(ctx->r15) & 3;
    const uint32_t after = static_cast<uint32_t>(ctx->r9) & 3;
    const int32_t wanted = MEM_W(kWanted, door);
    uint32_t state = after;
    if (wanted == 0 && after == 3) {
        state = before <= 1 ? before : 1;  // still closed or closing
    } else if (wanted == 1 && after == 0) {
        state = before >= 2 ? before : 2;  // still open or opening
    }
    if (state != after) {
        MEM_B(kStateByte, door) = static_cast<int8_t>((MEM_BU(kStateByte, door) & ~3u) | state);
    }
}

// func_1501C880, after it queues a frame's task on D_8003B1E8.
extern "C" void conker_60fps_task_queued(uint8_t* rdram, recomp_context* /*ctx*/) {
    log_frame(rdram);
    conker::latency::task_queued();
    if (enabled()) {
        wake_scheduler(rdram);
    }
}

// func_80005020, after it swaps a frame in and tells the game the frame is done. The next frame may
// already be queued.
extern "C" void conker_60fps_swapped(uint8_t* rdram, recomp_context* /*ctx*/) {
    if (enabled()) {
        wake_scheduler(rdram);
    }
}

// func_800049E0, after each message: on a wake, try to start the queued frame, as a retrace would
// (it too waits while an audio task runs).
extern "C" void conker_60fps_scheduler_message(uint8_t* rdram, recomp_context* ctx) {
    if (static_cast<int32_t>(MEM_W(kMessageSlot, ctx->r29)) != kWakeMessage) {
        return;
    }
    if (MEM_BU(0, kseg0(kAudioTaskRunning)) == 0) {
        func_80004DB0(rdram, ctx);
    }
}

// Integer steps written as (rate * ticks) >> 1, which lose the odd half: at one retrace a frame, a
// rate of 1 never moves and 3 moves at two thirds of its speed. Called before the shift with the
// product in a register; at one retrace it becomes rate + D_800BE9A0, which alternates 0 and 1, so
// the steps of two frames, rate >> 1 and (rate + 1) >> 1, add up to the rate, as one 30 fps frame
// would. func_15116BAC and func_151169B4 move an object's s16 position toward a target (with a
// sound, so doors and platforms); func_151934B4 drops a falling object's height by its speed;
// func_8000BF60 counts down the title scene's fade of sound 0x22, which never reached 0.
extern "C" void conker_60fps_half_step(uint8_t* rdram, gpr* product) {
    if (conker::frame_rate::half_frame(rdram)) {
        *product = static_cast<gpr>(static_cast<int32_t>(*product) + MEM_BU(0, kseg0(kHalfSteps)));
    }
}

// Steps of (ticks * speed) >> n with n > 1, where splitting the 30 fps step over two frames would
// still round most of it away. Called before the shift with the product in a register; at one
// retrace a frame it becomes 2 * product on the frames that take a 30 Hz step and 0 on the others,
// so the object moves exactly as at 30 fps. func_1508F9F4 drops an entry of the six-slot effect at
// D_800D2460 by (ticks * speed) >> 4 while its speed (+0xC) climbs a tick at a time to 32: below 16
// it never moved at 60 fps.
extern "C" void conker_60fps_full_step(uint8_t* rdram, gpr* product) {
    if (conker::frame_rate::half_frame(rdram)) {
        *product = static_cast<gpr>(static_cast<int32_t>(*product) * 2 * MEM_BU(0, kseg0(kHalfSteps)));
    }
}

// Easing that moves a value a fixed share k of the way to its target every frame settles twice as fast
// at one retrace a frame. Two 60 fps frames with 1 - sqrt(1 - k) each leave the same distance as one
// 30 fps frame with k. A negative share grows a particle by the same rule.
static float per_frame_easing(uint8_t* rdram, float share) {
    if (conker::frame_rate::half_frame(rdram) && share < 1.0f) {
        return 1.0f - std::sqrt(1.0f - share);
    }
    return share;
}

extern "C" void conker_60fps_easing(uint8_t* rdram, float* share) {
    *share = per_frame_easing(rdram, *share);
}

// A direct multiplier keeps this fraction of the previous value. Two half-steps
// should have the same product as one full step.
extern "C" void conker_60fps_damping(uint8_t* rdram, float* factor) {
    if (conker::frame_rate::half_frame(rdram) && !conker::test_off("60fps_damping") && *factor >= 0.0f) {
        *factor = std::sqrt(*factor);
    }
}

extern "C" void conker_60fps_rate(uint8_t* rdram, float* amount) {
    if (conker::frame_rate::half_frame(rdram)) {
        *amount *= 0.5f;
    }
}

// A pickup's settling phase starts at zero and advances by an odd amount
// per retrace. Keep the original subtraction every two retraces. Splitting
// 0.02 into two floats changes the zero crossing of the 0.3 envelope.
extern "C" void conker_60fps_pickup_decay(uint8_t* rdram, gpr phase, float* decrement) {
    if (conker::frame_rate::half_frame(rdram) && !(phase & 1)) {
        *decrement = 0.0f;
    }
}

// The Doppler shift of a moving sound (func_80011624, flag 4): (previous distance - distance) *
// ticks / 3 sets the pitch ratio, and the pitch then moves 0.3 of the way to it every frame
// (D_8002C404). Both are tuned for two retraces a frame: at one, a frame's distance is half as far
// and is multiplied by 1 instead of 2, so the shift was a quarter of the 30 fps one, and the pitch
// settled twice as fast. The first is called before the divide with the product in $v0, the second
// before the multiply with the factor in $f10.
extern "C" void conker_60fps_doppler_distance(uint8_t* rdram, recomp_context* ctx) {
    if (conker::frame_rate::half_frame(rdram)) {
        ctx->r2 = static_cast<gpr>(static_cast<int32_t>(ctx->r2) * 4);
    }
}

extern "C" void conker_60fps_doppler_easing(uint8_t* rdram, recomp_context* ctx) {
    ctx->f10.fl = per_frame_easing(rdram, ctx->f10.fl);
}

// func_1501B320 eases two angles per player (D_800BE6C0[p], D_800BE6D0[p]) toward the heading at
// +0x388 of the player's record (*D_800DBFF0, 0x9A0 each) by a fixed share every frame: 0.1 or 0.03
// (D_80096910/D_80096914), or 1 when it should follow at once. Called after the share is loaded into
// $f6 from sp+0x38, where it is read again for the second angle; both get the 60 fps share.
extern "C" void conker_60fps_heading_easing(uint8_t* rdram, recomp_context* ctx) {
    const float share = per_frame_easing(rdram, ctx->f6.fl);
    if (share != ctx->f6.fl) {
        ctx->f6.fl = share;
        MEM_W(0x38, ctx->r29) = static_cast<int32_t>(ctx->f6.u32l);
    }
}

// Counters that go up once a frame where they should go up once a 30 Hz step. Called before the
// increment with the old value in a register; at one retrace a frame it is lowered by one unless
// this frame takes a step, so the counter keeps its 30 fps rate. func_15043384 (the HUD text pass)
// counts D_80085CD0, whose (count >> 1) % 10 picks the frame of the wobbling joystick sprite (kind
// 0x1A, D_80085AA8) beside the selected row of the OPTIONS and pause menus. func_151934B4 adds 1 to
// a falling object's speed (+0x94, up to 20), so it built up speed twice as fast.
extern "C" void conker_60fps_frame_counter(uint8_t* rdram, gpr* count) {
    if (!conker::frame_rate::thirty_hz_step(rdram)) {
        *count = static_cast<gpr>(static_cast<int32_t>(*count) - 1);
    }
}

// func_15126378 squares the axes and applies the weapon's limits before adding the result to
// +0x174 and +0x178. Scale the angles after those calculations so the stick keeps its response.
extern "C" void conker_60fps_sight(uint8_t* rdram, recomp_context* ctx) {
    if (conker::frame_rate::half_frame(rdram) && !conker::test_off("60fps_sight")) {
        ctx->f14.fl *= 0.5f;
        ctx->f12.fl *= 0.5f;
    }
}

// Skip only the state change on the intervening frame. The tail (func_1503B9BC) still builds
// its matrices and the eyelids (func_1502EEF4) still select their model parts.
extern "C" int conker_60fps_skip_step(uint8_t* rdram) {
    return !conker::frame_rate::thirty_hz_step(rdram) && !conker::test_off("60fps_steps");
}

// The C-button history shifts right once a frame. Keep the release active for two retraces.
extern "C" void conker_60fps_button_window(uint8_t* rdram, recomp_context* ctx) {
    if (conker::frame_rate::half_frame(rdram) && !conker::test_off("60fps_steps")) {
        ctx->r11 = 4;
    }
}

// A new actor starts at 2 and decrements +0x2FD *before* evaluating the pose. The pose
// readers only test for zero. Insert one extra nonzero state (2 -> 3 -> 1 -> 0) so setup
// lasts two retraces on either half of a step. Changing the initializer alone misses
// actors restored from a save, which supplies its own copy of +0x2FD.
extern "C" void conker_60fps_actor_setup(uint8_t* rdram, recomp_context* ctx) {
    if (conker::frame_rate::half_frame(rdram) && !conker::test_off("60fps_steps")) {
        if (ctx->r2 == 2) {
            ctx->r15 = 3;
        } else if (ctx->r2 == 3) {
            ctx->r15 = 1;
        }
    }
}

// When the game updates velocity before moving, both half-frames should move with the
// new velocity. Apply that update on the first half only.
extern "C" int conker_60fps_hold_velocity(uint8_t* rdram) {
    return conker::frame_rate::half_frame(rdram) && MEM_BU(0, kseg0(kHalfSteps)) != 0 &&
           !conker::test_off("60fps_velocity");
}

// The six slots can enter state 3 on either retrace. Pair samples by the
// slot's remaining lifetime (6/5, 4/3, 2/1). The speed byte at +0xC is capped
// at 32, unused in state 3 and cleared at 0x1508FB68 before the next use.
// Keep the two flip bits there for one retrace so the slot survives a restore.
extern "C" void conker_60fps_sprite_flip(uint8_t* rdram, recomp_context* ctx) {
    if (!conker::frame_rate::half_frame(rdram) || conker::test_off("60fps_steps")) {
        return;
    }
    const gpr slot = ctx->r16;
    const uint8_t speed = MEM_BU(0xC, slot);
    if (MEM_HU(0xA, slot) & 1) {
        ctx->r17 = speed >> 6;
        MEM_B(0xC, slot) = speed & 0x3F;
    } else {
        MEM_B(0xC, slot) = (speed & 0x3F) | ((ctx->r17 & 3) << 6);
    }
}

// Shake advances its phase (+0x28) after calculating the offsets. On the second
// retrace the phase is unchanged, so reuse this view's last horizontal direction
// (+0x54). Preserve the current magnitude, the other axes and the RNG advance.
extern "C" void conker_60fps_shake(uint8_t* rdram, recomp_context* ctx) {
    if (conker_60fps_hold_velocity(rdram)) {
        const float last = read_float(rdram, static_cast<uint32_t>(ctx->r16) + 0x54);
        if (last != 0.0f) {
            ctx->f16.fl = std::copysign(ctx->f16.fl, last);
        }
    }
}

// Both callers of the ambient timer use the same byte (D_800D98F0) and test for zero *before*
// subtracting. Run that test and subtraction on the first retrace of each pair. Deferring the
// first check to the second retrace lets a sound normally suppressed during a load play just
// after it. Leave the location check, random delay and choice of sound to the game.
extern "C" int conker_60fps_ambient_wait(uint8_t* rdram, gpr timer) {
    if (!conker::frame_rate::half_frame(rdram) || conker::test_off("60fps_ambient")) {
        return 0;
    }
    if (MEM_BU(0, kseg0(kHalfSteps)) != 0) {
        return 1;
    }
    const int left = MEM_BU(0, timer);
    if (left == 0) {
        return 0;
    }
    MEM_B(0, timer) = left > 2 ? left - 2 : 0;
    return 1;
}

// Timers that add or subtract ticks and act when they pass a threshold. At 30 fps they move in steps
// of 2, so a threshold that falls between two steps is reached a retrace late. Called with the
// ticks in a register; at one retrace a frame they become 2 * D_800BE9A0 (2 on every second frame),
// so the timer moves in 30 Hz steps and acts on the same retrace it would at 30 fps. func_151DE8F0
// (the title menu's input pass) repeats a held stick direction with two per player, +0x36 for left
// and right and +0x3A for up and down, from 0 to 0x33 and then from 0x28 again: one repeat every 12
// retraces at 30 fps, every 11 at 60 without this. Use the same steps for the delays between
// tail wags, blinks and particle changes so an odd delay expires on the same step at both rates.
extern "C" void conker_60fps_step_ticks(uint8_t* rdram, gpr* ticks) {
    if (static_cast<int32_t>(*ticks) == 1 && conker::frame_rate::half_frame(rdram) &&
        !conker::test_off("60fps_steps")) {
        *ticks = static_cast<gpr>(2 * MEM_BU(0, kseg0(kHalfSteps)));
    }
}

// Some callbacks express the same countdown in 30 Hz units using D_800BE9A4.
extern "C" void conker_60fps_step_delta(uint8_t* rdram, float* delta) {
    if (*delta == 0.5f && conker::frame_rate::half_frame(rdram)) {
        *delta = static_cast<float>(MEM_BU(0, kseg0(kHalfSteps)));
    }
}

// Return the first value that fails the script's less-than test. A zero
// return leaves the call alone. Guard both checks by the script cursor,
// divisor, comparison opcode and threshold, since this interpreter is shared.
extern "C" int conker_60fps_script_miss(uint8_t* rdram, gpr args, gpr script, gpr cursor) {
    if (conker::frame_rate::thirty_hz_step(rdram)) {
        return 0;
    }
    switch (MEM_W(0, kseg0(kScene))) {
    case 54: // Vertex lobby. A burst can play sound 1670 twice.
        if (cursor - script == 0xDDC && MEM_W(0, args) == 255 &&
            MEM_HU(6, cursor) == 0x212 && MEM_HU(12, cursor) == 3 &&
            !conker::test_off("60fps_vertex")) {
            return 3;
        }
        break;
    case 6: // Windy. A hit requests sound 204 or 205 unless the actor is busy.
        if (cursor - script == 0x21E && MEM_W(0, args) == 500 &&
            MEM_HU(6, cursor) == 0x212 && MEM_HU(12, cursor) == 10 &&
            !conker::test_off("60fps_windy")) {
            return 10;
        }
        break;
    }
    return 0;
}

// The match scripts serve two sides on alternate frames with "turn = 1 - turn": Total War's gas
// canisters, the flags of Colors, and half of the bots at a time. A turn also counts down that
// side's waits. The countdowns only move on every second frame at 60 fps, which was always the same
// side's turn: a canister stayed away until a late frame swapped the turns, and half of the bots'
// waits stood still while the others' ran at double speed. Change turns on the 30 Hz steps only, so
// each side gets both halves of a step.
struct ScriptTurn {
    uint16_t task;      // the script's task number, the low ten bits of its first halfword
    uint16_t store;     // offset of the instruction after the subtraction, "turn = result"
    uint16_t variable;  // the turn
};
constexpr ScriptTurn kScriptTurns[] = {
    {183, 0x0CB4, 0x1EC0}, {184, 0x06DE, 0x1EC0}, {185, 0x0A2A, 0x1EC0}, // bots
    {186, 0x0E54, 0x1ED8}, {186, 0x4290, 0x1FE0},                        // Total War: bots, canisters
    {187, 0x102C, 0x1ED8}, {187, 0x41E0, 0x2064},                        // Colors: bots, flags
    {189, 0x07B8, 0x1ED8}, {190, 0x0C26, 0x1ED8},                        // bots
};

// Heist's script counts two waits by frames, "wait = wait - 1", so they lasted half as long at 60 fps.
// Count them on the 30 Hz steps only.
struct ScriptCountdown {
    uint16_t task;
    uint16_t next;      // offset of the instruction after the subtraction
    uint16_t variable;  // the wait
};
constexpr ScriptCountdown kScriptCountdowns[] = {
    {183, 0x3A02, 0x1FA0}, // 60: before the loose money bag may turn away from a player again
    {183, 0x0AC4, 0x23B0}, // 32: used by the bots of a team
};

// Called after the script interpreter's subtraction, with its result.
extern "C" void conker_60fps_script_turn(uint8_t* rdram, gpr script, gpr cursor, gpr* result) {
    if (conker::frame_rate::thirty_hz_step(rdram)) {
        return;
    }
    const uint16_t task = MEM_HU(0, script) & 0x3FF;
    for (const ScriptTurn& turn : kScriptTurns) {
        if (turn.task == task && cursor - script == turn.store && MEM_HU(0, cursor) == 0x200E &&
            MEM_HU(2, cursor) == turn.variable && !conker::test_off("60fps_script_turns")) {
            *result = static_cast<gpr>(1 - static_cast<int32_t>(*result)); // the turn as it was
            return;
        }
    }
    for (const ScriptCountdown& wait : kScriptCountdowns) {
        if (wait.task == task && cursor - script == wait.next && MEM_HU(-8, cursor) == 0x2602 &&
            MEM_HU(-6, cursor) == wait.variable && MEM_HU(-4, cursor) == wait.variable &&
            MEM_HU(-2, cursor) == 1 && !conker::test_off("60fps_script_countdowns")) {
            *result = static_cast<gpr>(static_cast<int32_t>(*result) + 1); // the wait as it was
            return;
        }
    }
}

// The jal at 0x150AE198 sets ra to 0x150AE1A0. The skipped path keeps the
// interpreter's return address. Observe both before the game restores ra.
extern "C" void conker_script_roll_log(uint8_t* rdram, recomp_context* ctx) {
    static const bool enabled = [] {
        const char* value = std::getenv("CONKER_SCRIPT_ROLL_LOG");
        return value != nullptr && std::strcmp(value, "1") == 0;
    }();
    if (enabled) {
        std::fprintf(stderr, "[conker] VI %llu script random scene %u offset 0x%X divisor %u step %u %s\n",
                     static_cast<unsigned long long>(conker::current_vi()),
                     static_cast<unsigned>(MEM_W(0, kseg0(kScene))), static_cast<unsigned>(ctx->r17 - ctx->r16),
                     static_cast<unsigned>(ctx->r10), static_cast<unsigned>(MEM_BU(0, kseg0(kHalfSteps))),
                     static_cast<uint32_t>(ctx->r31) == 0x150AE1A0 ? "roll" : "skip");
    }
}

// Random chances rolled once a frame: `if (rand() % 1000 < 300)` and the like, where rand is
// func_150ADA20. At one retrace a frame they are rolled twice as often, so the event comes up twice
// as often. Called right after the roll with its result in $v0: on a frame that takes no 30 Hz step,
// the result becomes `miss`, a value the site's own test always reads as "not this time", so each
// 30 Hz step rolls once, as at 30 fps. The sites (config/us.toml) were found by counting each call
// site's rolls per retrace at both rates over the regression scenes, and their tests read from the
// MIPS after the call.
extern "C" void conker_60fps_chance(uint8_t* rdram, recomp_context* ctx, uint32_t miss) {
    if (!conker::frame_rate::thirty_hz_step(rdram)) {
        ctx->r2 = static_cast<gpr>(static_cast<int32_t>(miss));
    }
}

// The same for func_150ADA68, the float roll in [0, 1] in $f0 (its 16 random bits times 1/65535),
// at sites testing `roll < p` with p at most 1: 1.0, a roll it can return, never passes.
extern "C" void conker_60fps_chance_float(uint8_t* rdram, recomp_context* ctx) {
    if (!conker::frame_rate::thirty_hz_step(rdram)) {
        ctx->f0.fl = 1.0f;
    }
}

// Undo a decrement on the intervening frame, before the game stores or tests the result.
extern "C" void conker_60fps_countdown(uint8_t* rdram, gpr* count) {
    if (!conker::frame_rate::thirty_hz_step(rdram)) {
        *count = static_cast<gpr>(static_cast<int32_t>(*count) + 1);
    }
}

// D_800C3A58, a byte func_1501E400 counts down to 0 at its start: a new scene sets it to 2, and
// func_15065A5C tests it in some player states. Called right before each call of func_1501E400
// rather than from inside it, as mods cannot hook a function the port has a hook in and the Speedrun
// mod hooks this one. On a frame that takes no 30 Hz step it adds the 1 the function takes away.
extern "C" void conker_60fps_scene_countdown(uint8_t* rdram) {
    const uint8_t count = MEM_BU(0, kseg0(kSceneCountdown));
    if (count != 0 && !conker::frame_rate::thirty_hz_step(rdram)) {
        MEM_B(0, kseg0(kSceneCountdown)) = static_cast<uint8_t>(count + 1);
    }
}

// A value in a register moved by `step` once a frame: the step is taken back on a frame that takes
// no 30 Hz step, so it moves once a step. func_151DF574 (CHAPTERS) moves its row (D_8008FDB0) while
// the stick is held up or down, then slides the rows by D_8008FF24 from +-10 to 0 by 2 a frame and
// moves again only once it is 0: 5 frames, 167 ms at 30 fps but 83 ms at 60, so a key tap moved
// two rows.
extern "C" void conker_60fps_undo_step(uint8_t* rdram, gpr* value, int32_t step) {
    if (!conker::frame_rate::thirty_hz_step(rdram)) {
        *value = static_cast<gpr>(static_cast<int32_t>(*value) - step);
    }
}

// A bit flipped once a frame (an animation's two frames): kept as it was on a frame that takes no
// 30 Hz step. func_15178268 flips bit 8 of the insect's +0x1C, its wings.
extern "C" void conker_60fps_toggle(uint8_t* rdram, gpr* flipped, gpr before) {
    if (!conker::frame_rate::thirty_hz_step(rdram)) {
        *flipped = before;
    }
}

// An emitter that adds its rate to a float accumulator once a frame, without the frame's delta, and
// spawns a burst each time it passes 1: func_1515D130 (the emitters in the D_800A64A0 table, which
// spawn through func_15152B38) adds rate + random * range in $f10. At 60 fps the addition is scaled
// by the frame's delta (D_800BE9A4, 0.5 at one retrace a frame), so it spawns as often as at 30.
extern "C" void conker_60fps_emitter_rate(uint8_t* rdram, float* rate) {
    if (enabled()) {
        *rate *= read_float(rdram, kFrameDelta);
    }
}

// A particle stepped once a frame with no time step: func_1517A1EC (the water drops
// func_150C79BC lets fall off Conker while he is wet, scene 11) adds its velocity (s16 +0xA0/+0xA2/+0xA4, +0xA2 subtracted from
// +0x92) and spin (s8 +0x9C..+0x9E) to its position and angles (s16 +0x90..+0x9A), and adds 1 to
// +0xA2 (gravity) when +0xAC is 5. Its lifetime (+0xA6) already counts retraces. On a frame that
// takes no 30 Hz step, the step is taken back here before the function adds it again, so the
// particle moves once a step; its random slowdowns roll 0 on those frames (conker_60fps_chance).
extern "C" void conker_60fps_particle_step(uint8_t* rdram, recomp_context* ctx) {
    if (conker::frame_rate::thirty_hz_step(rdram)) {
        return;
    }
    const gpr particle = ctx->r4;
    MEM_H(0x90, particle) = static_cast<int16_t>(MEM_H(0x90, particle) - MEM_H(0xA0, particle));
    MEM_H(0x94, particle) = static_cast<int16_t>(MEM_H(0x94, particle) - MEM_H(0xA4, particle));
    MEM_H(0x96, particle) = static_cast<int16_t>(MEM_H(0x96, particle) - MEM_B(0x9C, particle));
    MEM_H(0x98, particle) = static_cast<int16_t>(MEM_H(0x98, particle) - MEM_B(0x9D, particle));
    MEM_H(0x9A, particle) = static_cast<int16_t>(MEM_H(0x9A, particle) - MEM_B(0x9E, particle));
    if (MEM_HU(0xAC, particle) == 5) {
        MEM_H(0xA2, particle) = static_cast<int16_t>(MEM_H(0xA2, particle) - 1);
    }
    MEM_H(0x92, particle) = static_cast<int16_t>(MEM_H(0x92, particle) + MEM_H(0xA2, particle));
}

// func_80004DB0 starts a frame only if its framebuffer is neither the one the VI shows now
// (osViGetCurrentFramebuffer, $v0 here) nor the one it will show next. There are two framebuffers,
// so a frame that starts in the retrace its predecessor was swapped in draws into the one still on
// screen. RT64 does not scan RDRAM out, so only the "next" check is kept.
extern "C" void conker_60fps_current_framebuffer(uint8_t* /*rdram*/, recomp_context* ctx) {
    if (enabled()) {
        ctx->r2 = 0;
    }
}

bool conker::frame_rate::half_frame(uint8_t* rdram) {
    return enabled() && MEM_W(0, kseg0(kFrameTicks)) == 1;
}

bool conker::frame_rate::thirty_hz_step(uint8_t* rdram) {
    return !half_frame(rdram) || MEM_BU(0, kseg0(kHalfSteps)) != 0;
}

bool conker::frame_rate::sixty_fps() { return enabled(); }

bool conker::frame_rate::smooth() { return settings().smooth.load(std::memory_order_relaxed); }

void conker::frame_rate::request_sixty_fps(bool on) {
    settings().sixty.store(on);
    std::printf("[conker] frame rate: %d fps\n", on ? 60 : 30);
    save_settings();
}

void conker::frame_rate::request_smooth(bool on) {
    settings().smooth.store(on);
    save_settings();
}

nlohmann::json conker::status::frame_rate() {
    return enhancement("frame_rate", "60 fps", enabled(), "CONKER_60FPS");
}

nlohmann::json conker::status::frame_interpolation() {
    return enhancement("frame_interpolation", "Frame interpolation", conker::frame_rate::smooth(),
                       "CONKER_SMOOTH");
}

// Off in every online match (enabled), so never one of an online host's settings; a replay's header
// still sets it.
conker::switches::Switch conker::switches::frame_rate() {
    return {"60 FPS", enabled, [](bool on) { settings().sixty.store(on); }, true};
}

// Only this machine's pictures: never part of an online host's settings.
conker::switches::Switch conker::switches::frame_interpolation() {
    return {"FRAME INTERPOLATION", conker::frame_rate::smooth, [](bool on) { settings().smooth.store(on); }, true};
}
