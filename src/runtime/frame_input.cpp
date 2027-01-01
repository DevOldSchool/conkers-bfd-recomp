// One input record per game frame and the fixed step; see frame_input.hpp. Native helpers called
// from the [[patches.hook]] snippets in config/us.toml.
#include "runtime/frame_input.hpp"
#include "enhancements/consistent_controls/consistent_controls.hpp"

#include <fstream>
#include <algorithm>
#include <filesystem>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "recomp.h"
#include "librecomp/addresses.hpp"
#include "librecomp/game.hpp"
#include "build_version.h"
#include "enhancements/consistent_controls/mouse_look.hpp"
#include "enhancements/frame_rate/frame_rate.hpp"
#include "enhancements/frame_rate/latency.hpp"
#include "enhancements/mp_characters/mp_characters.hpp"
#include "enhancements/more_bots/more_bots.hpp"
#include "enhancements/my_view/my_view.hpp"
#include "enhancements/pause_save/resume_point.hpp"
#include "enhancements/switches.hpp"
#include "platform/display_mode.hpp"
#include "platform/input_config.hpp"
#include "runtime/game.hpp"
#include "runtime/settings_test.hpp"
#include "runtime/split_screen_test.hpp"
#include "net/net_play.hpp"
#include "runtime/state_hash.hpp"
#include "ultramodern/ultramodern.hpp"
#include "runtime/replay_controls.hpp"
#include "runtime/snapshot.hpp"

namespace conker::trace { void game_frame(uint32_t frame); }

namespace {

using conker::frame_input::Mouse;
using conker::frame_input::Port;
using conker::frame_input::Record;

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kFrameTicks = 0x800BE9E4;  // D_800BE9E4: retraces this frame steps by

constexpr const char* kCameraSwap = "CAMERA SWAP";  // the header's name for input::camera_swapped

const bool g_fixed_step_variable = [] {
    const char* value = std::getenv("CONKER_FIXED_STEP");
    return value != nullptr && value[0] == '1';
}();

// A net session started from the command line is known once main has read it, before the game
// starts; one the lobby starts turns it on while the game runs (enter_fixed_step).
std::atomic<bool> g_fixed_in_place{false};
bool fixed_on() { return g_fixed_step_variable || g_fixed_in_place.load(std::memory_order_relaxed) || conker::net::active(); }

// The mouse aim speed (the CONTROLS page's MOUSE AIM row, a percentage) scales the mouse's motion
// while it aims (it aimed the frame before, mouse_look::aiming), not while it turns the camera. It
// is applied as the motion goes into the record, so a replay, or another machine running the same
// records, aims as this machine's player did whatever its own setting. It is kept in
// conker-recomp-data/input.cfg ("mouse_aim=<percent>", src/platform/input_config.hpp);
// CONKER_MOUSE_SENSITIVITY (a scale, 1 = 100%) sets it for one run.

int clamp_mouse_speed(int percent) {
    return std::clamp(percent, conker::frame_input::kMinMouseSpeed, conker::frame_input::kMaxMouseSpeed);
}

constexpr int kDefaultMouseAim = 200;  // percent, when input.cfg has none

// As input.cfg has it now (asked again by reload_input_settings).
int kept_mouse_speed() {
    if (const char* value = std::getenv("CONKER_MOUSE_SENSITIVITY"); value != nullptr && value[0] != '\0') {
        const float scale = std::strtof(value, nullptr);
        if (scale > 0.0f) {
            return clamp_mouse_speed(static_cast<int>(std::lround(scale * 100.0f)));
        }
    }
    const std::string kept = conker::input_config::get("mouse_aim");
    return kept.empty() ? kDefaultMouseAim : clamp_mouse_speed(std::atoi(kept.c_str()));
}

std::atomic<int> g_mouse_speed{kept_mouse_speed()};

// The CONTROLS page's INVERT rows, per port ("invert_aim<port 1 to 4>=1"), go into the port's record
// as its flags, which consistent controls read, so another machine running the same records plays as
// this machine's player did. INVERT MOUSE AIM ("invert_mouse_aim=1") turns the mouse's aim the other
// way as its motion goes into the record, as the aim speed does.
using conker::frame_input::kInverts;

struct InvertSetting {
    const char* key;
    const char* name;
    uint16_t flag;
};
constexpr InvertSetting kInvertSettings[kInverts] = {
    // In frame_input::Invert's order.
    {"invert_aim", "aim", Port::kInvertAim},
    {"invert_camera", "camera", Port::kInvertCamera},
    {"invert_swimming", "swimming", Port::kInvertSwimming},
    {"invert_flying", "flying", Port::kInvertFlying},
};

std::string invert_key(int what, int port) { return kInvertSettings[what].key + std::to_string(port + 1); }

std::atomic<bool> g_inverted[kInverts][conker::input::kPorts] = {};
std::atomic<bool> g_invert_mouse_aim{false};

bool load_inverts() {
    for (int port = 0; port < conker::input::kPorts; port++) {
        for (int what = 0; what < kInverts; what++) {
            g_inverted[what][port].store(conker::input_config::get(invert_key(what, port)) == "1");
        }
    }
    g_invert_mouse_aim.store(conker::input_config::get("invert_mouse_aim") == "1");
    return true;
}
const bool g_invert_loaded = load_inverts();

// The CONTROLS page's STICK AIM, per port ("stick_aim<port 1 to 4>=<percent>", 100 unless set),
// scales the right stick as it goes into the record, so another machine running the same records
// aims as this machine's player did. The game turns no faster than with the stick all the way over
// (values past it change nothing: logged on It's War's mounted gun), so above 100% the stick only
// gets there sooner; below it, the most it aims is slower too.
std::string stick_aim_key(int port) { return "stick_aim" + std::to_string(port + 1); }

constexpr int kDefaultStickAim = 100;

std::atomic<int> g_stick_aim[conker::input::kPorts] = {};

bool load_stick_aims() {
    for (int port = 0; port < conker::input::kPorts; port++) {
        const std::string kept = conker::input_config::get(stick_aim_key(port));
        g_stick_aim[port].store(kept.empty() ? kDefaultStickAim
                                             : std::clamp(std::atoi(kept.c_str()), conker::frame_input::kMinStickAim,
                                                          conker::frame_input::kMaxStickAim));
    }
    return true;
}
const bool g_stick_aim_loaded = load_stick_aims();

// The live mouse's motion since it was last taken, scaled by the aim speed while the port's mouse
// aims.
void take_live_mouse(int port, float* dx, float* dy, int* zoom) {
    conker::input::take_mouse(dx, dy, zoom);
    if (!conker::mouse_look::aiming(port)) {
        return;
    }
    const float scale = static_cast<float>(g_mouse_speed.load(std::memory_order_relaxed)) / 100.0f;
    *dx *= scale;
    *dy *= g_invert_mouse_aim.load(std::memory_order_relaxed) ? -scale : scale;
}

std::mutex g_mutex;
Record g_record;          // under g_mutex
bool g_started = false;   // under g_mutex: a frame has been sampled
bool g_mouse_taken[conker::input::kPorts] = {};  // under g_mutex: a port's mouse motion this frame handed out
thread_local bool t_game_thread = false;  // set on the thread that runs the game frames
uint32_t g_count_calls = 0;              // game thread only: osGetCount calls this frame
uint32_t g_frames_cut = 0;               // under g_mutex: frames a test replay left out (test_cuts)
// Native state the game's memory depends on, carried by a snapshot (runtime/snapshot.hpp): the last
// frame's record (its frame number is the game's count and clock).
const bool g_snapshot_fields = [] {
    // The mice's motion goes into float maths and their flag is a bool.
    conker::snapshot::add("frame_input.record", &g_record, sizeof(g_record), [](const uint8_t* bytes) {
        for (int i = 0; i < conker::input::kPorts; i++) {
            const size_t at = offsetof(Record, mice) + i * sizeof(Mouse);
            float dx, dy;
            std::memcpy(&dx, bytes + at + offsetof(Mouse, dx), sizeof(dx));
            std::memcpy(&dy, bytes + at + offsetof(Mouse, dy), sizeof(dy));
            if (!std::isfinite(dx) || !std::isfinite(dy) || bytes[at + offsetof(Mouse, captured)] > 1) {
                return false;
            }
        }
        return true;
    });
    conker::snapshot::add_bools("frame_input.started", &g_started, 1);
    // Only test replays leave frames out, so a player's snapshots stay as they are.
    if (std::getenv("CONKER_TEST_CUTS")) {
        conker::snapshot::add("frame_input.frames_cut", &g_frames_cut, sizeof(g_frames_cut));
    }
    conker::snapshot::add_bools("frame_input.mouse_taken", g_mouse_taken, conker::input::kPorts);
    return true;
}();

// librecomp's osGetCount asks this first (tools/patches/n64modernruntime-count-override.patch).
// The game uses the CPU count as randomness: func_15008340 and others multiply the RNG by it to pick
// points in a region, and on the game thread that count then depends on how fast the frame ran.
// With the fixed step the game thread gets a count made of the frame number and the calls so far
// in the frame instead: 1,562,500 a frame (46.875 MHz over 30), 4,096 a call. Other threads (Rare's
// VI manager keeps the OS time with it) keep the clock.
extern "C" bool (*recomp_get_count_override)(uint32_t* count);

// Under g_mutex: the frame the game's clocks are at. A session's machines have to count alike, and only
// this one knows of the frames its replay left out before the session.
uint32_t clock_frame() { return g_record.frame + (conker::net::active() ? 0 : g_frames_cut); }

bool frame_count(uint32_t* count) {
    if (!t_game_thread) {
        return false;
    }
    uint32_t frame;
    {
        std::lock_guard lock(g_mutex);
        frame = clock_frame();
    }
    *count = frame * 1562500u + g_count_calls++ * 4096u;
    return true;
}


// Graphics tasks the game has sent its scheduler (func_1501C880) and display lists RT64 has
// finished, after which the frame's colour and depth are back in RDRAM.
std::mutex g_gfx_mutex;
uint64_t g_gfx_sent = 0;          // game thread only
uint64_t g_gfx_done = 0;          // under g_gfx_mutex
std::atomic<bool> g_gfx_queue_made{false};

// The queue the renderer tells the game thread on when it finishes a task: an OSMesgQueue with
// its slots in the scratch RDRAM above the game's 4 MiB (see ultra_extras.cpp). The game's threads
// take turns (one runs at a time, swapping only in OS calls), so the game thread waits in
// osRecvMesg, which lets Rare's scheduler thread run and start the task being waited for.
constexpr uint32_t kGfxDoneQueue = 0x807FC000;
constexpr uint32_t kGfxDoneSlots = 0x807FC020;
constexpr int32_t kGfxDoneSlotCount = 8;

uint64_t gfx_done() {
    std::lock_guard lock(g_gfx_mutex);
    return g_gfx_done;
}

// With the fixed step: wait for RT64 to finish every graphics task the game has sent. The game reads
// the depth buffer in RDRAM (see the callers), and what it holds depends on whether RT64 has got
// through the last display list yet.
void wait_for_gfx(uint8_t* rdram) {
    // The renderer tells on every task, waited for or not: take what is there first.
    while (osRecvMesg(rdram, static_cast<int32_t>(kGfxDoneQueue), NULLPTR, OS_MESG_NOBLOCK) == 0) {
    }
    while (gfx_done() < g_gfx_sent) {
        osRecvMesg(rdram, static_cast<int32_t>(kGfxDoneQueue), NULLPTR, OS_MESG_BLOCK);
    }
    // More finished than sent would mean tasks sent some other way, and the wait no longer waits for
    // the right one.
    static bool warned = false;
    if (gfx_done() > g_gfx_sent && !warned) {
        warned = true;
        std::fprintf(stderr, "[conker] fixed step: RT64 finished %llu graphics tasks but the game sent %llu\n",
                     static_cast<unsigned long long>(gfx_done()), static_cast<unsigned long long>(g_gfx_sent));
    }
}

int32_t fixed_ticks() { return conker::frame_rate::sixty_fps() ? 1 : 2; }

int8_t stick_axis(float value) { return static_cast<int8_t>(value * 80.0f); }  // as the PIF answers

int8_t right_axis(float value) {
    const float scaled = value * 127.0f;
    return static_cast<int8_t>(scaled < -127.0f ? -127.0f : scaled > 127.0f ? 127.0f : scaled);
}

Port sample_port(int index) {
    Port port;
    if (!conker::input::connected(index)) {
        return port;
    }
    float x = 0.0f;
    float y = 0.0f;
    conker::input::read(&port.buttons, &x, &y, index);
#if CONKER_SCRIPTED_INPUT
    if (index == 0) {
        port.buttons |= conker::scripted_buttons();
    }
#endif
    port.stick_x = stick_axis(x);
    port.stick_y = stick_axis(y);
    port.flags = Port::kConnected;
    float right_x = 0.0f;
    float right_y = 0.0f;
    // CONKER_TEST_NO_RIGHT_STICK=1: the pads count as having none, as the keyboard alone (tests).
    static const bool no_right_stick = std::getenv("CONKER_TEST_NO_RIGHT_STICK") != nullptr;
    if (!no_right_stick && conker::input::right_stick(&right_x, &right_y, index)) {
        port.flags |= Port::kRightStick;
        // Only while the pad aims (it aimed in the last frame's pad hook), as the mouse's speed. Online
        // this machine's controller 1 plays the session's port for it (as its mouse does).
        const int game_port = conker::net::active() && index == 0 ? conker::net::local_port() : index;
        const float scale = conker::consistent_controls::stick_aiming(game_port)
                                ? static_cast<float>(g_stick_aim[index].load(std::memory_order_relaxed)) / 100.0f
                                : 1.0f;
        port.right_x = right_axis(right_x * scale);
        port.right_y = right_axis(right_y * scale);
    }
    if (conker::input::has_rumble(index)) {
        port.flags |= Port::kRumble;
    }
    port.flags |= Port::kRightStickAims;
    for (int what = 0; what < kInverts; what++) {
        if (g_inverted[what][index].load(std::memory_order_relaxed)) {
            port.flags |= kInvertSettings[what].flag;
        }
    }
    if (conker::consistent_controls::enabled()) {
        port.flags |= Port::kConsistentControls;
    }
    if (conker::input::camera_swapped()) {
        port.flags |= Port::kCameraSwap;
    }
    return port;
}

Record sample_live() {
    Record record;
    for (int i = 0; i < conker::input::kPorts; i++) {
        record.ports[i] = sample_port(i);
    }
    record.mice[0].captured = conker::input::mouse_captured();
    return record;
}

// The record before the first frame: the live input, or online the session's ports.
Record boot_record() { return conker::net::active() ? conker::net::boot_record() : sample_live(); }

// A "# switch LABEL=0|1" line of a replay (or the host's settings): sets that switch as the
// recording (or the host) has it.
void apply_header_line(const char* line, const char* source, bool from_another_machine) {
    char label[64];
    int on = 0;
    if (std::sscanf(line, "# switch %63[^=]=%d", label, &on) == 2) {
        if (std::strcmp(label, kCameraSwap) == 0) {
            if (from_another_machine) {
                return;  // each player's own online (Port::kCameraSwap)
            }
            if (conker::input::camera_swapped() != (on != 0)) {
                conker::input::set_camera_swapped(on != 0);
                std::printf("[conker] %s: %s %s\n", source, label, on ? "on" : "off");
            }
            return;
        }
        if (std::strcmp(label, "SMOOTH MOTION") == 0) {
            std::strcpy(label, "FRAME INTERPOLATION");  // its name in replays recorded up to v0.1.4
        }
        for (const conker::switches::Switch& item : conker::switches::all()) {
            if (std::strcmp(item.label, label) == 0) {
                if (item.local && from_another_machine) {
                    return;  // this machine's own (it writes files): not another machine's to set
                }
                if (item.on() != (on != 0)) {
                    item.set(on != 0);
                    std::printf("[conker] %s: %s %s\n", source, label, on ? "on" : "off");
                }
                return;
            }
        }
        // The label can come from the host: printable characters only, not a terminal's escapes.
        std::string shown;
        for (const char* c = label; *c != '\0' && shown.size() < 64; c++) {
            shown += (*c >= 32 && *c < 127) ? *c : '?';
        }
        std::printf("[conker] %s: switch %s is not in this build\n", source, shown.c_str());
        return;
    }
    char build[128];
    int fixed = 0;
    if (std::sscanf(line, "# conker-replay 1 build=%127s fixed_step=%d", build, &fixed) == 2) {
        if (std::strcmp(build, CONKER_BUILD_VERSION) != 0) {
            // As the label above: the host's word, shown without a terminal's escapes.
            for (char* c = build; *c != '\0'; c++) {
                if (*c < 32 || *c >= 127) {
                    *c = '?';
                }
            }
            std::printf("[conker] %s: made with build %s, this is %s; it may not match\n", source, build,
                        CONKER_BUILD_VERSION);
        }
        if ((fixed != 0) != fixed_on()) {
            std::printf("[conker] %s: made with CONKER_FIXED_STEP=%d; it will not match without it\n", source, fixed);
        }
    }
}

void log_record(const Record& record) {
    static FILE* file = [] {
        const char* path = std::getenv("CONKER_FRAME_INPUT_LOG");
        FILE* opened = path != nullptr && path[0] != '\0' ? std::fopen(path, "w") : nullptr;
        if (opened != nullptr) {
            // Line buffered, as runs end by being killed. Windows' C runtime refuses a size of 0 (the
            // game stops: an invalid parameter) and buffers _IOLBF fully, so each line is flushed there.
            std::setvbuf(opened, nullptr, _IOLBF, BUFSIZ);
            std::fputs(conker::frame_input::settings_header().c_str(), opened);
        }
        return opened;
    }();
    if (file == nullptr) {
        return;
    }
    std::fprintf(file, "%u %llu", record.frame, static_cast<unsigned long long>(conker::current_vi()));
    for (const Port& port : record.ports) {
        std::fprintf(file, " %x:%04x,%d,%d,%d,%d", port.flags, port.buttons, port.stick_x, port.stick_y, port.right_x,
                     port.right_y);
    }
    for (const Mouse& mouse : record.mice) {
        std::fprintf(file, " m%d:%.9g,%.9g,%d", mouse.captured, mouse.dx, mouse.dy, mouse.zoom);
    }
    std::fputc('\n', file);
#if defined(_WIN32)
    std::fflush(file);
#endif
}

// CONKER_FRAME_INPUT_REPLAY=<file>: the records of a CONKER_FRAME_INPUT_LOG, by frame number.
// Refused online. A headless test build (CONKER_SCRIPTED_INPUT) can supply only this machine's pad there,
// with CONKER_NET_TEST_INPUT, and never a replay's settings: the session takes those from the host.
template <bool LocalPad = false>
const std::vector<Record>& replay() {
    static const std::vector<Record> records = [] {
        std::vector<Record> loaded;
#if CONKER_SCRIPTED_INPUT
        const char* variable = LocalPad ? "CONKER_NET_TEST_INPUT" : "CONKER_FRAME_INPUT_REPLAY";
#else
        const char* variable = "CONKER_FRAME_INPUT_REPLAY";
#endif
        const char* path = std::getenv(variable);
        FILE* file = path != nullptr && path[0] != '\0' ? std::fopen(path, "r") : nullptr;
        if (file == nullptr) {
            if (path != nullptr && path[0] != '\0') {
                std::fprintf(stderr, "[conker] %s=%s: cannot open it\n", variable, path);
            }
            return loaded;
        }
        char line[512];
        while (std::fgets(line, sizeof(line), file) != nullptr) {
            if (line[0] == '#') {
                if (!LocalPad) {
                    apply_header_line(line, "replay", false);
                }
                continue;
            }
            Record record;
            unsigned long long vi = 0;
            int at = 0;
            if (std::sscanf(line, "%u %llu%n", &record.frame, &vi, &at) != 2 || record.frame != loaded.size() + 1) {
                break;
            }
            bool ok = true;
            for (Port& port : record.ports) {
                unsigned flags = 0, buttons = 0;
                int x = 0, y = 0, right_x = 0, right_y = 0, used = 0;
                ok = ok && std::sscanf(line + at, " %x:%x,%d,%d,%d,%d%n", &flags, &buttons, &x, &y, &right_x, &right_y,
                                       &used) == 6;
                at += used;
                port = {static_cast<uint16_t>(buttons), static_cast<int8_t>(x), static_cast<int8_t>(y),
                        static_cast<int8_t>(right_x), static_cast<int8_t>(right_y), static_cast<uint16_t>(flags)};
            }
            // A mouse a port; logs from before M3 have controller 1's alone.
            for (int i = 0; ok && i < conker::input::kPorts; i++) {
                Mouse& mouse = record.mice[i];
                int captured = 0, zoom = 0, used = 0;
                if (std::sscanf(line + at, " m%d:%f,%f,%d%n", &captured, &mouse.dx, &mouse.dy, &zoom, &used) != 4) {
                    ok = i > 0;
                    mouse = {};
                    break;
                }
                at += used;
                mouse.captured = captured != 0;
                mouse.zoom = static_cast<int8_t>(zoom);
            }
            if (!ok) {
                break;
            }
            loaded.push_back(record);
        }
        std::fclose(file);
        std::printf("[conker] replaying %zu frames of input from %s\n", loaded.size(), path);
        return loaded;
    }();
    return records;
}

}  // namespace

