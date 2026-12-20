#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

namespace conker::renderer {

// RT64 applies the last replacement for each texture. Keep the dedicated folder's
// priority over packs installed alongside code mods by a mod manager.
inline std::vector<std::filesystem::path> texture_pack_paths(const std::filesystem::path& data) {
    namespace fs = std::filesystem;
    std::vector<fs::path> paths;
    const auto collect = [&](const fs::path& dir, bool rtz_only) {
        const auto first = paths.size();
        std::error_code error;
        for (fs::directory_iterator it(dir, error), end; !error && it != end; it.increment(error)) {
            const fs::path& path = it->path();
            if (path.filename().native().starts_with('.')) continue;
            auto extension = path.extension().u8string();
            for (auto& c : extension) c = static_cast<char8_t>(std::tolower(c));
            std::error_code status_error;
            const auto status = it->status(status_error);
            if (!rtz_only && fs::is_directory(status)) {
                paths.push_back(path);
            } else if (fs::is_regular_file(status) && (extension == u8".rtz" || (!rtz_only && extension == u8".zip"))) {
                paths.push_back(path);
            }
        }
        std::sort(paths.begin() + first, paths.end());
    };
    collect(data / "mods", true);
    collect(data / "texture_packs", false);
    return paths;
}

} // namespace conker::renderer
