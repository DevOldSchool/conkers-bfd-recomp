// CONKER_SETTINGS_TEST=<seed>:<every ms>[:graphics][:modes]: changes every setting the game has while it runs, for
// tools/settings_test.py. First each setting goes through every one of its values, in an order the
// seed picks; then one to three settings at a time change to random values, until the game is
// closed. A setting is asked for as its menu row asks for it, but with no menu open, so the renderer
// applies it at once, on top of whatever the others are: the freeze this was written for needed frame
// interpolation on while the anti-aliasing changed. ":graphics" changes only the settings the renderer
// remakes its frame buffers or textures for, with frame interpolation always on: that freeze hit about
// one change in thirty, too few for a run through everything to find it. ":modes" adds the display
// mode, which takes over the screen.
//
// CONKER_SETTINGS_TEST=alive changes nothing: it lists the ENHANCEMENTS page's rows and logs the alive
// lines, for the script's walks through the menus.
//
// Every change is logged before it is made. The alive line, twice a second, has the pictures shown so
// far: the script takes no more lines, or no more pictures, for a freeze.
//
// The enhancements come from switches::all(), so a new one is tested without a change here. A new
// setting of another kind needs a line in settings().
#include "runtime/settings_test.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "enhancements/consistent_controls/consistent_controls.hpp"
#include "enhancements/frame_rate/frame_rate.hpp"
#include "enhancements/frame_rate/latency.hpp"
#include "enhancements/free_camera/free_camera.hpp"
#include "enhancements/object_inspector/object_inspector.hpp"
#include "enhancements/switches.hpp"
#include "net/net_play.hpp"
#include "platform/audio.hpp"
#include "platform/display_mode.hpp"
#include "platform/input.hpp"
#include "runtime/frame_input.hpp"

namespace conker::settings_test {

namespace {

using Clock = std::chrono::steady_clock;

struct Setting {
    std::string name;
    std::vector<std::string> values;
    std::function<void(int)> set;  // to values[i]
    bool graphics = false;         // the renderer remakes its frame buffers or textures for it
};

Setting on_off(const std::string& name, std::function<void(bool)> set) {
    return {name, {"off", "on"}, [set = std::move(set)](int value) { set(value == 1); }};
}

Setting number(const std::string& name, const std::vector<int>& numbers, std::function<void(int)> set) {
    std::vector<std::string> values;
    for (const int value : numbers) {
        values.push_back(std::to_string(value));
    }
    return {name, values, [numbers, set = std::move(set)](int value) { set(numbers[static_cast<size_t>(value)]); }};
}

std::vector<int> range(int first, int last) {
    std::vector<int> numbers;
    for (int value = first; value <= last; value++) {
        numbers.push_back(value);
    }
    return numbers;
}

std::vector<Setting> settings(bool modes) {
    std::vector<Setting> all;
    for (const switches::Switch& item : switches::all()) {
        all.push_back(on_off(item.label, item.set));
    }

    // The GRAPHICS page, but for its last two rows. Its SHARP TEXT and WIDESCREEN rows are switches too.
    const ptrdiff_t first_graphics = std::ssize(all);
    if (modes) {
        all.push_back({"DISPLAY MODE", {"windowed", "borderless", "fullscreen"},
                       [](int value) { display::request(static_cast<display::Mode>(value)); }});
    }
    all.push_back(number("WINDOW RESOLUTION", range(display::kMinScale, display::window_max()), display::request_window_scale));
    all.push_back(number("SCREEN RESOLUTION", range(display::kMinScale, display::screen_max()), display::request_screen_scale));
    std::vector<int> samples;
    for (const int count : {1, 2, 4, 8}) {
        if ((display::antialiasing_supported() & static_cast<uint32_t>(count)) != 0) {
            samples.push_back(count);
        }
    }
    all.push_back(number("ANTIALIASING", samples, display::request_antialiasing));
    all.push_back(on_off("SUPERSAMPLING", display::request_supersampling));
    all.push_back(on_off("DISTANT DETAIL", display::request_distant_detail));
    all.push_back(on_off("TEXTURE PACKS", display::request_texture_packs));
    for (Setting& setting : all) {
        setting.graphics = setting.name == "SHARP TEXT" || setting.name == "WIDESCREEN" || &setting - all.data() >= first_graphics;
    }
    all.push_back({"FRAME RATE", {"30", "60"}, [](int value) { frame_rate::request_sixty_fps(value == 1); }});
    all.push_back(on_off("FRAME INTERPOLATION", frame_rate::request_smooth));

    all.push_back(number("VOLUME", range(0, audio::kMaxVolume), audio::set_volume));

    // The CONTROLS page. Its button mappings are left to the script's walk through that page.
    constexpr std::pair<const char*, frame_input::Invert> kInvertRows[] = {
        {"INVERT AIM", frame_input::Invert::Aim},
        {"INVERT CAMERA", frame_input::Invert::Camera},
        {"INVERT SWIMMING", frame_input::Invert::Swimming},
        {"INVERT FLYING", frame_input::Invert::Flying},
    };
    for (int port = 0; port < input::kPorts; port++) {
        const std::string controller = " " + std::to_string(port + 1);
        for (const auto& [name, what] : kInvertRows) {
            all.push_back(on_off(name + controller, [what = what, port](bool on) { frame_input::set_inverted(what, port, on); }));
        }
        all.push_back(number("STICK AIM" + controller, {frame_input::kMinStickAim, 100, frame_input::kMaxStickAim},
                             [port](int percent) { frame_input::set_stick_aim(port, percent); }));
    }
    all.push_back(number("MOUSE AIM", {frame_input::kMinMouseSpeed, 100, frame_input::kMaxMouseSpeed}, frame_input::set_mouse_speed));
    all.push_back(on_off("INVERT MOUSE AIM", frame_input::set_invert_mouse_aim));
    all.push_back(on_off("SLOW ZOOM AIM, KEPT", consistent_controls::keep_slow_zoom_aim));

    // DEBUG VIEW. SHOW FPS and SHOW POSITION are the menu's own, left to the walk.
    all.push_back(on_off("INSPECT", inspector::set_active));
    all.push_back(on_off("FREE CAMERA", free_camera::set_active));
    return all;
}

struct Test {
    std::mt19937 random;
    std::chrono::milliseconds every{};  // 0: only the alive lines
    bool modes = false;
    bool graphics = false;
    std::vector<Setting> settings;
    std::vector<std::pair<size_t, int>> first_pass;  // a setting and a value of it, last one first
    int step = 0;
    Clock::time_point next_change;
    Clock::time_point next_alive;

