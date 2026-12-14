// See free_camera.hpp.
#include "enhancements/free_camera/free_camera.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "enhancements/pause_save/resume_point.hpp"
#include "net/net_play.hpp"
#include "platform/input.hpp"
#include "recomp.h"
#include "runtime/state_hash.hpp"

namespace conker::free_camera {

namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kCameraFrames = 0x800894B0;  // D_800894B0: counted once a frame by func_15122AE0
constexpr uint32_t kPlayer = 0x800CC2D0;   // D_800CC2D0: actor 0, Conker
constexpr uint32_t kActorCamera = 0x318;   // his camera, the one func_1512C490 is given
constexpr uint32_t kActorView = 0x31C;     // the view it makes: forward, eye, look-at
// In the camera: the look-at and eye func_1512C490 makes the view from, with the copies the camera's
// other steps start the next frame from (func_15122C5C).
constexpr uint32_t kLookAts[] = {0x2BC, 0x2C8, 0x2E0};
constexpr uint32_t kEyes[] = {0x2F8, 0x2EC, 0x304};
constexpr uint32_t kViewForward = 0x130;
constexpr uint32_t kViewEye = 0x13C;
constexpr uint32_t kViewAt = 0x148;
constexpr uint32_t kCameraMatrix = 0x23D;      // which of the frame's view matrices is this camera's
constexpr uint32_t kMatrixSet = 0x800BE9C0;    // D_800BE9C0: the frame's set of matrices (they alternate)
constexpr uint32_t kViewMatrices = 0x800DC2A0; // D_800DC2A0: a set's view matrices, 0x40 bytes a camera
constexpr uint32_t kLookAtLights = 0x800D9B90; // D_800D9B90: a set's look-at lights, 0x20 bytes

constexpr float kPi = 3.14159265f;
constexpr float kSpeed = 12.0f;            // world units a game frame (Conker runs about 10)
constexpr float kFastSpeed = 48.0f;
constexpr float kMouseTurn = 0.004f;       // radians a pixel
constexpr float kKeyTurn = 0.05f;          // radians a game frame
constexpr float kLookDistance = 300.0f;    // how far ahead the look-at is put
constexpr float kMaxPitch = 1.5f;
constexpr float kPadTurn = 0.06f;          // radians a game frame with the right stick all the way over
constexpr float kPadDeadzone = 0.15f;

std::atomic<bool> g_active{false};
std::atomic<bool> g_held{false};
std::atomic<uint32_t> g_keys{0};
std::mutex g_mouse_mutex;
float g_mouse_dx = 0.0f;  // under g_mouse_mutex: look not yet taken, pixels
float g_mouse_dy = 0.0f;

// Game thread only.
uint16_t g_pad_before = 0;  // last frame's buttons, so D-pad down toggles the hold once a press
bool g_flying = false;  // the eye below is in use (taken from the game's camera when it turned on)
uint32_t g_camera = 0;  // the camera func_1512C490 is running for, when the free camera's view was put in it
uint32_t g_flown_frame = 0;  // the camera frame it last moved in: func_1512C490 can run more than once a frame
float g_eye[3] = {};
float g_yaw = 0.0f;     // atan2(x, z) of where it looks, as the game's camera yaw
float g_pitch = 0.0f;   // up is positive

float read_float(uint8_t* rdram, uint32_t address) {
    const int32_t word = MEM_W(0, kseg0(address));
    float value;
    std::memcpy(&value, &word, sizeof(value));
    return value;
}

void write_float(uint8_t* rdram, uint32_t address, float value) {
    int32_t word;
    std::memcpy(&word, &value, sizeof(word));
    MEM_W(0, kseg0(address)) = word;
}

void write_vector(uint8_t* rdram, uint32_t address, const float* v) {
    for (int i = 0; i < 3; i++) {
        write_float(rdram, address + 4 * i, v[i]);
    }
}

// Starts from where the game's camera is, looking where it looks.
void take_game_view(uint8_t* rdram, uint32_t camera) {
    float at[3];
    for (int i = 0; i < 3; i++) {
        g_eye[i] = read_float(rdram, camera + kEyes[0] + 4 * i);
        at[i] = read_float(rdram, camera + kLookAts[0] + 4 * i);
    }
    const float d[3] = {at[0] - g_eye[0], at[1] - g_eye[1], at[2] - g_eye[2]};
    g_yaw = std::atan2(d[0], d[2]);
    g_pitch = std::atan2(d[1], std::sqrt(d[0] * d[0] + d[2] * d[2]));
}

void fly() {
    // A scripted shot (CONKER_FREE_CAMERA_FRAME) stays exactly where it was put: every game reads the
    // pads even in the background, so a pad played in another window would move it.
    static const bool scripted = std::getenv("CONKER_FREE_CAMERA_FRAME") != nullptr;
    if (scripted) {
        return;
    }
    float dx, dy;
    {
        std::lock_guard lock(g_mouse_mutex);
        dx = g_mouse_dx;
        dy = g_mouse_dy;
        g_mouse_dx = 0.0f;
        g_mouse_dy = 0.0f;
    }
    const uint32_t keys = g_keys.load(std::memory_order_relaxed);
    // A pad on controller 1: the left stick flies, the right one looks, R and L go up and down and Z
    // (either trigger) goes faster. Without a pad (the keyboard alone, which is controller 1 too and
    // moves its stick with W A S D) only the keys count.
    float stick_x = 0.0f, stick_y = 0.0f, look_x = 0.0f, look_y = 0.0f;
    uint16_t buttons = 0;
    const bool pad = conker::input::right_stick(&look_x, &look_y);
    if (pad) {
        conker::input::read(&buttons, &stick_x, &stick_y);
    }
    const uint16_t pressed = buttons & ~g_pad_before;
    g_pad_before = buttons;
    if (pressed & conker::input::kDDown) {
        toggle_held();
    }
    if (held()) {
        return;  // the look taken above is dropped too, so it does not jump when let go
    }
    const auto dead = [](float v) { return std::fabs(v) < kPadDeadzone ? 0.0f : v; };
    stick_x = dead(stick_x), stick_y = dead(stick_y), look_x = dead(look_x), look_y = dead(look_y);
    float turn = -dx * kMouseTurn - look_x * kPadTurn;
    float tilt = -dy * kMouseTurn + look_y * kPadTurn;
    if (keys & kLookLeft) turn += kKeyTurn;
    if (keys & kLookRight) turn -= kKeyTurn;
    if (keys & kLookUp) tilt += kKeyTurn;
    if (keys & kLookDown) tilt -= kKeyTurn;
    g_yaw = std::remainder(g_yaw + turn, 2.0f * kPi);
    g_pitch = std::clamp(g_pitch + tilt, -kMaxPitch, kMaxPitch);

    const float forward[3] = {std::sin(g_yaw) * std::cos(g_pitch), std::sin(g_pitch), std::cos(g_yaw) * std::cos(g_pitch)};
    const float right[3] = {-std::cos(g_yaw), 0.0f, std::sin(g_yaw)};
    float move[3] = {};
    const auto add = [&](const float* v, float amount) {
        for (int i = 0; i < 3; i++) move[i] += v[i] * amount;
    };
    if (keys & kForward) add(forward, 1.0f);
    if (keys & kBack) add(forward, -1.0f);
    if (keys & kRight) add(right, 1.0f);
    if (keys & kLeft) add(right, -1.0f);
    if (keys & kUp) move[1] += 1.0f;
    if (keys & kDown) move[1] -= 1.0f;
    const float length = std::sqrt(move[0] * move[0] + move[1] * move[1] + move[2] * move[2]);
    const bool fast = (keys & kFast) || (buttons & conker::input::kZ);
    const float speed = fast ? kFastSpeed : kSpeed;
    if (length > 0.0f) {
        for (int i = 0; i < 3; i++) g_eye[i] += move[i] / length * speed;
    } else if (pad) {
        // as far as the sticks are pushed, so the pad can creep up to a texture
        float analog[3] = {};
        for (int i = 0; i < 3; i++) analog[i] = forward[i] * stick_y + right[i] * stick_x;
        analog[1] += ((buttons & conker::input::kR) ? 1.0f : 0.0f) - ((buttons & conker::input::kL) ? 1.0f : 0.0f);
        for (int i = 0; i < 3; i++) g_eye[i] += analog[i] * speed;
    }
}

// The free camera's eye and look-at into the camera and the view made from it. Returns the look-at.
const float* write_view(uint8_t* rdram, uint32_t camera) {
    static float at[3];
    const float forward[3] = {std::sin(g_yaw) * std::cos(g_pitch), std::sin(g_pitch), std::cos(g_yaw) * std::cos(g_pitch)};
    for (int i = 0; i < 3; i++) at[i] = g_eye[i] + forward[i] * kLookDistance;
    for (uint32_t offset : kEyes) write_vector(rdram, camera + offset, g_eye);
    for (uint32_t offset : kLookAts) write_vector(rdram, camera + offset, at);
    const uint32_t view = static_cast<uint32_t>(MEM_W(0, kseg0(kPlayer + kActorView)));
    if ((view & 0xFF800000) == 0x80000000) {
        write_vector(rdram, view + kViewForward, forward);
        write_vector(rdram, view + kViewEye, g_eye);
        write_vector(rdram, view + kViewAt, at);
    }
    return at;
}

}  // namespace

