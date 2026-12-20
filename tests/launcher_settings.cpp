// Run in an empty temporary directory with the desktop settings readers and no game.
#include "platform/audio.hpp"
#include "platform/display_mode.hpp"
#include "runtime/memory.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>

// The audio output has no samples or game memory in this test.
const uint8_t* conker::memory::current_rdram() { return nullptr; }

int main() {
    namespace fs = std::filesystem;
    namespace display = conker::display;
    const auto dir = fs::current_path() / "conker-recomp-data";
    if (!fs::create_directory(dir)) return 1;
    std::ofstream(dir / "display.cfg") << "mode = windowed\r\nwindow_widescreen = 1\r\ntexture_packs = 0\r\n";
    std::ofstream(dir / "audio.cfg") << "volume = 6\r\n";
    assert(display::startup_mode() == display::Mode::Windowed);
    assert(display::widescreen(display::Mode::Windowed));
    assert(!display::texture_packs());
    conker::audio::init();
    assert(conker::audio::volume() == 6);

    std::ofstream(dir / "display.cfg") << "mode=fullscreen\ntexture_packs=1\n";
    std::ofstream(dir / "audio.cfg") << "volume=8\n";
    assert(display::startup_mode() == display::Mode::Fullscreen);
    assert(display::texture_packs());
    conker::audio::init();
    assert(conker::audio::volume() == 8);
    std::ofstream(dir / "display.cfg") << "borderless\n";
    assert(display::startup_mode() == display::Mode::Borderless);
}