namespace conker::frame_input {

bool fixed_step() { return fixed_on(); }

void reload_input_settings() {
    g_mouse_speed.store(kept_mouse_speed());
    load_inverts();
    load_stick_aims();
    consistent_controls::reload_slow_zoom_aim();
}

uint32_t count_reads() { return g_count_calls; }
void set_count_reads(uint32_t reads) { g_count_calls = reads; }

bool enter_fixed_step(uint8_t* rdram) {
    if (fixed_on()) {
        g_fixed_in_place.store(true);
        return true;
    }
    if (!take_audio_frames(rdram)) {
        return false;
    }
    if (!g_gfx_queue_made.load()) {
        osCreateMesgQueue(rdram, static_cast<int32_t>(kGfxDoneQueue), static_cast<int32_t>(kGfxDoneSlots),
                          kGfxDoneSlotCount);
        g_gfx_queue_made.store(true);
    }
    recomp_get_count_override = frame_count;
    g_fixed_in_place.store(true);
    std::printf("[conker] fixed step on (online session)\n");
    return true;
}

void leave_fixed_step() {
    if (!g_fixed_in_place.exchange(false) || fixed_on()) {
        return;
    }
    recomp_get_count_override = nullptr;
    std::printf("[conker] fixed step off\n");
}

void set_frame(uint32_t frame) {
    std::lock_guard lock(g_mutex);
    g_record.frame = frame;
}

void restore_settings(const std::string& header) {
    size_t at = 0;
    while (at < header.size()) {
        size_t end = header.find('\n', at);
        if (end == std::string::npos) {
            end = header.size();
        }
        apply_header_line(header.substr(at, end - at).c_str(), "back from the session", false);
        at = end + 1;
    }
}

std::string settings_header() {
    std::string text = "# conker-replay 1 build=" + std::string(CONKER_BUILD_VERSION) +
                       " fixed_step=" + (fixed_on() ? "1" : "0") + "\n";
    for (const switches::Switch& item : switches::all()) {
        text += "# switch " + std::string(item.label) + "=" + (item.on() ? "1" : "0") + "\n";
    }
    text += "# switch " + std::string(kCameraSwap) + "=" + (input::camera_swapped() ? "1" : "0") + "\n";
    return text;
}

void apply_settings(const std::string& header, const char* source) {
    size_t at = 0;
    while (at < header.size()) {
        size_t end = header.find('\n', at);
        if (end == std::string::npos) {
            end = header.size();
        }
        apply_header_line(header.substr(at, end - at).c_str(), source, true);
        at = end + 1;
    }
}

std::chrono::steady_clock::time_point clock_now() {
    if (!fixed_on()) {
        return std::chrono::steady_clock::now();
    }
    uint32_t frame;
    {
        std::lock_guard lock(g_mutex);
        frame = clock_frame();
    }
    const int64_t rate = frame_rate::sixty_fps() ? 60 : 30;
    return std::chrono::steady_clock::time_point(std::chrono::microseconds(int64_t{frame} * 1000000 / rate));
}

void gfx_task_done() {
    {
        std::lock_guard lock(g_gfx_mutex);
        g_gfx_done++;
    }
    // Only while something waits on it: after a session the queue has no reader, and a message that
    // finds it full is sent again, so the idle thread would go round them for ever.
    if (g_gfx_queue_made.load() && fixed_on()) {
        ultramodern::enqueue_external_message(static_cast<int32_t>(kGfxDoneQueue), 0, false, true);
    }
}

Record current() {
    {
        std::lock_guard lock(g_mutex);
        if (g_started) {
            return g_record;
        }
    }
    return boot_record();
}

Port port(int index) {
    if (index < 0 || index >= input::kPorts) {
        return {};
    }
    {
        std::lock_guard lock(g_mutex);
        if (g_started) {
            return g_record.ports[index];
        }
    }
    return net::active() ? net::boot_record().ports[index] : sample_port(index);
}

int mouse_speed() { return g_mouse_speed.load(); }

void set_mouse_speed(int percent) {
    percent = clamp_mouse_speed(percent);
    if (g_mouse_speed.exchange(percent) == percent) {
        return;
    }
    std::printf("[conker] mouse aim %d%%\n", percent);
    input_config::set("mouse_aim", std::to_string(percent));
}

int stick_aim(int port) {
    return port >= 0 && port < input::kPorts ? g_stick_aim[port].load() : kDefaultStickAim;
}

void set_stick_aim(int port, int percent) {
    percent = std::clamp(percent, kMinStickAim, kMaxStickAim);
    if (port < 0 || port >= input::kPorts || g_stick_aim[port].exchange(percent) == percent) {
        return;
    }
    std::printf("[conker] controller %d: stick aim %d%%\n", port + 1, percent);
    input_config::set(stick_aim_key(port), percent == kDefaultStickAim ? "" : std::to_string(percent));
}

bool inverted(Invert what, int port) {
    return port >= 0 && port < input::kPorts && g_inverted[static_cast<int>(what)][port].load();
}

void set_inverted(Invert what, int port, bool on) {
    const int index = static_cast<int>(what);
    if (port < 0 || port >= input::kPorts || g_inverted[index][port].exchange(on) == on) {
        return;
    }
    std::printf("[conker] controller %d: invert %s %s\n", port + 1, kInvertSettings[index].name, on ? "on" : "off");
    input_config::set(invert_key(index, port), on ? "1" : "");
}

bool invert_mouse_aim() { return g_invert_mouse_aim.load(); }

void set_invert_mouse_aim(bool on) {
    if (g_invert_mouse_aim.exchange(on) == on) {
        return;
    }
    std::printf("[conker] invert mouse aim %s\n", on ? "on" : "off");
    input_config::set("invert_mouse_aim", on ? "1" : "");
}

void read(uint16_t* buttons, float* x, float* y, int index) {
    const Port p = port(index);
    *buttons = p.buttons;
    *x = p.stick_x / 80.0f;
    *y = p.stick_y / 80.0f;
}

bool right_stick(float* x, float* y, int index) {
    const Port p = port(index);
    const bool has = (p.flags & Port::kRightStick) != 0;
    *x = has ? p.right_x / 127.0f : 0.0f;
    *y = has ? p.right_y / 127.0f : 0.0f;
    return has;
}

bool connected(int index) { return (port(index).flags & Port::kConnected) != 0; }

bool has_rumble(int index) { return (port(index).flags & Port::kRumble) != 0; }

bool mouse_captured(int port) {
    if (port < 0 || port >= input::kPorts) {
        return false;
    }
    {
        std::lock_guard lock(g_mutex);
        if (g_started) {
            return g_record.mice[port].captured;
        }
    }
    return port == 0 && !net::active() && input::mouse_captured();
}

void take_mouse(int port, float* dx, float* dy, int* zoom) {
    *dx = 0.0f;
    *dy = 0.0f;
    *zoom = 0;
    if (port < 0 || port >= input::kPorts) {
        return;
    }
    {
        std::lock_guard lock(g_mutex);
        if (g_started) {
            if (!g_mouse_taken[port]) {
                g_mouse_taken[port] = true;
                *dx = g_record.mice[port].dx;
                *dy = g_record.mice[port].dy;
                *zoom = g_record.mice[port].zoom;
            }
            return;
        }
    }
    if (port == 0 && !net::active()) {
        take_live_mouse(0, dx, dy, zoom);
    }
}

}  // namespace conker::frame_input