    // Not distributions, whose results differ between standard libraries: a seed is the same test
    // everywhere.
    size_t below(size_t count) { return random() % count; }
};

Test* make_test() {
    const char* spec = std::getenv("CONKER_SETTINGS_TEST");
    if (spec != nullptr && std::strcmp(spec, "alive") == 0) {
        for (const switches::Switch& item : switches::all()) {
            std::printf("[conker] settings test: switch %s\n", item.label);
        }
        return new Test;
    }
    unsigned seed = 0;
    unsigned every = 0;
    if (spec == nullptr || std::sscanf(spec, "%u:%u", &seed, &every) != 2 || every == 0) {
        return nullptr;
    }
    auto* test = new Test;
    test->random.seed(seed);
    test->every = std::chrono::milliseconds(every);
    test->graphics = std::strstr(spec, ":graphics") != nullptr;
    test->modes = std::strstr(spec, ":modes") != nullptr;
    return test;
}

// Once the renderer has said what the GPU can draw with and the window what fits the display.
void begin(Test& test) {
    test.settings = settings(test.modes);
    if (test.graphics) {
        std::erase_if(test.settings, [](const Setting& setting) { return !setting.graphics; });
        frame_rate::request_sixty_fps(true);
        frame_rate::request_smooth(true);
    }
    for (size_t i = 0; i < test.settings.size(); i++) {
        for (size_t value = 0; value < test.settings[i].values.size(); value++) {
            test.first_pass.emplace_back(i, static_cast<int>(value));
        }
    }
    for (size_t i = test.first_pass.size(); i > 1; i--) {
        std::swap(test.first_pass[i - 1], test.first_pass[test.below(i)]);
    }
    std::printf("[conker] settings test: %zu settings, %zu values\n", test.settings.size(), test.first_pass.size());
}

void change(Test& test, size_t index, int value) {
    const Setting& setting = test.settings[index];
    std::printf("[conker] settings test: %d: %s = %s\n", ++test.step, setting.name.c_str(),
                setting.values[static_cast<size_t>(value)].c_str());
    std::fflush(stdout);  // before the change: it may be the last thing the game does
    setting.set(value);
}

}  // namespace

void frame(uint32_t frame) {
    static Test* const test = make_test();
    if (test == nullptr || net::active()) {
        return;
    }
    const Clock::time_point now = Clock::now();
    if (now >= test->next_alive) {
        test->next_alive = now + std::chrono::milliseconds(500);
        std::printf("[conker] settings test: alive, frame %u, %llu shown\n", frame,
                    static_cast<unsigned long long>(latency::presents()));
        std::fflush(stdout);
    }
    constexpr uint32_t kFirstFrame = 60;
    if (test->every.count() == 0 || frame < kFirstFrame || now < test->next_change) {
        return;
    }
    if (test->settings.empty()) {
        begin(*test);
    }
    test->next_change = now + test->every;
    if (!test->first_pass.empty()) {
        const auto [index, value] = test->first_pass.back();
        test->first_pass.pop_back();
        change(*test, index, value);
        if (test->first_pass.empty()) {
            std::printf("[conker] settings test: every value of every setting tried\n");
            std::fflush(stdout);
        }
        return;
    }
    const size_t changes = 1 + test->below(3);
    for (size_t i = 0; i < changes; i++) {
        const size_t index = test->below(test->settings.size());
        change(*test, index, static_cast<int>(test->below(test->settings[index].values.size())));
    }
}

}  // namespace conker::settings_test
