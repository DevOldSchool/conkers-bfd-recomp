// CONKER_SPLIT_SCREEN_TEST=<folder> (test builds only, -DCONKER_SCRIPTED_INPUT=ON): sets up what a
// split-screen match shows only now and then, for tools/split_screen_test.py. The script writes
// commands to <folder>/do, a line each, renamed into place; they are carried out at the next frame of a
// match and the file is removed:
//   sight <player>           the rocket launcher's sight over that player's view
//   lives <player> <count>   the lives left
//   die <player>             no health left. Until then a player keeps full health, and the one computer character is
//                            kept from shooting
//   antialiasing <samples>   1 (off), 2 or 4
//   health <player> <points> kept at that from then on
//   views <file>             each view's place in the picture: left, top, right, bottom, a line a view
//   depth <file>             the line of depth each camera reads back from the picture, a line a player
//   heard <file>             how loud a sound right at each player's camera is, 0 to 32767, a line a player
// "split-screen test: in a match" is logged once a match has begun.
#include "runtime/split_screen_test.hpp"

#if CONKER_SCRIPTED_INPUT
#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "net/net_play.hpp"
#include "platform/display_mode.hpp"

extern "C" void func_151C9BA0(uint8_t* rdram, recomp_context* ctx);  // (camera, item): raises the item's sight
// (unused, x, y, z, pan out, near, far): the volume of a sound at a point, from the nearest listener
extern "C" void func_8000F6B8(uint8_t* rdram, recomp_context* ctx);
#endif