// CONKER_SNAPSHOT_SAVE=<frame>:<file> writes a snapshot of the game at the start of that frame;
// CONKER_SNAPSHOT_LOAD=<file> puts one in place at the first frame it can (from frame 3), after
// which the run goes on from the snapshot's frame (with CONKER_FRAME_INPUT_REPLAY, the same replay).
void test_snapshot(uint8_t* rdram, recomp_context* ctx) {
    static const char* save_spec = std::getenv("CONKER_SNAPSHOT_SAVE");
    static const char* load_path = std::getenv("CONKER_SNAPSHOT_LOAD");
    static bool loaded = false;
    uint32_t next;
    {
        std::lock_guard lock(g_mutex);
        next = g_record.frame + 1;
    }
    if (save_spec != nullptr) {
        char* end;
        const uint32_t at = static_cast<uint32_t>(std::strtoul(save_spec, &end, 0));
        if (next == at && *end == ':') {
            std::string why;
            const std::vector<uint8_t> data = conker::snapshot::save(rdram, ctx, next, &why);
            std::ofstream(end + 1, std::ios::binary).write(reinterpret_cast<const char*>(data.data()),
                                                             static_cast<std::streamsize>(data.size()));
            std::printf("[conker] snapshot of frame %u: %zu bytes in %s\n", next, data.size(), end + 1);
        }
    }
    if (load_path != nullptr && !loaded && next >= 3) {
        loaded = true;
        std::ifstream file(load_path, std::ios::binary);
        const std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::string why;
        if (conker::snapshot::load(rdram, ctx, data, &why)) {
            std::printf("[conker] snapshot of frame %u put in place at frame %u\n", conker::snapshot::frame_of(data), next);
        } else {
            std::printf("[conker] snapshot not loaded at frame %u: %s\n", next, why.c_str());
        }
    }
}

// CONKER_TEST_EXIT_AT=<frame> (tools/regress.py): the game quits with status 0 once that frame has
// started, after its state dump (CONKER_STATE_DUMP_FRAMES) is written, so a regression case knows the
// run got that far without a crash or a hang.
// Test runs (tools/regress.py), offline only, set up once at the first frame:
// CONKER_TEST_SPEED=<n> (with CONKER_FIXED_STEP=1): the game's time runs n times faster than real
// time, as an online catch-up runs it. The fixed step keeps the logic the same at any speed.
// CONKER_TEST_ASPECT=<w>:<h>: the game's logic (culling, views) works for a picture of that shape, as
// with a window of it, which the null build does not have.
void test_setup() {
    static bool done = false;
    if (done || conker::net::active()) {
        return;
    }
    done = true;
    const char* speed_spec = std::getenv("CONKER_TEST_SPEED");
    const unsigned long speed = speed_spec != nullptr ? std::strtoul(speed_spec, nullptr, 0) : 0;
    if (speed > 1 && speed <= 64 && fixed_on()) {
        ultramodern::set_speed_multiplier(static_cast<uint32_t>(speed));
        std::printf("[conker] test speed x%lu\n", speed);
    }
    const char* aspect_spec = std::getenv("CONKER_TEST_ASPECT");
    float width = 0.0f;
    float height = 0.0f;
    if (aspect_spec != nullptr && std::sscanf(aspect_spec, "%f:%f", &width, &height) == 2 && width > 0.0f &&
        height > 0.0f) {
        conker::display::set_logic_aspect(width / height);
        std::printf("[conker] test aspect %g:%g\n", width, height);
    }
}

// Offline fixed-step story tests only. Trace leaves the input unchanged so an
// existing recording can be indexed without guessing which L presses were skips.
enum class Cutscenes { Off, Trace, Keep, Skip };

Cutscenes test_cutscenes() {
    static const auto mode = [] {
        const char* value = std::getenv("CONKER_TEST_CUTSCENES");
        if (!g_fixed_step_variable || !value) return Cutscenes::Off;
        std::printf("[conker] test cutscenes %s\n", value);
        if (std::strcmp(value, "skip") == 0) return Cutscenes::Skip;
        if (std::strcmp(value, "keep") == 0) return Cutscenes::Keep;
        if (std::strcmp(value, "trace") == 0) return Cutscenes::Trace;
        return Cutscenes::Off;
    }();
    return mode;
}

bool test_story_playing(uint8_t* rdram) {
    const int scene = MEM_W(0, kseg0(0x800BE9F0));
    // Leave the boot logos, menu handler and MULTI alone.
    return scene != 33 && scene != 37 && MEM_BU(0, kseg0(0x800E0B94)) == 0 && MEM_BU(0, kseg0(0x800BE616)) == 0;
}

constexpr uint32_t kCutscenePlaying = 0x800C35EA;
constexpr uint32_t kSkipFade = 0x800C3C88;
constexpr uint32_t kPreviousButtons = 0x800BE700;

// What test_in_cutscene remembers from one frame to the next.
struct CutsceneTrace {
    int last_scene = -1, last_script = -1;
    bool skipped = false, opening = false, between_scenes = false;
} g_cutscene_trace;

bool test_in_cutscene(uint8_t* rdram, uint32_t frame) {
    // Slot zero, sampled before input. A skip counts only if func_1501E1B4 actually
    // starts its fade. A script can lead directly into another without an idle frame.
    const int scene = MEM_W(0, kseg0(0x800BE9F0));
    const int script = test_story_playing(rdram) && MEM_BU(0, kseg0(kCutscenePlaying)) == 1
                           ? MEM_BU(0, kseg0(0x800C35E8)) : -1;
    auto& [last_scene, last_script, skipped, opening, between_scenes] = g_cutscene_trace;
    // New Game has no player control until Hungover. A single idle frame
    // between the throne, pub and walk home is part of the preceding script.
    // Skipping from the throne omits the other loads and their idle frames.
    if (last_scene == 29 && scene == 24 && script == 1) opening = true;
    if (scene != 24 && scene != 29 && scene != 6) opening = false;
    between_scenes = opening && !between_scenes && script < 0 && last_script >= 0 && last_scene == scene;
    if (between_scenes) return true;
    if (last_scene != scene || last_script != script) {
        if (last_script >= 0) {
            std::printf("[conker] test cutscene end at frame %u skipped %d\n", frame, skipped);
        }
        if (script >= 0) {
            std::printf("[conker] test cutscene begin at frame %u scene %d script %d\n", frame, scene, script);
        }
        last_scene = scene;
        last_script = script;
        skipped = false;
    }
    if (script >= 0 && MEM_BU(0, kseg0(kSkipFade)) == 1) skipped = true;
    return script >= 0;
}

// The random seeds to go on from, and the row of test_poses: both wait for test_settled, as the music draws
// random numbers of its own in between, which depend on where in its tune it is. More are drawn between there
// and the characters' turn on one frame in ten, so there is a second seed for test_actors.
std::optional<uint64_t> g_test_seed, g_test_actor_seed;
// Only a test replay has these, so a player's snapshots stay as they are.
const bool g_test_snapshot_fields = [] {
    if (!std::getenv("CONKER_TEST_CUTS")) return false;
    const auto add_seed = [](const char* name, std::optional<uint64_t>& seed) {
        conker::snapshot::add(name, [&seed] {
            const uint64_t words[] = {seed.has_value(), seed.value_or(0)};
            const auto* bytes = reinterpret_cast<const uint8_t*>(words);
            return std::vector<uint8_t>(bytes, bytes + sizeof(words));
        }, [](const std::vector<uint8_t>& bytes) { return bytes.size() == 16; },
        [&seed](const std::vector<uint8_t>& bytes) {
            uint64_t words[2];
            std::memcpy(words, bytes.data(), sizeof(words));
            seed = words[0] ? std::optional(words[1]) : std::nullopt;
            return true;
        });
    };
    add_seed("frame_input.test_seed", g_test_seed);
    add_seed("frame_input.test_actor_seed", g_test_actor_seed);
    conker::snapshot::add("frame_input.cutscene_trace", &g_cutscene_trace, sizeof(g_cutscene_trace));
    return true;
}();

// A file of rows that each start with an input number, read in order. After the replay controls moved the
// run, start_from makes the next row the first one at or after that input.
class ReplayRows {
public:
    explicit ReplayRows(const char* path) : file_(path, std::ios::binary) {}
    bool next(std::string& line) { return static_cast<bool>(std::getline(file_, line)); }
    void start_from(uint32_t input) {
        file_.clear();
        file_.seekg(0);
        std::streamoff at = 0;
        for (std::string line; std::getline(file_, line); at += static_cast<std::streamoff>(line.size()) + 1) {
            if (std::strtoul(line.c_str(), nullptr, 10) >= input) break;
        }
        file_.clear();
        file_.seekg(at);
    }

private:
    std::ifstream file_;
};
uint32_t g_cuts_from = 0, g_teleports_from = 0;  // the input to start_from, once
std::ofstream g_test_poses;
std::string g_test_pose_start, g_test_pose_end;
constexpr uint32_t kRandomSeed = 0x800885B0;  // func_150ADA20's, 64 bits with the high word first
// Frame counts the game keeps for itself. The first goes from 0 to 7 and picks which enemies think on a frame.
constexpr uint32_t kGameCounters[] = {0x800BE90C, 0x80085CD0, 0x800BE9AC, 0x800CC250, 0x800E0A90};
// Each actor's count to its next blink. A blink takes a random number, so when it falls changes every choice after it.
constexpr uint32_t kActorBlink = 0x800CC2D0 + 0x6E, kActorSize = 0x32C, kActors = 26;
constexpr uint32_t kHealth = 0x800CC49A;
// The camera's place, and the controls it eases by: where in Conker's object the pointer to each is, and the words of it.
struct Words { uint32_t pointer, first, last; };
constexpr Words kCameraWords[] = {{0x800CC2D0 + 0x31C, 0x130, 0x154}, {0x800CC2D0 + 0x318, 0x250, 0x3B0}};

// Conker's place, speed, turn and the height a fall counts from, to go on in the middle of a step.
constexpr uint32_t kMotionWords[] = {0x14, 0x18, 0x1C, 0x20, 0x24, 0x28, 0x2C, 0x30, 0x34, 0x3C,
                                     0x40, 0x44, 0x48, 0x4C, 0x50, 0x54, 0x74, 0x78, 0x8C, 0xB4,
                                     0xB8, 0xBC, 0xC0, 0xC4, 0x1CC};
