// Pausing and moving through a replay: see replay_controls.hpp.
#include "runtime/replay_controls.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <vector>

#include "miniz.h"
#include "ultramodern/ultra64.h"
#include "ultramodern/ultramodern.hpp"

#include "enhancements/frame_rate/frame_rate.hpp"
#include "enhancements/switches.hpp"
#include "net/net_play.hpp"
#include "platform/audio.hpp"
#include "runtime/frame_input.hpp"
#include "runtime/memory.hpp"
#include "runtime/snapshot.hpp"

namespace conker::replay_controls {
namespace {

using Bytes = std::vector<uint8_t>;

constexpr uint32_t kSecond = 30;              // inputs
constexpr uint32_t kJustBegun = 3 * kSecond;  // "previous" goes past a sub-chapter this young
constexpr uint32_t kBack = 10 * kSecond;
constexpr uint32_t kRecentEvery = 5 * kSecond;
constexpr size_t kRecentCount = 36;  // three minutes of them, 4 MiB each
constexpr uint32_t kTryFor = 5 * kSecond;
constexpr uint32_t kSeekSpeed = 16;
constexpr uint32_t kWaitQueue = 0x807FC200;  // scratch RDRAM above the game's
constexpr uint32_t kWaitSlots = 0x807FC220;
constexpr int32_t kWaitSlotCount = 4;

struct Stop {
    uint32_t input;
    std::string name;
};

struct ScriptedKey {
    bool timed;
    uint32_t when;  // an input, or milliseconds
    int key;
};

std::mutex g_mutex;
std::deque<int> g_keys;               // under g_mutex: pressed, not yet acted on
std::deque<ScriptedKey> g_script;     // under g_mutex
std::chrono::steady_clock::time_point g_last_scripted;  // under g_mutex
std::string g_title;                  // under g_mutex
std::atomic<bool> g_waiting{false};   // the game thread waits for a key

// The game thread's own.
std::vector<Stop> g_stops;
std::map<uint32_t, Bytes> g_recent;   // snapshots of the last few minutes, by input
bool g_paused = false;
bool g_step = false;                  // play one frame, then pause again
uint32_t g_speed = 1;
uint32_t g_normal_speed = 1;           // CONKER_TEST_SPEED's
std::optional<uint32_t> g_seek;       // playing fast up to this input
std::optional<size_t> g_unsaved;      // a stop passed whose snapshot could not be taken yet
Bytes g_target;                       // a snapshot to put in place
uint32_t g_target_tries = 0;

const std::filesystem::path& folder() {
    static const std::filesystem::path path = [] {
        const char* value = std::getenv("CONKER_REPLAY_CONTROLS");
        return std::filesystem::path(value != nullptr ? value : "");
    }();
    return path;
}

std::filesystem::path stop_file(const Stop& stop) { return folder() / (std::to_string(stop.input) + ".stop"); }

void load_script() {
    const char* value = std::getenv("CONKER_REPLAY_KEYS");
    if (value == nullptr) return;
    std::istringstream list(value);
    std::lock_guard lock(g_mutex);
    for (std::string item; std::getline(list, item, ',');) {
        const bool timed = item.starts_with('+');
        unsigned when = 0;
        int key = 0;
        if (std::sscanf(item.c_str() + (timed ? 1 : 0), "%u:%d", &when, &key) == 2) g_script.push_back({timed, when, key});
    }
    g_last_scripted = std::chrono::steady_clock::now();
}

void load_stops() {
    std::ifstream file(folder() / "stops.txt");
    for (std::string line; std::getline(file, line);) {
        std::istringstream row(line);
        Stop stop;
        if (row >> stop.input && std::getline(row >> std::ws, stop.name)) g_stops.push_back(stop);
    }
    std::sort(g_stops.begin(), g_stops.end(), [](const Stop& a, const Stop& b) { return a.input < b.input; });
    std::printf("[conker] replay controls: %zu sub-chapters\n", g_stops.size());
}

// The sub-chapter an input is in, counted from 1. 0 is before the first.
size_t chapter_of(uint32_t input) {
    const auto after = std::upper_bound(g_stops.begin(), g_stops.end(), input,
                                        [](uint32_t at, const Stop& stop) { return at < stop.input; });
    return static_cast<size_t>(after - g_stops.begin());
}

// "12/62 PAN HANDLED, 8:31". The time counts inputs, so it is how long the run has played at normal speed.
std::string place(uint32_t input) {
    const size_t chapter = chapter_of(input);
    char time[32];
    std::snprintf(time, sizeof(time), "%u:%02u", input / kSecond / 60, input / kSecond % 60);
    if (chapter == 0) return std::string("Opening, ") + time;
    return std::to_string(chapter) + "/" + std::to_string(g_stops.size()) + " " + g_stops[chapter - 1].name + ", " + time;
}

void show(uint32_t input) {
    std::string text = place(input);
    if (g_paused) {
        text += ", PAUSED at input " + std::to_string(input);
    } else if (g_seek) {
        text += ", moving on to " + std::to_string(chapter_of(*g_seek)) + "/" + std::to_string(g_stops.size());
    } else if (g_speed > 1) {
        text += ", x" + std::to_string(g_speed);
    }
    if (conker::frame_rate::smooth()) text += ", smooth";
    std::lock_guard lock(g_mutex);
    g_title = text;
}

void say(const char* what, uint32_t input) {
    std::printf("[conker] replay controls: %s at input %u (%s)\n", what, input, place(input).c_str());
    std::fflush(stdout);
}

void set_speed(uint32_t speed) {
    ultramodern::set_speed_multiplier(std::max(speed, g_normal_speed));
    conker::audio::set_discard(speed > 1);
}

void play_at(uint32_t speed) {
    g_paused = false;
    g_seek.reset();
    g_speed = speed;
    set_speed(speed);
}

void write_stop(const Stop& stop, const Bytes& raw) {
    uLongf size = compressBound(static_cast<uLong>(raw.size()));
    Bytes packed(4 + size);
    const uint32_t raw_size = static_cast<uint32_t>(raw.size());
    std::memcpy(packed.data(), &raw_size, 4);
    if (compress2(packed.data() + 4, &size, raw.data(), static_cast<uLong>(raw.size()), 1) != Z_OK) return;
    // Whole or not at all: another run may be reading it.
    const std::filesystem::path part = folder() / (std::to_string(stop.input) + ".part");
    std::ofstream file(part, std::ios::binary);
    file.write(reinterpret_cast<const char*>(packed.data()), static_cast<std::streamsize>(4 + size));
    file.close();
    std::error_code error;
    if (file) std::filesystem::rename(part, stop_file(stop), error);
    if (!file || error) std::fprintf(stderr, "[conker] replay controls: cannot write %s\n", stop_file(stop).string().c_str());
}

Bytes read_stop(const Stop& stop) {
    std::ifstream file(stop_file(stop), std::ios::binary);
    const Bytes packed((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    uint32_t raw_size = 0;
    if (packed.size() < 4) return {};
    std::memcpy(&raw_size, packed.data(), 4);
    if (raw_size == 0 || raw_size > conker::snapshot::kMaxSize) return {};
    Bytes raw(raw_size);
    uLongf size = raw_size;
    if (uncompress(raw.data(), &size, packed.data() + 4, static_cast<uLong>(packed.size() - 4)) != Z_OK || size != raw_size) {
        return {};
    }
    return raw;
}

void move_to(Bytes snapshot) {
    g_target = std::move(snapshot);
    g_target_tries = 0;
    // The game may need a few frames before a snapshot fits, so it has to run.
    g_paused = false;
    g_seek.reset();
    set_speed(g_speed);
}

void next_chapter(uint32_t input) {
    const size_t chapter = chapter_of(input);
    if (chapter >= g_stops.size()) {
        say("no sub-chapter after this one", input);
        return;
    }
    const Stop& stop = g_stops[chapter];
    if (Bytes snapshot = read_stop(stop); !snapshot.empty()) {
        move_to(std::move(snapshot));
        return;
    }
    say("no snapshot of the next sub-chapter, playing fast up to it", input);
    g_paused = false;
    g_seek = stop.input;
    set_speed(kSeekSpeed);
}

void previous_chapter(uint32_t input) {
    size_t chapter = chapter_of(input);
    if (chapter > 1 && input - g_stops[chapter - 1].input < kJustBegun) --chapter;
    if (chapter == 0) {
        say("no sub-chapter before this one", input);
        return;
    }
    Bytes snapshot = read_stop(g_stops[chapter - 1]);
    if (snapshot.empty()) {
        say("no snapshot of that sub-chapter", input);
        return;
    }
    move_to(std::move(snapshot));
}

void back(uint32_t input) {
    const auto after = g_recent.upper_bound(input > kBack ? input - kBack : 0);
    if (after == g_recent.begin()) {
        say("nothing kept from ten seconds before", input);
        return;
    }
    move_to(std::prev(after)->second);
}

void mark(uint32_t input) {
    std::ofstream file(folder() / "marks.txt", std::ios::app);
    file << "input " << input << ", " << place(input) << '\n';
    say("marked", input);
}

void act(int key, uint32_t input) {
    // Set by the first frame, so read once a key is pressed and before anything here changes it.
    static const uint32_t normal = ultramodern::get_speed_multiplier();
    g_normal_speed = normal;
    switch (key) {
        case 1: next_chapter(input); break;
        case 2: previous_chapter(input); break;
        case 3:
            play_at(1);
            g_paused = true;
            say("paused", input);
            break;
        case 4:
            play_at(1);
            say("playing", input);
            break;
        case 5: back(input); break;
        case 6:
            play_at(g_speed >= 8 ? 1 : g_speed * 2);
            say(g_speed > 1 ? "playing faster" : "playing", input);
            break;
        case 7:
            play_at(1);
            g_step = true;
            break;
        case 8: mark(input); break;
        case 9:
            // Only the pictures shown: the recording has one input for each 30 fps frame, so the game's own
            // 60 fps would not play it. The switch leaves the saved setting alone.
            conker::switches::frame_interpolation().set(!conker::frame_rate::smooth());
            say(conker::frame_rate::smooth() ? "smooth motion on" : "smooth motion off", input);
            break;
        default: break;
    }
}

std::optional<int> take_key() {
    std::lock_guard lock(g_mutex);
    if (g_keys.empty()) return std::nullopt;
    const int key = g_keys.front();
    g_keys.pop_front();
    return key;
}

// The other game threads go on meanwhile, as they do while an online game waits for a player.
void wait_for_key(uint8_t* rdram) {
    g_waiting.store(true);
    while (osRecvMesg(rdram, static_cast<int32_t>(kWaitQueue), NULLPTR, OS_MESG_NOBLOCK) == 0) {
    }
    bool pressed;
    {
        std::lock_guard lock(g_mutex);
        pressed = !g_keys.empty();
    }
    if (!pressed) osRecvMesg(rdram, static_cast<int32_t>(kWaitQueue), NULLPTR, OS_MESG_BLOCK);
    g_waiting.store(false);
}

// The snapshots to come back to: every sub-chapter's in a file, and the last few minutes' in memory.
void keep_snapshots(uint8_t* rdram, recomp_context* ctx, uint32_t input) {
#if defined(CONKER_RENDERER_RT64)
    constexpr bool kWindow = true;
#else
    constexpr bool kWindow = false;
#endif
    const size_t chapter = chapter_of(input);
    if (chapter > 0 && g_stops[chapter - 1].input == input) {
        std::error_code error;
        const bool missing = !std::filesystem::exists(stop_file(g_stops[chapter - 1]), error);
        if (missing || !kWindow) g_unsaved = chapter - 1;
    }
    const bool recent = kWindow && input % kRecentEvery == 0 && !g_recent.contains(input);
    if (!g_unsaved && !recent) return;
    std::string why;
    // The renderer keeps its frame buffers: nothing about this run changes.
    Bytes raw = conker::snapshot::save(rdram, ctx, input, &why, false);
    if (raw.empty()) return;  // a task still out: a stop is tried again the next frame
    if (g_unsaved) {
        write_stop(g_stops[*g_unsaved], raw);
        g_unsaved.reset();
    }
    if (recent) {
        g_recent.emplace(input, std::move(raw));
        if (g_recent.size() > kRecentCount) {
            // The one farthest from here.
            const bool first = input - g_recent.begin()->first >= std::prev(g_recent.end())->first - input;
            g_recent.erase(first ? g_recent.begin() : std::prev(g_recent.end()));
        }
    }
}

// True once the snapshot is in place.
bool put_in_place(uint8_t* rdram, recomp_context* ctx, uint32_t input) {
    std::string why;
    if (conker::snapshot::load(rdram, ctx, g_target, &why)) {
        const uint32_t now = conker::snapshot::frame_of(g_target);
        g_target.clear();
        g_unsaved.reset();
        std::printf("[conker] replay controls: moved from input %u to %u (%s)\n", input, now, place(now).c_str());
        std::fflush(stdout);
        return true;
    }
    if (++g_target_tries >= kTryFor) {
        std::printf("[conker] replay controls: cannot move from here: %s\n", why.c_str());
        std::fflush(stdout);
        g_target.clear();
    }
    return false;
}

}  // namespace

bool enabled() { return !folder().empty() && conker::frame_input::fixed_step() && !conker::net::active(); }

void press(int key) {
    if (!enabled()) return;
    {
        std::lock_guard lock(g_mutex);
        g_keys.push_back(key);
    }
    if (g_waiting.load()) ultramodern::enqueue_external_message(static_cast<int32_t>(kWaitQueue), 0, false, false);
}

void update() {
    if (!enabled()) return;
    int key;
    {
        std::lock_guard lock(g_mutex);
        const auto now = std::chrono::steady_clock::now();
        if (g_script.empty() || !g_script.front().timed ||
            now - g_last_scripted < std::chrono::milliseconds(g_script.front().when)) {
            return;
        }
        key = g_script.front().key;
        g_script.pop_front();
        g_last_scripted = now;
    }
    press(key);
}

bool frame(uint8_t* rdram, recomp_context* ctx, uint32_t input, uint32_t last) {
    if (!enabled() || input > last) return false;
    static bool started = false;
    if (!started) {
        started = true;
        load_stops();
        load_script();
        osCreateMesgQueue(rdram, static_cast<int32_t>(kWaitQueue), static_cast<int32_t>(kWaitSlots), kWaitSlotCount);
    }
    keep_snapshots(rdram, ctx, input);
    if (g_seek && input >= *g_seek) play_at(1);
    if (g_step) {
        g_step = false;
        g_paused = true;
    }
    {
        std::lock_guard lock(g_mutex);
        if (!g_script.empty() && !g_script.front().timed && g_script.front().when == input) {
            g_keys.push_back(g_script.front().key);
            g_script.pop_front();
            g_last_scripted = std::chrono::steady_clock::now();
        }
    }
    for (;;) {
        while (const auto key = take_key()) act(*key, input);
        show(input);
        if (!g_paused || g_step || !g_target.empty()) break;
        wait_for_key(rdram);
    }
    return !g_target.empty() && put_in_place(rdram, ctx, input);
}

std::string title() {
    std::lock_guard lock(g_mutex);
    return g_title;
}

}  // namespace conker::replay_controls
