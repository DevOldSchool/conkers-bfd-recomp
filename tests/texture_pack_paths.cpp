// Run in an empty temporary directory. No ROM or graphics driver is needed.
#include "platform/texture_pack_paths.hpp"

#include <cassert>
#include <fstream>

int main() {
    namespace fs = std::filesystem;
    using conker::renderer::texture_pack_paths;
    const auto data = fs::current_path();
    if (!fs::is_empty(data)) return 1;
    const auto mods = data / "mods";
    const auto packs = data / "texture_packs";
    assert(texture_pack_paths(data).empty());

    fs::create_directories(packs / "c-folder");
    for (auto name : {"z.zip", "a.rtz", ".hidden.rtz", "other.txt"}) {
        std::ofstream(packs / name).put(' ');
    }
    using Paths = std::vector<fs::path>;
    const Paths legacy{packs / "a.rtz", packs / "c-folder", packs / "z.zip"};
    assert(texture_pack_paths(data) == legacy);

    fs::create_directories(mods / "folder.rtz");
    for (auto name : {"z.RtZ", "b.rtz", "code.nrm", "extra.zip", ".hidden.rtz", "folder.rtz/nested.rtz"}) {
        std::ofstream(mods / name).put(' ');
    }
    Paths expected{mods / "b.rtz", mods / "z.RtZ"};
    expected.insert(expected.end(), legacy.begin(), legacy.end());
    assert(texture_pack_paths(data) == expected);
}