// How far he is through a stride, in the animation that 0x2D0 points to. His height on a slope depends on it.
constexpr uint32_t kAnimation = 0x800CC2D0 + 0x2D0, kStride = 8;
// D_800D2E60: a bit for every B action he has used. The first time he only has the idea (a lightbulb),
// and the chapter select forgets them all.
constexpr uint32_t kKnownActions = 0x800D2E60;
// D_800CC2B8: 0 and 1 by turns. func_1504C8BC compares it with an actor's odd or even number, so each
// half of them thinks on every other frame.
constexpr uint32_t kActorTurn = 0x800CC2B8;
constexpr uint32_t kShortCooldown = 0x80040F84;  // D_80040F84: audio frames before another short one
// The synthesizer (n_syn) and its players. Each player is called again at a sample count of its own, every
// 16 ms at least. An audio frame is not a multiple of that, so whether a line has ended by a given game
// frame depends on where in those 16 ms the player is.
constexpr uint32_t kSynth = 0x8003E640, kSynthSamples = 0x20, kPlayerCall = 0x10;
constexpr size_t kPlayers = 4;

// Calls `each` with the address of every player's next call, or 0 where there is no player.
template <typename Each> void player_calls(uint8_t* rdram, Each each) {
    uint32_t player = static_cast<uint32_t>(MEM_W(0, kseg0(kSynth)));
    for (size_t i = 0; i < kPlayers; ++i) {
        const bool here = player >= 0x80000000 && player < 0x80800000 && player % 4 == 0;
        each(here ? player + kPlayerCall : 0);
        player = here ? static_cast<uint32_t>(MEM_W(0, kseg0(player))) : 0;
    }
}

// The address of a word in one of the game's heap blocks, or 0 when there is no block or it ends before the
// word. What follows a block belongs to someone else: a word written there broke an enemy an hour later.
uint32_t word_in_block(uint8_t* rdram, uint32_t pointer, uint32_t offset) {
    const uint32_t block = static_cast<uint32_t>(MEM_W(0, kseg0(pointer)));
    if ((block & 0xFF800003) != 0x80000000 || block < 0x80000010) return 0;
    const uint32_t size = static_cast<uint32_t>(MEM_W(-4, kseg0(block))) & 0xFFFFFF;  // under its flags
    return offset + 4 <= size && block + offset < 0x80800000 ? block + offset : 0;
}

// Calls `each` with the address of every camera word, or 0 for each one that is not there.
template <typename Each> void camera_words(uint8_t* rdram, Each each) {
    for (const Words& words : kCameraWords) {
        for (uint32_t at = words.first; at < words.last; at += 4) each(word_in_block(rdram, words.pointer, at));
    }
}