namespace conker::split_screen_test {

#if CONKER_SCRIPTED_INPUT
namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kMultiplayer = 0x800BE616;  // D_800BE616: nonzero during a match
constexpr uint32_t kLinePixels = 0x800BE620;   // D_800BE620: the picture's width, and the depth line's
constexpr uint32_t kLastView = 0x80082FA0;     // D_80082FA0: the scene's views less one
constexpr uint32_t kViews = 0x800BE628;        // D_800BE628: a pointer to the views' records
constexpr uint32_t kViewSize = 0x180;
constexpr uint32_t kViewTop = 0x24;  // floats, in the game's pixels
constexpr uint32_t kViewBottom = 0x28;
constexpr uint32_t kViewLeft = 0x2C;
constexpr uint32_t kViewRight = 0x30;
constexpr uint32_t kCameras = 0x800DBFF0;  // D_800DBFF0: a pointer to the views' cameras
constexpr uint32_t kCameraSize = 0x9A0;
constexpr uint32_t kCameraPlace = 0x2F8;  // three floats
constexpr int16_t kHeardNear = 50;        // full volume nearer than this, in the game's units
constexpr int16_t kHeardFar = 200;        // silent from here on
constexpr uint32_t kActors = 0x800CC2D0;
constexpr uint32_t kActorSize = 0x32C;
constexpr uint32_t kActorHealth = 0x1CA;
constexpr uint32_t kActorCamera = 0x318;
constexpr uint32_t kCameraDepthLine = 0x8BC;
constexpr uint32_t kLives = 0x800D2144;  // the players table, 0x1C bytes each
constexpr uint32_t kLivesSize = 0x1C;
constexpr int kRocketLauncher = 0x16;
constexpr int kPlayers = 4;
constexpr uint32_t kMostPixels = 640;

std::array<int8_t, kPlayers> most_health{};
std::array<bool, kPlayers> dying{};

void keep_health(uint8_t* rdram) {
    for (int player = 0; player < kPlayers; player++) {
        int8_t& most = most_health[player];
        const gpr health = kseg0(kActors + player * kActorSize + kActorHealth);
        most = std::max(most, static_cast<int8_t>(MEM_B(0, health)));
        if (!dying[player] && most > 0) {
            MEM_B(0, health) = most;
        }
    }
    // The one computer character, which keeps the match going once a single player is left, comes right
    // after the players. It dies as often as it comes back, before it can shoot them.
    const int computer = static_cast<int>(MEM_W(0, kseg0(kLastView))) + 1;
    MEM_B(0, kseg0(kLives + computer * kLivesSize)) = 5;
    MEM_B(kActorHealth, kseg0(kActors + computer * kActorSize)) = 0;
}

uint32_t camera_of(uint8_t* rdram, int player) {
    return static_cast<uint32_t>(MEM_W(kActorCamera, kseg0(kActors + player * kActorSize)));
}

void raise_sight(uint8_t* rdram, const recomp_context* ctx, int player) {
    recomp_context call = *ctx;
    call.r29 = ctx->r29 - 0x100;
    call.r4 = kseg0(camera_of(rdram, player));
    call.r5 = kRocketLauncher;
    func_151C9BA0(rdram, &call);
}

float read_float(uint8_t* rdram, uint32_t address) {
    const uint32_t bits = static_cast<uint32_t>(MEM_W(0, kseg0(address)));
    return std::bit_cast<float>(bits);
}

void write_views(uint8_t* rdram, const std::string& path) {
    std::ofstream out(path);
    const int views = std::min(static_cast<int>(MEM_W(0, kseg0(kLastView))) + 1, kPlayers);
    for (int i = 0; i < views; i++) {
        const uint32_t view = static_cast<uint32_t>(MEM_W(0, kseg0(kViews))) + i * kViewSize;
        out << read_float(rdram, view + kViewLeft) << ' ' << read_float(rdram, view + kViewTop) << ' '
            << read_float(rdram, view + kViewRight) << ' ' << read_float(rdram, view + kViewBottom) << '\n';
    }
}

void write_depth(uint8_t* rdram, const std::string& path) {
    std::ofstream out(path);
    const uint32_t pixels = std::min(static_cast<uint32_t>(MEM_W(0, kseg0(kLinePixels))), kMostPixels);
    const int players = std::min(static_cast<int>(MEM_W(0, kseg0(kLastView))) + 1, kPlayers);
    for (int player = 0; player < players; player++) {
        const gpr line = MEM_W(kCameraDepthLine, kseg0(camera_of(rdram, player)));
        for (uint32_t i = 0; i < pixels; i++) {
            out << MEM_HU(i * 2, line) << ' ';
        }
        out << '\n';
    }
}

void write_heard(uint8_t* rdram, const recomp_context* ctx, const std::string& path) {
    std::ofstream out(path);
    const int players = std::min(static_cast<int>(MEM_W(0, kseg0(kLastView))) + 1, kPlayers);
    for (int player = 0; player < players; player++) {
        const uint32_t place = static_cast<uint32_t>(MEM_W(0, kseg0(kCameras))) + player * kCameraSize + kCameraPlace;
        recomp_context call = *ctx;
        call.f_odd = call.mips3_float_mode ? &call.f1.u32l : &call.f0.u32h;
        const gpr sp = ctx->r29 - 0x100;
        call.r29 = sp;
        call.r4 = 0;
        call.r5 = static_cast<int16_t>(read_float(rdram, place));
        call.r6 = static_cast<int16_t>(read_float(rdram, place + 4));
        call.r7 = static_cast<int16_t>(read_float(rdram, place + 8));
        MEM_W(0x10, sp) = static_cast<int32_t>(sp + 0x40);
        MEM_W(0x14, sp) = kHeardNear;
        MEM_W(0x18, sp) = kHeardFar;
        func_8000F6B8(rdram, &call);
        out << static_cast<int32_t>(call.r2) << '\n';
    }
}

void carry_out(uint8_t* rdram, const recomp_context* ctx, const std::string& command) {
    std::istringstream words(command);
    std::string name;
    words >> name;
    if (name == "depth" || name == "views" || name == "heard") {
        std::string path;
        std::getline(words >> std::ws, path);
        if (name == "depth") {
            write_depth(rdram, path);
        } else if (name == "views") {
            write_views(rdram, path);
        } else {
            write_heard(rdram, ctx, path);
        }
    } else if (name == "antialiasing") {
        int samples = 0;
        words >> samples;
        conker::display::request_antialiasing(samples);
    } else {
        int player = 0;
        int count = 0;
        words >> player >> count;
        player--;
        if (player < 0 || player >= kPlayers) {
            std::fprintf(stderr, "[conker] split-screen test: no such player: %s\n", command.c_str());
            return;
        }
        if (name == "sight") {
            raise_sight(rdram, ctx, player);
        } else if (name == "lives") {
            MEM_B(0, kseg0(kLives + player * kLivesSize)) = static_cast<int8_t>(count);
        } else if (name == "health") {
            most_health[player] = static_cast<int8_t>(count);
            MEM_B(kActorHealth, kseg0(kActors + player * kActorSize)) = static_cast<int8_t>(count);
        } else if (name == "die") {
            dying[player] = true;
            MEM_B(kActorHealth, kseg0(kActors + player * kActorSize)) = 0;
        } else {
            std::fprintf(stderr, "[conker] split-screen test: what is \"%s\"?\n", command.c_str());
            return;
        }
    }
    std::fprintf(stderr, "[conker] split-screen test: did %s\n", command.c_str());
}

}  // namespace

namespace {

const char* test_folder() {
    static const char* const folder = std::getenv("CONKER_SPLIT_SCREEN_TEST");
    return folder;
}

}  // namespace

bool running() { return test_folder() != nullptr; }

void frame(uint8_t* rdram, recomp_context* ctx) {
    const char* const folder = test_folder();
    if (folder == nullptr || net::active() || MEM_BU(0, kseg0(kMultiplayer)) == 0) {
        return;
    }
    static bool said = false;
    if (!said) {
        said = true;
        std::fprintf(stderr, "[conker] split-screen test: in a match\n");
    }
    keep_health(rdram);
    const std::filesystem::path commands = std::filesystem::path(folder) / "do";
    std::ifstream in(commands);
    if (!in) {
        return;
    }
    std::string command;
    while (std::getline(in, command)) {
        carry_out(rdram, ctx, command);
    }
    in.close();
    std::error_code ignored;
    std::filesystem::remove(commands, ignored);
}
#else
bool running() { return false; }
void frame(uint8_t* /*rdram*/, recomp_context* /*ctx*/) {}
#endif

}  // namespace conker::split_screen_test