// Not online: it writes the camera into game memory and empties the pads on this machine only (as the
// debug menu itself, which is off there).
bool active() { return g_active.load(std::memory_order_relaxed) && !conker::net::active() && !conker::net::in_place(); }

void set_active(bool on) { g_active.store(on, std::memory_order_relaxed); }

bool held() { return g_held.load(std::memory_order_relaxed); }

void toggle_held() { g_held.store(!held(), std::memory_order_relaxed); }

void set_keys(uint32_t keys) { g_keys.store(keys, std::memory_order_relaxed); }

void mouse_moved(float dx, float dy, bool right_held) {
    if (!right_held || !active()) {
        return;
    }
    std::lock_guard lock(g_mouse_mutex);
    g_mouse_dx += dx;
    g_mouse_dy += dy;
}

}  // namespace conker::free_camera

using namespace conker::free_camera;

extern "C" void func_15047B80(uint8_t* rdram, recomp_context* ctx);

// At the start of func_1512C490 (a0 the camera): for Conker's camera, the free camera's eye and
// look-at in place of the game's.
extern "C" void conker_free_camera(uint8_t* rdram, recomp_context* ctx) {
    g_camera = 0;
    const uint32_t camera = static_cast<uint32_t>(ctx->r4);
    // For scripted comparisons: CONKER_FREE_CAMERA_FRAME=<n> holds CONKER_FREE_CAMERA back until game
    // frame n, so a pad script can reach the scene first (the free camera empties the pads).
    static bool g_pose_checked = false;
    if (!g_pose_checked) {
        static const char* const from = std::getenv("CONKER_FREE_CAMERA_FRAME");
        if (from == nullptr || conker::state_hash::current_frame() >= std::strtoul(from, nullptr, 10)) {
            g_pose_checked = true;
            if (std::getenv("CONKER_FREE_CAMERA") != nullptr) set_active(true);
        }
    }
    if (!active()) {
        g_flying = false;
        return;
    }
    if (camera != static_cast<uint32_t>(MEM_W(0, kseg0(kPlayer + kActorCamera))) || (camera & 0xFF800000) != 0x80000000) {
        return;
    }
    if (!g_flying) {
        g_flying = true;
        take_game_view(rdram, camera);
        // For scripted checks: CONKER_FREE_CAMERA="x,y,z,yaw,pitch" (degrees) starts it there.
        if (const char* pose = std::getenv("CONKER_FREE_CAMERA")) {
            float eye[3], yaw_degrees = 0.0f, pitch_degrees = 0.0f;
            if (std::sscanf(pose, "%f,%f,%f,%f,%f", &eye[0], &eye[1], &eye[2], &yaw_degrees, &pitch_degrees) == 5) {
                std::copy_n(eye, 3, g_eye);
                g_yaw = yaw_degrees * kPi / 180.0f;
                g_pitch = pitch_degrees * kPi / 180.0f;
            }
            std::printf("[conker] free camera at %.2f,%.2f,%.2f,%.3f,%.3f (frame %u)\n", g_eye[0], g_eye[1], g_eye[2],
                        g_yaw * 180.0f / kPi, g_pitch * 180.0f / kPi, conker::state_hash::current_frame());
            std::fflush(stdout);
        }
        g_flown_frame = static_cast<uint32_t>(MEM_W(0, kseg0(kCameraFrames)));
        std::lock_guard lock(g_mouse_mutex);
        g_mouse_dx = 0.0f;
        g_mouse_dy = 0.0f;
    }
    if (const uint32_t frame = static_cast<uint32_t>(MEM_W(0, kseg0(kCameraFrames))); frame != g_flown_frame) {
        g_flown_frame = frame;
        fly();
    }
    // Each hold logs the pose and scene, ready for CONKER_FREE_CAMERA in a scripted before/after pair.
    static bool g_logged_hold = false;
    if (held() != g_logged_hold) {
        g_logged_hold = held();
        if (g_logged_hold) {
            conker::resume::Position position;
            const int scene = conker::resume::current_position(rdram, &position) ? position.scene : -1;
            std::printf("[conker] free camera held: scene %d pose %.2f,%.2f,%.2f,%.3f,%.3f\n", scene, g_eye[0], g_eye[1],
                        g_eye[2], g_yaw * 180.0f / kPi, g_pitch * 180.0f / kPi);
            std::fflush(stdout);
        }
    }
    write_view(rdram, camera);
    g_camera = camera;
}