float test_float(uint8_t* rdram, uint32_t address) {
    const uint32_t bits = MEM_W(0, kseg0(address));
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// Offline story replays only: the start-menu pauses left out of a recording. A row is the first input
// after a pause, the frames left out before it and the random seed the recording had by then. Only the
// clock and the seed go on, as they did while the game waited: nothing about the story or Conker.
// Where one recording is joined to another, a row can add the game's own frame counts to go on from.
// A word given as "-" stays as the game has it.
void test_cuts(uint8_t* rdram, uint32_t input) {
    static const char* path = std::getenv("CONKER_TEST_CUTS");
    if (!path) return;
    static ReplayRows file(path);
    static uint32_t next = 0, frames = 0;
    if (g_cuts_from) {
        file.start_from(std::exchange(g_cuts_from, 0));
        next = 0;
    }
    static uint64_t seed = 0;
    static std::optional<uint64_t> actor_seed;
    // The game's frame counts, every actor's blink, Conker's health and then the words of camera_words.
    static std::vector<std::optional<uint32_t>> state;
    constexpr size_t kBlinks = std::size(kGameCounters), kHealthWord = kBlinks + kActors, kCamera = kHealthWord + 1;
    if (!next) {
        std::string line;
        if (!file.next(line)) return;
        std::istringstream row(line);
        bool valid = static_cast<bool>(row >> next >> frames >> seed);
        actor_seed.reset();
        if (valid && row.peek() == '/') {
            uint64_t second = 0;
            row.ignore();
            if (row >> second) actor_seed = second;
        }
        state.clear();
        for (std::string word; row >> word;) {
            uint32_t value = 0;
            const char* end = word.data() + word.size();
            const auto read = std::from_chars(word.data(), end, value, state.size() < kCamera ? 10 : 16);
            const bool number = read.ec == std::errc{} && read.ptr == end;
            valid = valid && (number || word == "-");
            state.push_back(number ? std::optional(value) : std::nullopt);
        }
        if (!valid || (!state.empty() && state.size() < kHealthWord) || next < input) {
            std::fprintf(stderr, "[conker] invalid test cut file\n");
            std::_Exit(1);
        }
    }
    if (input != next) return;
    g_test_seed = seed;
    g_test_actor_seed = actor_seed;
    const auto word = [](size_t i) { return i < state.size() ? state[i] : std::nullopt; };
    const auto put = [&](size_t i, uint32_t address) {
        if (word(i) && address) MEM_W(0, kseg0(address)) = static_cast<int32_t>(*word(i));
    };
    for (size_t i = 0; i < kBlinks; ++i) put(i, kGameCounters[i]);
    for (uint32_t i = 0; i < kActors; ++i) {
        if (word(kBlinks + i)) {
            MEM_B(0, kseg0(kActorBlink + i * kActorSize)) = static_cast<int8_t>(*word(kBlinks + i));
        }
    }
    if (word(kHealthWord)) MEM_B(0, kseg0(kHealth)) = static_cast<int8_t>(*word(kHealthWord));
    size_t motion = kCamera;
    camera_words(rdram, [&](uint32_t) { ++motion; });
    const size_t stride = motion + std::size(kMotionWords), sound = stride + 1;
    // Actors wait for each other's lines to end, so the sound goes on from the same point too.
    if (word(sound)) conker::frame_input::set_queued_samples(*word(sound));
    put(sound + 1, kShortCooldown);
    put(sound + 2, kKnownActions);
    put(sound + 3, kKnownActions + 4);
    if (word(sound + 4)) MEM_BU(0, kseg0(kActorTurn)) = static_cast<uint8_t>(*word(sound + 4));
    const uint32_t now = static_cast<uint32_t>(MEM_W(kSynthSamples, kseg0(kSynth)));
    player_calls(rdram, [&, i = sound + 5](uint32_t address) mutable {
        constexpr uint32_t kPeriod = 400;  // samples in 16 ms, and some more
        const std::optional<uint32_t> left = word(i++);
        if (address && left && *left < kPeriod && static_cast<uint32_t>(MEM_W(0, kseg0(address))) - now < kPeriod) {
            MEM_W(0, kseg0(address)) = static_cast<int32_t>(now + *left);
        }
    });
    // His movement corrects a small drift. It never brings him back to a route he has left.
    constexpr float kMotionReach = 80.0F;
    float apart[3] = {};
    for (size_t i = 0; i < std::size(apart); ++i) {
        if (const auto place = word(motion + i)) {
            apart[i] = std::bit_cast<float>(*place) - test_float(rdram, 0x800CC2D0 + kMotionWords[i]);
        }
    }
    if (std::hypot(apart[0], apart[1], apart[2]) < kMotionReach) {
        camera_words(rdram, [&, i = kCamera](uint32_t address) mutable {
            const size_t at = i++;
            const bool pointer = word(at) && (*word(at) & 0xFF800000) == 0x80000000 && *word(at) != 0x80000000;
            if (!pointer) put(at, address);
        });
        for (size_t i = 0; i < std::size(kMotionWords); ++i) put(motion + i, 0x800CC2D0 + kMotionWords[i]);
        // Both have to look like a time: anything else in its place can hang the game.
        const uint32_t stride_at = word_in_block(rdram, kAnimation, kStride);
        const auto animation_time = [](float time) { return time >= 0 && time < 900; };
        if (word(stride) && stride_at && animation_time(std::bit_cast<float>(*word(stride))) &&
            animation_time(test_float(rdram, stride_at))) {
            put(stride, stride_at);
        }
    }
    {
        std::lock_guard lock(g_mutex);
        g_frames_cut += frames;
    }
    std::printf("[conker] test cut: %u frames left out at input %u\n", frames, input);
    next = 0;
}

void write_test_pose() {
    if (!g_test_pose_start.empty()) g_test_poses << g_test_pose_start << g_test_pose_end << '\n' << std::flush;
    g_test_pose_start.clear();
}

// Offline story replays only: writes what test_cuts and test_teleports take for every input, so a
// recording's own positions can be used to shorten or join it. A row is the input, scene, x y z, yaw,
// facing, camera yaw, random seed and the game's frame counts. The scene is -1 where Conker cannot be placed, as in a cutscene.
void test_poses(uint8_t* rdram, uint32_t input) {
    static const char* path = std::getenv("CONKER_TEST_POSES");
    if (!path) return;
    if (!g_test_poses.is_open()) g_test_poses.open(path);
    write_test_pose();  // of a frame that never reached test_actors
    conker::resume::Position at;
    if (!test_story_playing(rdram) || MEM_BU(0, kseg0(kCutscenePlaying)) != 0 ||
        !conker::resume::current_position(rdram, &at) || !at.has_view) {
        at = {};
        at.scene = -1;
    }
    char row[200];
    std::snprintf(row, sizeof(row), "%u %d %.9g %.9g %.9g %.9g %.9g %.9g ", input, at.scene, at.x, at.y, at.z,
                  at.yaw, at.facing, at.camera_yaw);
    g_test_pose_start = row;
    std::ostringstream file;
    for (const uint32_t counter : kGameCounters) file << ' ' << static_cast<uint32_t>(MEM_W(0, kseg0(counter)));
    for (uint32_t i = 0; i < kActors; ++i) {
        file << ' ' << static_cast<unsigned>(MEM_BU(0, kseg0(kActorBlink + i * kActorSize)));
    }
    file << ' ' << static_cast<unsigned>(MEM_BU(0, kseg0(kHealth))) << std::hex;
    camera_words(rdram, [&](uint32_t address) {
        file << ' ' << (address ? static_cast<uint32_t>(MEM_W(0, kseg0(address))) : 0);
    });
    for (const uint32_t offset : kMotionWords) file << ' ' << static_cast<uint32_t>(MEM_W(offset, kseg0(0x800CC2D0)));
    const uint32_t stride_at = word_in_block(rdram, kAnimation, kStride);
    file << ' ' << (stride_at ? static_cast<uint32_t>(MEM_W(0, kseg0(stride_at))) : 0) << ' '
         << conker::frame_input::queued_samples() << ' ' << static_cast<uint32_t>(MEM_W(0, kseg0(kShortCooldown)))
         << ' ' << static_cast<uint32_t>(MEM_W(0, kseg0(kKnownActions))) << ' '
         << static_cast<uint32_t>(MEM_W(4, kseg0(kKnownActions))) << ' '
         << static_cast<uint32_t>(MEM_BU(0, kseg0(kActorTurn)));
    const uint32_t now = static_cast<uint32_t>(MEM_W(kSynthSamples, kseg0(kSynth)));
    player_calls(rdram, [&](uint32_t address) {
        file << ' ' << (address ? static_cast<uint32_t>(MEM_W(0, kseg0(address))) - now : 0xFFFFFFFF);
    });
    g_test_pose_end = file.str();
}

uint64_t random_seed(uint8_t* rdram) {
    return uint64_t{static_cast<uint32_t>(MEM_W(0, kseg0(kRandomSeed)))} << 32 |
           static_cast<uint32_t>(MEM_W(4, kseg0(kRandomSeed)));
}

void set_random_seed(uint8_t* rdram, std::optional<uint64_t>& seed) {
    if (!seed) return;
    MEM_W(0, kseg0(kRandomSeed)) = static_cast<int32_t>(*seed >> 32);
    MEM_W(4, kseg0(kRandomSeed)) = static_cast<int32_t>(*seed);
    seed.reset();
}

// After the music: the first seed of test_cuts and test_poses.
void test_settled(uint8_t* rdram) {
    set_random_seed(rdram, g_test_seed);
    if (!g_test_pose_start.empty()) g_test_pose_start += std::to_string(random_seed(rdram));
}

// Just before the characters and what they fire take their turn: the second. Not reached while a scene loads.
void test_actors(uint8_t* rdram) {
    set_random_seed(rdram, g_test_actor_seed);
    if (!g_test_pose_start.empty()) g_test_pose_start += '/' + std::to_string(random_seed(rdram));
    write_test_pose();
}

// Offline story replays and the split-screen test only, with CONKER_TEST_DEPTH=clear. The camera moves off a
// wall by one line of the last picture's depth, which only a build that draws has. This gives it what
// func_1512B53C does after a camera cut, a line with nothing in it, so a replay goes the same way in every build.
void test_camera_depth(uint8_t* rdram, uint32_t view) {
    static const char* value = std::getenv("CONKER_TEST_DEPTH");
    static const bool clear = value && std::strcmp(value, "clear") == 0 &&
                              (g_fixed_step_variable || conker::split_screen_test::running());
    constexpr uint32_t kDepthLine = 0x8BC, kLinePixels = 0x800BE620;  // D_800BE620: pixels in it
    if (!clear || conker::net::active()) return;
    const uint32_t line = static_cast<uint32_t>(MEM_W(kDepthLine, kseg0(view)));
    const uint32_t pixels = static_cast<uint32_t>(MEM_W(0, kseg0(kLinePixels)));
    if ((line & 0xFF800000) != 0x80000000 || pixels > 1024) return;
    for (uint32_t i = 0; i < pixels; ++i) MEM_H(i * 2, kseg0(line)) = static_cast<int16_t>(0xFFFC);
}

// The first slot with an actor of a model, or 0.
unsigned test_slot(uint8_t* rdram, int model) {
    for (unsigned slot = 1; slot < 26; ++slot) {
        if (MEM_BU(4, kseg0(0x800CC2D0 + slot * 0x32C)) == model) return slot;
    }
    return 0;
}

// Offline story replays only. A row is a gameplay input number, scene and x y z, and optionally the yaw,
// facing and camera yaw to arrive with.
void test_teleports(uint8_t* rdram, uint32_t input) {
    static const char* path = std::getenv("CONKER_TEST_TELEPORTS");
    if (!path) return;
    static ReplayRows file(path);
    static uint32_t next = 0;
    static conker::resume::Position to;
    if (g_teleports_from) {
        file.start_from(std::exchange(g_teleports_from, 0));
        next = 0;
    }
    if (!next) {
        std::string line;
        if (!file.next(line)) return;
        std::istringstream row(line);
        to = {};
        const bool placed = static_cast<bool>(row >> next >> to.scene >> to.x >> to.y >> to.z);
        to.has_view = placed && !(row >> std::ws).eof();
        if (!placed || (to.has_view && !(row >> to.yaw >> to.facing >> to.camera_yaw))) {
            std::fprintf(stderr, "[conker] invalid test teleport file\n");
            std::_Exit(1);
        }
    }
    if (input < next) return;
    if (input != next || !test_story_playing(rdram) || MEM_BU(0, kseg0(kCutscenePlaying)) != 0 ||
        !std::isfinite(to.x) || !std::isfinite(to.y) || !std::isfinite(to.z) || !std::isfinite(to.yaw) ||
        !std::isfinite(to.facing) || !std::isfinite(to.camera_yaw) || !conker::resume::teleport(rdram, to)) {
        std::fprintf(stderr, "[conker] refused test teleport at input %u\n", next);
        std::_Exit(1);
    }
    // The height Conker last stood at, which a fall is measured from. Being placed lower down is not a fall.
    uint32_t height;
    std::memcpy(&height, &to.y, sizeof(height));
    MEM_W(0x1CC, kseg0(0x800CC2D0)) = height;
    // On Frankie, Conker follows him: the ride has to come along, or it pulls him straight back.
    // The link is the slot of what Conker rides, counted from 1.
    const unsigned slot = test_slot(rdram, 12);
    if (slot && MEM_BU(0x65, kseg0(0x800CC2D0)) == slot + 1) {
        const auto frankie = kseg0(0x800CC2D0 + slot * 0x32C);
        const float at[] = {to.x, to.y, to.z};
        for (int i = 0; i < 3; ++i) {
            uint32_t bits;
            std::memcpy(&bits, &at[i], sizeof(bits));
            MEM_W(0x14 + i * 4, frankie) = bits;
        }
    }
    std::printf("[conker] test teleport at input %u, game frame %u\n", next, g_record.frame + 1);
    next = 0;
}

// Each inclusive gameplay interval aims the stick at a world-space landmark.
// Collision, speed, gravity and camera movement remain under game control. With a fifth number a row ends
// as soon as he is that near its landmark, and the next can start right away.
void test_walk(uint8_t* rdram, uint32_t input, Port& pad) {
    static const char* path = std::getenv("CONKER_TEST_WALK");
    if (!path) return;
    static std::ifstream file(path);
    static uint32_t first = 0, last = 0;
    static float x, z, reach = 0;
    // A cutscene can start a few inputs early. Targets it passed over are left out.
    while (input > last) {
        const uint32_t previous = reach > 0 ? 0 : last;  // the one before can be over sooner than its row says
        std::string line;
        if (!std::getline(file, line)) return;
        std::istringstream row(line);
        const bool read = static_cast<bool>(row >> first >> last >> x >> z);
        if (!(row >> reach)) reach = 0;
        if (!read || first <= previous || last < first || !std::isfinite(x) || !std::isfinite(z)) {
            std::fprintf(stderr, "[conker] invalid walking target at input %u\n", input);
            std::_Exit(1);
        }
    }
    if (input < first) return;
    conker::resume::Position player;
    if (!conker::resume::current_position(rdram, &player) || !player.has_view) return;
    const float dx = x - player.x, dz = z - player.z;
    const float distance = std::hypot(dx, dz);
    const float forward = player.camera_yaw * (3.14159265f / 180.0f);
    if (distance < reach) last = input;
    if (std::isfinite(distance) && std::isfinite(forward) && distance > 18) {
        pad.stick_x = std::lround(80.0f * (-dx * std::cos(forward) + dz * std::sin(forward)) / distance);
        pad.stick_y = std::lround(80.0f * (dx * std::sin(forward) + dz * std::cos(forward)) / distance);
    }
}

// The actor of a model nearest a place, or 0. Which slot an actor gets depends on what else has
// happened in the scene, so a game played from the start does not have them where CHAPTERS does.
uint32_t test_actor(uint8_t* rdram, int model, float x, float z, float reach) {
    uint32_t found = 0;
    for (uint32_t slot = 1; slot < 26; ++slot) {
        const uint32_t actor = 0x800CC2D0 + slot * 0x32C;
        if (MEM_BU(4, kseg0(actor)) != model) continue;
        const float distance = std::hypot(test_float(rdram, actor + 0x14) - x, test_float(rdram, actor + 0x1C) - z);
        if (distance < reach) {
            reach = distance;
            found = actor;
        }
    }
    return found;
}

// Aim and fire the slingshot using pad input only. The camera starts at
// different angles depending on how Conker stepped onto the Windy B pad.
void test_beetles(uint8_t* rdram, uint32_t input, Port& pad) {
    static const char* spec = std::getenv("CONKER_TEST_BEETLES_AT");
    static const uint32_t start = spec ? std::strtoul(spec, nullptr, 10) : 0;
    if (!start || input < start || input >= start + 2400) return;
    conker::resume::Position player;
    if (!conker::resume::current_position(rdram, &player) || !player.has_view || player.scene != 6) return;
    // Only steer while holding the slingshot. Model 68 also appears
    // elsewhere in Windy, so target just the four guarding this path.
    const uint32_t block = MEM_W(0, kseg0(0x800CC5EC));
    if (block < 0x80000000 || block >= 0x80800000 - 0x78) return;
    // A beetle that reaches Conker knocks the slingshot out of his hands. Step back on the pad and take it again.
    static uint32_t held = start;
    if (MEM_BU(0x78, kseg0(block)) == 2) {
        held = input;
    } else {
        const float dx = 1060 - player.x, dz = 62 - player.z;
        const float distance = std::hypot(dx, dz), forward = player.camera_yaw * (3.14159265f / 180.0f);
        if (input - held < 60 || distance > 400 || !test_actor(rdram, 68, -400, -600, 1500)) return;
        if (distance > 12) {
            pad.stick_x = std::lround(45.0f * (-dx * std::cos(forward) + dz * std::sin(forward)) / distance);
            pad.stick_y = std::lround(45.0f * (dx * std::sin(forward) + dz * std::cos(forward)) / distance);
        } else {
            pad.stick_x = pad.stick_y = 0;
            if (input % 60 < 4) pad.buttons |= conker::input::kB;
        }
        return;
    }
    static constexpr float yaw[] = {-87, -80, -127, -110};
    static constexpr float pitch[] = {12, 17, 17, 16};
    static constexpr float place[][2] = {{69, 13}, {-1262, 395}, {-363, -1107}, {-1765, -1062}};
    for (int i = 0; i < 4; ++i) {
        if (!test_actor(rdram, 68, place[i][0], place[i][1], 650)) continue;
        // Small differences in footing matter on the long shots. After four misses aim around the target.
        static unsigned attempts[4] = {};
        static constexpr float around[][2] = {{0, 0}, {0, 1.5f}, {0, -1.5f}, {1.5f, 0}, {-1.5f, 0},
                                              {0, 3}, {0, -3}, {1.5f, 2}, {-1.5f, 2}};
        const auto& off = around[attempts[i] < 4 ? 0 : (attempts[i] - 3) % std::size(around)];
        float dx = std::remainder(player.camera_yaw - yaw[i] - off[0], 360.0f);
        float dy = pitch[i] + off[1] - player.camera_pitch;
        if (!std::isfinite(dx) || !std::isfinite(dy)) return;
        // Damp overshoot as the camera coasts after releasing the stick.
        static float prev_yaw = 0, prev_pitch = 0;
        float vx = std::remainder(player.camera_yaw - prev_yaw, 360.0f);
        float vy = player.camera_pitch - prev_pitch;
        prev_yaw = player.camera_yaw;
        prev_pitch = player.camera_pitch;
        auto stick = [](float error) {
            if (std::abs(error) < 0.65f) return 0;
            return int(std::copysign(std::min(75.0f, 12.0f + 4.0f * std::abs(error)), error));
        };
        pad.stick_x = stick(dx + 4 * vx);
        pad.stick_y = stick(dy - 4 * vy);
        static uint32_t shot = 0;
        if (std::abs(dx) < 1.0f && std::abs(dy) < 1.2f && input - shot >= 49) {
            pad.buttons |= conker::input::kZ;
            shot = input;
            ++attempts[i];
            std::printf("[conker] test beetle shot %d at input %u\n", i + 1, input);
        }
        return;
    }
}

// Hold the replay cursor during the three cheese runs. A B press alone is
// not a pickup: follow the same cheese through stun, carry and handoff.
bool test_marvin(uint8_t* rdram, uint32_t input, uint32_t frame, Port& pad) {
    static const char* spec = std::getenv("CONKER_TEST_MARVIN_AT");
    static const uint32_t start = spec ? std::strtoul(spec, nullptr, 10) : 0;
    if (!start || input < start || input >= start + 720) return false;
    const unsigned trip = (input - start) / 240;
    const unsigned phase = (input - start) % 240;
    if (phase > 1) return false;
    static const bool quick = std::getenv("CONKER_TEST_TELEPORTS") != nullptr;
    static unsigned steps = 0, waypoint = 0, last = 0, target = 0;
    static bool stunned = false;
    conker::resume::Position player;
    if (!test_story_playing(rdram) || !conker::resume::current_position(rdram, &player) ||
        player.scene != 12 || !player.has_view || steps > 2400) {
        std::fprintf(stderr, "[conker] test Marvin failed trip %u phase %u waypoint %u frame %u\n",
                     trip + 1, phase, waypoint, frame);
        std::_Exit(1);
    }
    auto coord = [rdram](uint32_t addr) {
        uint32_t bits = MEM_W(0, kseg0(addr));
        float v;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    };
    const float radians = 3.14159265f / 180.0f;
    const float angle = player.camera_yaw * radians;
    auto steer = [&](float x, float z, float stop) {
        float dx = x - player.x, dz = z - player.z;
        float d = std::hypot(dx, dz);
        if (!std::isfinite(d) || !std::isfinite(angle)) std::_Exit(1);
        if (d <= stop) return false;
        pad.stick_x = std::lround(80 * (-dx * std::cos(angle) + dz * std::sin(angle)) / d);
        pad.stick_y = std::lround(80 * (dx * std::sin(angle) + dz * std::cos(angle)) / d);
        return true;
    };
    auto done = [&](const char* action) {
        std::printf("[conker] test Marvin %s trip %u at frame %u after %u inputs\n", action, trip + 1, frame, steps);
        steps = waypoint = last = 0;
        stunned = false;
        return false;
    };
    struct Goal { float x, z; };
    static constexpr Goal out[] = {{160, -2570}, {1640, -2520}, {2300, -2130}, {2680, -1050},
                                   {2690, -180}, {2410, 1660}, {2630, 1750}, {2850, 2170}};
    static constexpr Goal back[] = {{2860, 2180}, {2440, 1510}, {2590, 560}, {2690, -430},
                                    {2190, -1600}, {2050, -2350}, {1150, -2650}, {100, -2600}, {-510, -2430}};
    if (!steps && !phase) {
        target = 0;
        waypoint = quick ? 6 : trip == 0 ? 5 : 0;
    }
    const auto* path = phase ? back : out;
    const unsigned count = phase ? std::size(back) : std::size(out);
    auto actor = [](unsigned slot) { return 0x800CC2D0u + slot * 0x32C; };
    auto anim = [&](unsigned slot) { return MEM_HU(0x84, kseg0(actor(slot))); };
    if (phase && (!target || MEM_BU(4, kseg0(actor(target))) != 32)) {
        std::fprintf(stderr, "[conker] missing carried cheese at frame %u\n", frame);
        std::_Exit(1);
    }
    if (phase && anim(target) == 5) return done("delivered");
    if (phase && anim(target) != 7) {
        std::fprintf(stderr, "[conker] dropped cheese on trip %u at %.0f %.0f frame %u\n", trip + 1, player.x, player.z, frame);
        std::_Exit(1);
    }
    // At takeoff, commit to passing under an approaching box only if
    // already close. Back away from stationary hops and let receding
    // boxes land before following. Re-evaluate after each landing.
    enum class Jump { Ground, Pass, Retreat, Wait };
    struct Box { float y, z; Jump action; };
    static Box boxes[2]{};
    if (phase) {
        for (unsigned i = 0; i < 2; ++i) {
            Box& box = boxes[i];
            float z = coord(actor(13 + i) + 0x1C), y = coord(actor(13 + i) + 0x18);
            float gap = player.z - z;
            if (!steps || y < -200) box.action = Jump::Ground;
            if (steps && y > box.y + 8 && box.action == Jump::Ground) {
                if (z < box.z - 1) box.action = Jump::Wait;
                else if (z > box.z + 1 && gap < 410) box.action = Jump::Pass;
                else box.action = Jump::Retreat;
            }
            box.y = y;
            box.z = z;
            // On the fastest lap, leave room for the second box to
            // clear the bend before stepping onto the narrow edge.
            if (trip == 2 && i == 1 &&
                ((z > -1260 && z < -800 && gap > 0 && player.z < -320 && box.action != Jump::Wait) || (z < -1850 && gap > 0 && gap < 500))) {
                ++steps;
                return true;
            }
            if (gap > 0 && gap < 700 && (box.action == Jump::Retreat || box.action == Jump::Wait)) {
                if (gap < 580 && box.action == Jump::Retreat) steer(player.x, player.z + 400, 0);
                ++steps;
                return true;
            }
        }
    }
    while (waypoint < count) {
        if (steer(path[waypoint].x, path[waypoint].z, 110)) {
            ++steps;
            return true;
        }
        ++waypoint;
    }
    if (phase) {
        steer(-480, -1840, 60);
    } else {
        if (!target || (!stunned && steps - last > 50)) {
            float best = 10000;
            for (unsigned j = 4; j <= 11; ++j) {
                if (MEM_BU(4, kseg0(actor(j))) != 32) continue;
                const float d = std::hypot(coord(actor(j) + 0x14) - player.x, coord(actor(j) + 0x1C) - player.z);
                if (d < best) { best = d; target = j; }
            }
        }
        if (!target) {
            std::fprintf(stderr, "[conker] no cheese at frame %u\n", frame);
            std::_Exit(1);
        }
        const float x = coord(actor(target) + 0x14), z = coord(actor(target) + 0x1C);
        const float dx = x - player.x, dz = z - player.z, d = std::hypot(dx, dz);
        if (last && anim(target) == 4) stunned = true;
        if (stunned && anim(target) == 7 && d < 150) return done("carried");
        steer(x, z, 25);
        const float facing = player.facing * radians;
        if ((!last || steps - last > 62) && d < 160 &&
            dx * std::sin(facing) + dz * std::cos(facing) > 0.5f * d) {
            pad.buttons |= conker::input::kB;
            last = steps;
            stunned = false;
        }
    }
    ++steps;
    return true;
}

// Lure Frankie into the moving hay and jump as he lunges.
bool test_pitchfork(uint8_t* rdram, uint32_t input, uint32_t frame, Port& pad) {
    static const char* spec = std::getenv("CONKER_TEST_PITCHFORK_AT");
    static const uint32_t start = spec ? std::strtoul(spec, nullptr, 10) : 0;
    if (!start || input != start) return false;
    static unsigned steps = 0, last = 0, previous = 8, jumps = 0;
    conker::resume::Position player;
    if (!test_story_playing(rdram) || !conker::resume::current_position(rdram, &player) ||
        player.scene != 1 || !player.has_view || steps > 3500) {
        std::fprintf(stderr, "[conker] test pitchfork failed at frame %u, %u hay left\n", frame, previous);
        std::_Exit(1);
    }
    auto actor = [](unsigned slot) { return 0x800CC2D0u + slot * 0x32C; };
    auto coord = [rdram](uint32_t addr) {
        uint32_t bits = MEM_W(0, kseg0(addr));
        float v;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    };
    float x = 0, z = -1000, best = 10000;
    unsigned left = 0;
    for (unsigned j = 3; j <= 10; ++j) {
        if (MEM_BU(4, kseg0(actor(j))) != 13) continue;
        ++left;
        float hx = coord(actor(j) + 20), hz = coord(actor(j) + 28);
        float distance = std::hypot(hx - player.x, hz - player.z);
        if (distance < best) { best = distance; x = hx; z = hz; }
    }
    if ((!steps && left != 8) || (left && MEM_BU(4, kseg0(actor(11))) != 12)) {
        std::fprintf(stderr, "[conker] missing pitchfork actors at frame %u\n", frame);
        std::_Exit(1);
    }
    if (left != previous) {
        std::printf("[conker] test pitchfork %u hay at frame %u\n", left, frame);
        previous = left;
    }
    if (!left && MEM_BU(4, kseg0(actor(11))) != 12) {
        std::printf("[conker] test pitchfork cleared at frame %u after %u inputs and %u jumps\n", frame, steps, jumps);
        return false;
    }
    ++steps;
    const float dx = x - player.x, dz = z - player.z, d = std::hypot(dx, dz);
    const float angle = player.camera_yaw * (3.14159265f / 180.0f);
    if (d > 35 && std::isfinite(d) && std::isfinite(angle)) {
        pad.stick_x = std::lround(80 * (-dx * std::cos(angle) + dz * std::sin(angle)) / d);
        pad.stick_y = std::lround(80 * (dx * std::sin(angle) + dz * std::cos(angle)) / d);
    }
    // Animation 1 is the thrust. Hold A through the jump, then release
    // it between attacks so the next thrust gets a fresh button edge.
    const int anim = MEM_HU(0x84, kseg0(actor(11)));
    if (anim == 1 && (!last || steps - last > 48)) {
        last = steps;
        ++jumps;
    }
    if (last && steps - last < 18) pad.buttons |= conker::input::kA;
    return true;
}

// Barry + Co. The beam approach and intro change when each bat dives.
// Time the flame attack from the bat's animation, then aim at Frankie's rope.
void test_barry(uint8_t* rdram, uint32_t input, Port& pad) {
    static const char* spec = std::getenv("CONKER_TEST_BARRY_AT");
    static const uint32_t start = spec ? std::strtoul(spec, nullptr, 10) : 0;
    if (!start || input > start + 640) return;
    conker::resume::Position player;
    if (!conker::resume::current_position(rdram, &player) || player.scene != 1) return;
    auto actor = [](unsigned slot) { return kseg0(0x800CC2D0u + slot * 0x32C); };
    if (input < start) {
        static uint32_t dive[3] = {};
        for (unsigned i = 0; i < 3; ++i) {
            const auto bat = actor(8 + i);
            if (MEM_BU(4, bat) != 80 || MEM_HU(0x84, bat) != 1) continue;
            if (!dive[i]) dive[i] = input;
            if (input - dive[i] >= 21 && input - dive[i] < 25) {
                pad.buttons |= conker::input::kB;
                if (input == dive[i] + 21)
                    std::printf("[conker] test Barry bat %u at input %u\n", 8 + i, input);
            }
        }
        return;
    }
    if (input < start + 60 || !player.has_view || MEM_BU(4, actor(3)) != 55) return;
    const uint32_t block = MEM_W(0, kseg0(0x800CC5EC));
    if (block < 0x80000000 || block >= 0x80800000 - 0x78 || MEM_BU(0x78, kseg0(block)) != 10) return;

    // Account for different landing positions and damp the camera's momentum.
    const float x = 1150 - player.x, z = -2301 - player.z;
    const float yaw = std::atan2(x, z) * 57.29578f;
    const float pitch = std::atan2(338.f, std::hypot(x, z)) * 57.29578f;
    const float dx = std::remainder(player.camera_yaw - yaw, 360.f);
    const float dy = pitch - player.camera_pitch;
    if (!std::isfinite(dx) || !std::isfinite(dy)) return;
    static float prev_yaw = 0, prev_pitch = 0;
    auto stick = [](float error) {
        if (std::abs(error) < 0.5f) return 0;
        return int(std::copysign(std::min(75.f, 12.f + 4 * std::abs(error)), error));
    };
    pad.stick_x = stick(dx + 4 * std::remainder(player.camera_yaw - prev_yaw, 360.f));
    pad.stick_y = -stick(dy - 4 * (player.camera_pitch - prev_pitch));
    prev_yaw = player.camera_yaw;
    prev_pitch = player.camera_pitch;
    static uint32_t last = 0;
    if (std::abs(dx) < 1 && std::abs(dy) < 1 && input > start + 160 && input - last >= 75) {
        last = input;
        std::printf("[conker] test Barry shot at input %u\n", input);
    }
    if (last && input - last < 5) pad.buttons |= conker::input::kZ;
}

// Buff You. Hold the replay cursor until the barn floor gives way.
// Conker's actor link is one-based. Losing it means we must mount again.
bool test_buff(uint8_t* rdram, uint32_t input, uint32_t frame, Port& pad) {
    static const char* spec = std::getenv("CONKER_TEST_BUFF_AT");
    static const uint32_t start = spec ? std::strtoul(spec, nullptr, 10) : 0;
    if (!start || input != start) return false;
    static unsigned steps = 0, jump = 0, attack = 0, strikes = 0;
    const int scene = MEM_W(0, kseg0(0x800BE9F0));
    if (scene == 16) {
        std::printf("[conker] test Buff You reached Haybot at frame %u after %u inputs and %u mounted attacks\n",
                    frame, steps, strikes);
        return false;
    }
    auto actor = [](unsigned slot) { return kseg0(0x800CC2D0u + slot * 0x32C); };
    const unsigned buff = test_slot(rdram, 69), frankie = test_slot(rdram, 12);
    if (scene != 1 || !test_story_playing(rdram) || steps >= 3600 || !buff || !frankie) {
        std::fprintf(stderr, "[conker] test Buff You failed at frame %u after %u inputs\n", frame, steps);
        std::_Exit(1);
    }
    ++steps;
    conker::resume::Position player;
    if (!conker::resume::current_position(rdram, &player) || !player.has_view) return true;
    const bool riding = MEM_BU(0x65, actor(0)) == frankie + 1;  // the slot he is linked to, counted from 1
    const auto target = actor(riding ? buff : frankie);
    auto coord = [&](int offset) {
        uint32_t bits = MEM_W(offset, target);
        float v;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    };
    const float dx = coord(0x14) - player.x, dz = coord(0x1C) - player.z;
    const float d = std::hypot(dx, dz);
    const float angle = player.camera_yaw * (3.14159265f / 180.0f);
    if (d > (riding ? 50 : 40) && std::isfinite(d) && std::isfinite(angle)) {
        pad.stick_x = std::lround(80 * (-dx * std::cos(angle) + dz * std::sin(angle)) / d);
        pad.stick_y = std::lround(80 * (dx * std::sin(angle) + dz * std::cos(angle)) / d);
    }
    if (riding) {
        if (d < 350 && (!attack || steps - attack >= 12)) {
            attack = steps;
            ++strikes;
        }
        if (attack && steps - attack < 4) pad.buttons |= conker::input::kB;
    } else {
        if (d < 150 && (!jump || steps - jump >= 38)) jump = steps;
        if (jump && steps - jump < 5) pad.buttons |= conker::input::kA;
    }
    return true;
}

// Ride Frankie to each pipe, circle during the missile volleys and jump
// at the exposed button as Haybot retreats. Only gameplay consumes steps.
bool test_haybot(uint8_t* rdram, uint32_t input, uint32_t frame, Port& pad) {
    // The input to take over at, and the phases of the fight to play when that is not all three.
    static const char* spec = std::getenv("CONKER_TEST_HAYBOT_AT");
    static unsigned start = 0, phase = 0, end = 3;
    static const bool set = spec && std::sscanf(spec, "%u,%u,%u", &start, &phase, &end) >= 1;
    if (!set || !start || input != start) return false;
    static unsigned steps = 0, last = 0, jump = 0, hit = 0, retreat = 0;
    // Each successful strike interrupts gameplay for a pair of scripts.
    // The runner verifies their identities, order and the victory event.
    if (last && frame > last + 1) ++phase;
    last = frame;
    if (phase >= end) {
        std::printf("[conker] test Haybot finished after %u inputs\n", steps);
        return false;
    }
    auto actor = [](unsigned slot) { return kseg0(0x800CC2D0u + slot * 0x32C); };
    const unsigned haybot = test_slot(rdram, 75), frankie = test_slot(rdram, 12);
    if (steps >= 4800 || !test_story_playing(rdram) || MEM_W(0, kseg0(0x800BE9F0)) != 16 || !haybot || !frankie) {
        std::fprintf(stderr, "[conker] test Haybot failed in phase %u at frame %u\n", phase, frame);
        std::_Exit(1);
    }
    ++steps;
    conker::resume::Position player;
    if (!conker::resume::current_position(rdram, &player) || !player.has_view) return true;
    auto coord = [&](unsigned slot, int offset) {
        uint32_t bits = MEM_W(offset, actor(slot));
        float v;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    };
    const bool riding = MEM_BU(0x65, actor(0)) == frankie + 1;
    const int anim = MEM_HU(0x84, actor(haybot));
    constexpr float goal[][2] = {{1392, 1698}, {-2240, 340}, {798, -2044}};
    float x = goal[phase][0], z = goal[phase][1];
    // On the last pipe, wait for the robot to turn before closing in.
    retreat = anim == 8 ? retreat + 1 : 0;
    const bool chase = anim == 15 || (anim == 8 && (phase != 2 || retreat > 86));
    if (!riding) {
        x = coord(frankie, 20);
        z = coord(frankie, 28);
    } else if (chase) {
        x = coord(haybot, 20);
        z = coord(haybot, 28);
    } else if (anim == 5 || anim == 17 || anim == 9) {
        x = player.x - player.z * 0.3f;
        z = player.z + player.x * 0.3f;
    }
    const float dx = x - player.x, dz = z - player.z, d = std::hypot(dx, dz);
    const float angle = player.camera_yaw * (3.14159265f / 180.0f);
    if (d > (riding && chase ? 285 : 35) && std::isfinite(d) && std::isfinite(angle)) {
        pad.stick_x = std::lround(80 * (-dx * std::cos(angle) + dz * std::sin(angle)) / d);
        pad.stick_y = std::lround(80 * (dx * std::sin(angle) + dz * std::cos(angle)) / d);
    }
    if (!riding && d < 150 && (!jump || steps - jump > 38)) jump = steps;
    if (riding && chase && d < 440 && (!hit || steps - hit > 46)) hit = steps;
    if ((!riding && jump && steps - jump < 5) || (riding && hit && steps - hit < 10))
        pad.buttons |= conker::input::kA;
    if (riding && hit && steps - hit >= 9 && steps - hit < 22 && steps % 4 < 2)
        pad.buttons |= conker::input::kB;
    return true;
}

// Frying Tonight has two slingshot pads. Aim from each pad until its
// wires spark (animation 2), then move on without firing at empty slots.
void test_wires(uint8_t* rdram, uint32_t input, Port& pad) {
    static const char* spec = std::getenv("CONKER_TEST_WIRES_AT");
    if (!spec) return;
    static unsigned first = 0, second = 0, shot = 0;
    if (!first && std::sscanf(spec, "%u,%u", &first, &second) != 2) {
        std::fprintf(stderr, "[conker] invalid wire input times\n");
        std::_Exit(1);
    }
    if (input < first) return;
    const bool upper = input >= second;
    const unsigned elapsed = input - (upper ? second : first);
    if (elapsed < 50 || elapsed > (upper ? 530 : 1120)) return;
    conker::resume::Position player;
    if (!conker::resume::current_position(rdram, &player) || player.scene != 16 || !player.has_view) return;
    const uint32_t block = MEM_W(0, kseg0(0x800CC5EC));
    if (block < 0x80000000 || block >= 0x80800000 - 0x78 || MEM_BU(0x78, kseg0(block)) != 10) return;

    constexpr int slots[] = {3, 1, 6, 2, 4, 5};
    constexpr float yaw[] = {160, 245, 119, 338, 66, -21};
    constexpr float pitch[] = {35, -25, 29, 29, 0, 4};
    static unsigned attempts[6] = {};
    if (shot && input - shot < 5) pad.buttons |= conker::input::kZ;
    for (int i = upper ? 4 : 0; i < (upper ? 6 : 4); ++i) {
        const auto actor = kseg0(0x800CC2D0 + slots[i] * 0x32C);
        if (MEM_BU(4, actor) != 148 || MEM_HU(0x84, actor) == 2) continue;
        // Small differences in footing affect elevation on the two long shots.
        float target = pitch[i];
        if (i == 2) target += attempts[i] % 3;
        if (i == 3) target += float((attempts[i] + 1) % 5) * 1.7f - 2;
        const float dx = std::remainder(player.camera_yaw - yaw[i], 360.f);
        const float dy = target - player.camera_pitch;
        if (!std::isfinite(dx) || !std::isfinite(dy)) return;
        static float prev_yaw = 0, prev_pitch = 0;
        auto stick = [](float error) {
            if (std::abs(error) < 0.5f) return 0;
            return int(std::copysign(std::min(75.f, 12.f + 4 * std::abs(error)), error));
        };
        pad.stick_x = stick(dx + 4 * std::remainder(player.camera_yaw - prev_yaw, 360.f));
        pad.stick_y = -stick(dy - 4 * (player.camera_pitch - prev_pitch));
        prev_yaw = player.camera_yaw;
        prev_pitch = player.camera_pitch;
        if (std::abs(dx) < 1 && std::abs(dy) < 1 && input - shot >= 82) {
            pad.buttons |= conker::input::kZ;
            shot = input;
            ++attempts[i];
            std::printf("[conker] test wire shot at slot %d at input %u\n", slots[i], input);
        }
        return;
    }
}

// A moving key can take a different path across runs. Hold one replay input
// while we steer on the real pad, hit the key with B and take it to the door.
// Never write the key, player, event flags or door state.
bool test_key(uint8_t* rdram, uint32_t input, uint32_t frame, Port& pad) {
    static const char* spec = std::getenv("CONKER_TEST_KEY_AT");
    static const uint32_t start = spec ? std::strtoul(spec, nullptr, 10) : 0;
    if (!start || input != start) return false;
    static uint32_t steps = 0, last_swing = 0;
    static bool hit = false, carried = false;
    static constexpr uint32_t key = 0x800CC2D0 + 0x32C;
    const int scene = MEM_W(0, kseg0(0x800BE9F0));
    if (scene == 41 && carried) {
        std::printf("[conker] test key returned at frame %u after %u inputs\n", frame, steps);
        return false;
    }
    if (scene != 46 || !test_story_playing(rdram) || ++steps > 900) {
        std::fprintf(stderr, "[conker] test key failed: %s, scene %d at frame %u\n",
                     carried ? "no exit" : hit ? "no pickup" : "no pan hit", scene, frame);
        std::_Exit(1);
    }
    conker::resume::Position player;
    if (!conker::resume::current_position(rdram, &player) || !player.has_view) return true;
    float x = 840, z = 840;  // Once carrying the key, walk through the door.
    if (!carried) {
        if (MEM_BU(4, kseg0(key)) != 140) {
            std::fprintf(stderr, "[conker] test key failed: actor 1 missing at frame %u\n", frame);
            std::_Exit(1);
        }
        auto coord = [rdram](uint32_t addr) {
            uint32_t bits = MEM_W(0, kseg0(addr));
            float v;
            std::memcpy(&v, &bits, sizeof(v));
            return v;
        };
        x = coord(key + 0x14);
        z = coord(key + 0x1C);
        const float height = coord(key + 0x18);
        const int link = MEM_BU(0x65, kseg0(key));
        if (!hit && last_swing && steps - last_swing < 40 && height > 50 && !link) {
            hit = true;
            std::printf("[conker] test key hit at frame %u height %.1f\n", frame, height);
        }
        if (hit && link == 1) {
            carried = true;
            std::printf("[conker] test key picked up at frame %u\n", frame);
            return true;
        }
    }
    const float dx = x - player.x, dz = z - player.z;
    const float distance = std::hypot(dx, dz);
    const float radians = 3.14159265f / 180.0f;
    const float forward = player.camera_yaw * radians;
    const float facing = player.facing * radians;
    if (!std::isfinite(distance) || !std::isfinite(forward) || !std::isfinite(facing)) {
        std::fprintf(stderr, "[conker] test key failed: invalid position at frame %u\n", frame);
        std::_Exit(1);
    }
    // Project the target onto the camera's right and forward directions.
    if (distance > 1.0f) {
        pad.stick_x = std::lround(80.0f * (-dx * std::cos(forward) + dz * std::sin(forward)) / distance);
        pad.stick_y = std::lround(80.0f * (dx * std::sin(forward) + dz * std::cos(forward)) / distance);
    }
    // Allow the swing to finish. A stunned key needs time to land before
    // pickup. If it gets away, approach again and take another swing.
    if (!carried && steps - last_swing > (hit ? 115u : 38u) && distance < 185 &&
        dx * std::sin(facing) + dz * std::cos(facing) > 0.62f * distance) {
        pad.buttons |= conker::input::kB;
        last_swing = steps;
        std::printf("[conker] test key swing at frame %u distance %.1f\n", frame, distance);
    }
    return true;
}

void test_exit_at(uint32_t frame, uint32_t input) {
    test_setup();
    static const char* spec = std::getenv("CONKER_TEST_EXIT_AT");
    if (spec == nullptr || input < std::strtoul(spec, nullptr, 0)) {
        return;
    }
    std::printf("[conker] test exit at frame %u\n", frame);
    std::fflush(stdout);
    std::fflush(stderr);
    std::_Exit(0);
}

// CONKER_SNAPSHOT_SELFTEST=<frame>: snapshot::self_test at that frame (tampered snapshots refused).
// CONKER_RUNTIME_SELFTEST=<frame>:queue|thread: at that frame, a message queue in scratch RDRAM is given
// out-of-range indices, or a thread record of this run's is copied elsewhere and put on it, and a message
// is sent: the runtime must stop the game rather than write through them.
// CONKER_RUNTIME_SELFTEST=<frame>:wrap: stores the way recompiled code makes them, through addresses that
// would once have landed outside the 4 GiB: each must wrap into game memory (RDRAM_OFFSET in recomp.h).
// CONKER_RUNTIME_SELFTEST=<frame>:guard_high|guard_low: a native store just past either end of the 4 GiB,
// which the guard pages must stop.
// CONKER_RUNTIME_SELFTEST=<frame>:pi|pi_size: a ROM read outside the cartridge: the runtime must stop the
// game.
// CONKER_RUNTIME_SELFTEST=<frame>:ai: an audio buffer of a gigabyte: the runtime must stop the game.
void test_runtime_checks(uint8_t* rdram, recomp_context* ctx, uint32_t frame) {
    static const char* snapshot_spec = std::getenv("CONKER_SNAPSHOT_SELFTEST");
    if (snapshot_spec != nullptr && std::strtoul(snapshot_spec, nullptr, 0) == frame) {
        for (const std::string& line : conker::snapshot::self_test(rdram, ctx, frame)) {
            std::printf("[conker] snapshot self-test: %s\n", line.c_str());
        }
        std::fflush(stdout);
    }
    static const char* runtime_spec = std::getenv("CONKER_RUNTIME_SELFTEST");
    if (runtime_spec == nullptr) {
        return;
    }
    char* end;
    if (std::strtoul(runtime_spec, &end, 0) != frame || *end != ':') {
        return;
    }
    const std::string kind = end + 1;
    if (kind == "wrap") {
        // Pointers the host could have left in game memory, or a mod's code could make: 0x7FFFFFF0
        // plus 0x10 once landed just past the 4 GiB, and a register holding a 64-bit value far past
        // it. Each must land in game memory at the address's low 32 bits: 0x80000000 and 0x80000010,
        // rdram's first bytes. The words there are put back afterwards.
        struct Store {
            uint64_t pointer;
            int16_t offset;
            uint32_t lands_at;  // offset in rdram
        };
        const Store stores[] = {
            {0x000000007FFFFFF0ull, 0x10, 0x00},
            {0x0000000180000000ull, 0x10, 0x10},
        };
        bool passed = true;
        for (const Store& store : stores) {
            int32_t* const expected = reinterpret_cast<int32_t*>(rdram + store.lands_at);
            const int32_t kept = *expected;
            volatile int32_t* const target = &MEM_W(store.offset, static_cast<gpr>(store.pointer));
            *target = 0x51F7E57;
            const bool wrapped = const_cast<int32_t*>(target) == expected && *expected == 0x51F7E57;
            *expected = kept;
            std::printf("[conker] runtime self-test (wrap): store through 0x%016llX%+d %s rdram + 0x%X\n",
                        static_cast<unsigned long long>(store.pointer), store.offset,
                        wrapped ? "landed at" : "did not land at", store.lands_at);
            passed = passed && wrapped;
        }
        std::printf("[conker] runtime self-test (wrap): %s\n", passed ? "PASS" : "FAIL");
        std::fflush(stdout);
        return;
    }
    if (kind == "guard_high" || kind == "guard_low") {
        // A store as native code (the renderer, the runtime) makes one, from rdram and an offset it
        // took from game memory: 16 bytes past the 4 GiB, or 16 before it. The guard must stop it:
        // the crash handler names it and the process exits.
        const bool high = kind == "guard_high";
        volatile int32_t* const target =
            reinterpret_cast<volatile int32_t*>(high ? rdram + recomp::allocation_size + 0x10 : rdram - 0x10);
        std::printf("[conker] runtime self-test (%s): storing at rdram %s 0x10; the guard must stop it\n", kind.c_str(),
                    high ? "+ 4 GiB +" : "-");
        std::fflush(stdout);
        *target = 0x51F7E57;
        std::printf("[conker] runtime self-test (%s): FAIL, the store went through\n", kind.c_str());
        std::fflush(stdout);
        return;
    }
    if (kind == "pi" || kind == "pi_size") {
        // A ROM read past the end of the cartridge, or one from inside it that is too long:
        // the runtime must stop before copying anything.
        std::printf("[conker] runtime self-test (%s): the runtime must stop the game now\n", kind.c_str());
        std::fflush(stdout);
        const gpr scratch = static_cast<gpr>(static_cast<int64_t>(static_cast<int32_t>(0x80600000u)));
        const uint32_t rom_end = 0x10000000u + static_cast<uint32_t>(recomp::get_rom().size());
        recomp::do_rom_read(rdram, scratch, kind == "pi" ? rom_end + 0x100000u : rom_end - 0x100u, kind == "pi" ? 0x100 : 0x10000);
        std::printf("[conker] runtime self-test (%s): FAIL, the game went on\n", kind.c_str());
        std::fflush(stdout);
        return;
    }
    if (kind == "ai") {
        // An audio buffer of a gigabyte: the runtime must stop before copying or queueing it.
        std::printf("[conker] runtime self-test (ai): the runtime must stop the game now\n");
        std::fflush(stdout);
        ultramodern::queue_audio_buffer(rdram, static_cast<int32_t>(0x80600000u), 0x40000000u);
        std::printf("[conker] runtime self-test (ai): FAIL, the game went on\n");
        std::fflush(stdout);
        return;
    }
    constexpr uint32_t kQueue = 0x807FC800;   // free scratch RDRAM above the game's 4 MiB
    constexpr uint32_t kBuffer = 0x807FC840;
    constexpr uint32_t kStray = 0x807FC900;
    const int32_t queue = static_cast<int32_t>(kQueue);
    osCreateMesgQueue(rdram, queue, static_cast<int32_t>(kBuffer), 4);
    OSMesgQueue* mq = TO_PTR(OSMesgQueue, queue);
    const std::string what = end + 1;
    if (what == "queue") {
        mq->msgCount = 0x7FFFFFFF;
        mq->first = 0x40000000;
    } else if (what == "thread") {
        OSThread* stray = TO_PTR(OSThread, static_cast<int32_t>(kStray));
        std::memcpy(stray, TO_PTR(OSThread, ultramodern::this_thread()), sizeof(OSThread));
        stray->next = NULLPTR;
        stray->priority = 0x7FFFFFFF;
        stray->state = 3;  // BLOCKED
        mq->blocked_on_recv = static_cast<int32_t>(kStray);
    } else {
        return;
    }
    std::printf("[conker] runtime self-test (%s): sending a message; the runtime must stop the game now\n", what.c_str());
    std::fflush(stdout);
    osSendMesg(rdram, queue, 0, 0);
    std::printf("[conker] runtime self-test (%s): FAIL, the game went on\n", what.c_str());
    std::fflush(stdout);
}

// At the start of func_1501905C, once a game frame before func_1501BBB8 reads the pads: the frame's
// record.
extern "C" void conker_frame_input_settled(uint8_t* rdram) { test_settled(rdram); }
extern "C" void conker_frame_input_actors(uint8_t* rdram) { test_actors(rdram); }
extern "C" void conker_frame_input_camera_depth(uint8_t* rdram, uint32_t view) { test_camera_depth(rdram, view); }

extern "C" void conker_frame_input_begin(uint8_t* rdram, recomp_context* ctx) {
    if (!t_game_thread) {
        t_game_thread = true;
        if (fixed_on()) {
            recomp_get_count_override = frame_count;
        }
        // Online, the host's settings, applied where a replay applies its own.
        if (conker::net::active() && conker::net::local_port() != 0) {
            conker::display::keep_saved_picture();  // the host's WIDESCREEN and SHARP are for the session
            conker::frame_input::apply_settings(conker::net::host_settings(), "net: the host's setting");
        }
    }
    conker::net::frame_start(rdram);  // a session started in place turns the fixed step on here
    conker::mp_characters::frame(rdram);
    conker::more_bots::frame(rdram);
    g_count_calls = 0;
    // The frame before's depth: func_1512B1B8, for one, scans it around the camera during the logic.
    if (fixed_on()) {
        wait_for_gfx(rdram);
    }
    conker::my_view::frame(rdram, ctx);  // before the audio frame, which plays what it posts
    conker::frame_input::make_audio_frame(rdram, ctx);
    test_snapshot(rdram, ctx);
    // The recorded clock is the replay's only here: the other modes count inputs apart from the frames.
    if (conker::replay_controls::enabled() && test_cutscenes() == Cutscenes::Trace && !replay().empty()) {
        const auto next_frame = [] {
            std::lock_guard lock(g_mutex);
            return g_record.frame + 1;
        };
        if (conker::replay_controls::frame(rdram, ctx, next_frame(), static_cast<uint32_t>(replay().size()))) {
            g_cuts_from = g_teleports_from = next_frame();
            g_test_pose_start.clear();
        }
    }
    {
        uint32_t next;
        {
            std::lock_guard lock(g_mutex);
            next = g_record.frame + 1;
        }
        test_runtime_checks(rdram, ctx, next);
    }
    // Into or out of a session started in place: the frame's graphics and audio are done here, so
    // this machine's own game can be kept or put back.
    conker::net::before_input(rdram, ctx);
    Record record = sample_live();
    conker::latency::input_sampled();
    int zoom = 0;
    take_live_mouse(conker::net::active() ? conker::net::local_port() : 0, &record.mice[0].dx, &record.mice[0].dy, &zoom);
    record.mice[0].zoom = static_cast<int8_t>(zoom < -127 ? -127 : zoom > 127 ? 127 : zoom);
    uint32_t frame;
    {
        std::lock_guard lock(g_mutex);
        frame = g_record.frame + 1;
    }
    // Online: this machine's input goes out for a later frame, and every port's for this one comes in.
    if (conker::net::active()) {
#if CONKER_SCRIPTED_INPUT && !defined(CONKER_RENDERER_RT64)
        // Feed port one before the delay and merge, just like a local controller.
        const auto& local = replay<true>();
        if (frame > 0 && frame <= local.size()) {
            record.ports[0] = local[frame - 1].ports[0];
            record.mice[0] = local[frame - 1].mice[0];
        }
#endif
        record.frame = frame;
        conker::net::frame(rdram, &record);
        frame = record.frame;  // a rejoining guest's game may have gone on to the host's snapshot
    }
    // Never a replay online, whenever the session began: the record sent above was the live one, and
    // this one is the session's.
    static const std::vector<Record> kNoReplay;
    const bool online = conker::net::active();
    const std::vector<Record>& replayed = online ? kNoReplay : replay();
    const Cutscenes mode = online ? Cutscenes::Off : test_cutscenes();
    const bool active = mode != Cutscenes::Off && test_in_cutscene(rdram, frame);
    const bool adjust = mode == Cutscenes::Keep || mode == Cutscenes::Skip;
    const bool waiting = active && adjust;
    uint32_t input = frame;
    // A continuation records the original inputs and then the live pad in
    // one timeline. Only exact offline playback can hand over to the player.
    static const bool continue_live = std::getenv("CONKER_TEST_CONTINUE") != nullptr &&
                                      std::getenv("CONKER_FRAME_INPUT_LOG") != nullptr;
    const bool live = continue_live && mode == Cutscenes::Trace && frame > replayed.size();
    if (live && !replayed.empty() && frame == replayed.size() + 1) {
        std::printf("[conker] live input at frame %u\n", frame);
    }
    if (!replayed.empty() && !live) {
        // Retimed logs contain gameplay inputs only. Keep the same pad connected
        // while the game runs the script and any skip fade on its own clock.
        static uint32_t gameplay = 0;
        if (adjust) {
            if (!waiting) ++gameplay;
            input = gameplay;
            if (!waiting) test_teleports(rdram, input);
        }
        const bool available = input > 0 && input <= replayed.size();
        if (!waiting && available) {
            record = replayed[input - 1];
            // Recorded skips keep the original frame clock. Allow route files
            // on that clock too, without steering cutscenes or live recordings.
            if (mode == Cutscenes::Trace && !continue_live) {
                test_poses(rdram, input);
                test_cuts(rdram, input);
            }
            if (mode == Cutscenes::Trace && !active && !continue_live) {
                test_teleports(rdram, input);
                test_walk(rdram, input, record.ports[0]);
            }
            if (adjust) {
                if (test_key(rdram, input, frame, record.ports[0]) ||
                    test_marvin(rdram, input, frame, record.ports[0]) ||
                    test_pitchfork(rdram, input, frame, record.ports[0]) ||
                    test_buff(rdram, input, frame, record.ports[0]) ||
                    test_haybot(rdram, input, frame, record.ports[0])) --gameplay;
                else {
                    test_walk(rdram, input, record.ports[0]);
                    test_beetles(rdram, input, record.ports[0]);
                    test_barry(rdram, input, record.ports[0]);
                    test_wires(rdram, input, record.ports[0]);
                }
            }
        } else {
            record = Record{};
            // Past the end of a replay all ports stay connected as they were.
            const auto& last = available ? replayed[input - 1] : replayed.back();
            for (int i = 0; i < conker::input::kPorts; i++) {
                record.ports[i].flags = last.ports[i].flags;
            }
        }
    }
    // Windy's wasp introduction reads the stick on its last scripted
    // frame. Carry the first chase direction through the transition so
    // retiming a held stick does not cost a frame of running speed.
    if (waiting && input < replayed.size() && MEM_W(0, kseg0(0x800BE9F0)) == 6 &&
        MEM_BU(0, kseg0(kCutscenePlaying)) == 1 && MEM_BU(0, kseg0(0x800C35E8)) == 7) {
        record.ports[0].stick_x = replayed[input].ports[0].stick_x;
        record.ports[0].stick_y = replayed[input].ports[0].stick_y;
    }
    // This also works while recording a live pad. L outside a script is untouched.
    if (waiting && MEM_BU(0, kseg0(kCutscenePlaying)) == 1) {
        record.ports[0].buttons &= ~conker::input::kL;
        // D_800BE710 is a rising edge. Release L if it was already down at
        // the trigger and retry until the game accepts the press.
        // The short setup for The Experiment must finish to preserve
        // event 193 on the Barn Boys route. Skip the following movie.
        const bool experiment_setup = MEM_W(0, kseg0(0x800BE9F0)) == 24 &&
                                      MEM_BU(0, kseg0(0x800C35E8)) == 21;
        if (mode == Cutscenes::Skip && !experiment_setup && MEM_BU(0, kseg0(kSkipFade)) == 0 &&
            (MEM_HU(0, kseg0(kPreviousButtons)) & conker::input::kL) == 0) {
            record.ports[0].buttons |= conker::input::kL;
        }
    }
    {
        std::lock_guard lock(g_mutex);
        record.frame = frame;
        g_record = record;
        g_started = true;
        std::fill(std::begin(g_mouse_taken), std::end(g_mouse_taken), false);
    }
    log_record(record);
    conker::state_hash::frame(rdram, record.frame);
    conker::trace::game_frame(record.frame);
    conker::settings_test::frame(record.frame);
    conker::split_screen_test::frame(rdram, ctx);
    test_exit_at(record.frame, input);
}

// At the start of func_15019F20, the frame's time step, which reads the retraces the frame took
// from D_800BE9E4: with CONKER_FIXED_STEP=1 every frame took the same number.
extern "C" void conker_fixed_step(uint8_t* rdram, recomp_context* /*ctx*/) {
    if (fixed_on()) {
        MEM_W(0, kseg0(kFrameTicks)) = fixed_ticks();
    }
}

// In func_80004F00 on the scheduler thread, before it stores the retraces the last frame took ($v0)
// to D_800BE9E4. It does so when it starts a frame's graphics task, which can be while the game
// thread is still in the frame after: the menu ticks in func_151E51EC, for one, read it later in the
// frame than func_15019F20. With the fixed step it stores the same number.
extern "C" void conker_fixed_step_scheduler(uint8_t* /*rdram*/, recomp_context* ctx) {
    if (fixed_on()) {
        ctx->r2 = fixed_ticks();
    }
}

// At the start of func_1501C880, which sends the scheduler a graphics task, once a call.
extern "C" void conker_gfx_task_sent(uint8_t* rdram, recomp_context* /*ctx*/) {
    if (fixed_on() && !g_gfx_queue_made.load()) {
        osCreateMesgQueue(rdram, static_cast<int32_t>(kGfxDoneQueue), static_cast<int32_t>(kGfxDoneSlots),
                          kGfxDoneSlotCount);
        g_gfx_queue_made.store(true);
    }
    g_gfx_sent++;
}

// In func_1501878C, where it handles a graphics task's "done" message, after the frame that
// followed the task. There func_1517E1AC keeps the depth buffer's value under each point on the
// list at D_800DDD64 (+0x2A) and func_151412BC the value under each actor's points in each view
// (+0x15C on). By then the game has sent the next frame's task, and RT64 had written that frame's
// depth into RDRAM in some runs and not in others. With the fixed step the game waits for RT64 to
// finish every task sent, so these read the newest frame's depth in every run.
extern "C" void conker_gfx_done_message(uint8_t* rdram, recomp_context* /*ctx*/) {
    if (fixed_on()) {
        wait_for_gfx(rdram);
    }
}

// In __conker_eeprom_wait (func_151DCFD8), Rare's paced EEPROM write, before it asks
// __osEepromTimerQ whether the 12 ms timer it armed after the last 8-byte block has gone off
// ($a2: block or not). Once a frame the game asks without blocking, so a save took a block a frame
// except when two frames came less than 12 ms apart, as after a stall: then the write ended a
// frame later in one run than in another. With the fixed step it waits for the timer (at most
// 12 ms, as it was armed a frame ago), so every frame writes a block.
extern "C" void conker_eeprom_timer_wait(uint8_t* /*rdram*/, recomp_context* ctx) {
    if (fixed_on()) {
        ctx->r6 = 1;  // OS_MESG_BLOCK
    }
}