// As func_1512C490 returns: the function adds to the eye it was given (Conker's sway as he stands,
// the camera's bob and shake, a turn and roll of the finished view), so the view and its matrix are
// made again here from the free camera's eye alone.
extern "C" void conker_free_camera_after(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t camera = g_camera;
    if (camera == 0) {
        return;
    }
    g_camera = 0;
    const float* at = write_view(rdram, camera);
    const uint32_t set = MEM_BU(0, kseg0(kMatrixSet));
    const uint32_t matrices = static_cast<uint32_t>(MEM_W(0, kseg0(kViewMatrices + set * 4)));
    if ((matrices & 0xFF800000) != 0x80000000) {
        return;
    }
    // func_15047B80(matrix, lights, eye, at, up): the look-at matrix func_1512C490 starts from, without
    // what it multiplies in afterwards (shake, roll, the drunk and underwater wobble).
    const auto bits = [](float value) {
        int32_t word;
        std::memcpy(&word, &value, sizeof(word));
        return static_cast<gpr>(word);
    };
    const recomp_context saved = *ctx;
    ctx->r29 -= 0x40;
    ctx->r4 = kseg0(matrices + (MEM_BU(kCameraMatrix, kseg0(camera)) << 6));
    ctx->r5 = kseg0(kLookAtLights + set * 0x20);
    ctx->r6 = bits(g_eye[0]);
    ctx->r7 = bits(g_eye[1]);
    const float rest[7] = {g_eye[2], at[0], at[1], at[2], 0.0f, 1.0f, 0.0f};
    for (int i = 0; i < 7; i++) {
        MEM_W(0x10 + 4 * i, ctx->r29) = static_cast<int32_t>(bits(rest[i]));
    }
    func_15047B80(rdram, ctx);
    *ctx = saved;
}
