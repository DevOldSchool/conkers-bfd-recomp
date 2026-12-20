// Index explicit RT64 image paths once for enhancements that use pack artwork.
#pragma once

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <vector>

#include "common/rt64_filesystem_zip.h"
#include "json/json.hpp"

namespace conker::memory_pack {

class UserTextures {
    struct UserPack {
        std::filesystem::path folder;
        std::unique_ptr<RT64::FileSystem> zip;
        std::map<uint64_t, std::string> paths;  // from its rt64.json
    };
    std::vector<UserPack> packs;  // last first (the last pack wins)

    static bool read(const UserPack& user, const std::string& path, std::vector<uint8_t>& out) {
        const std::filesystem::path relative(path);
        if (relative.is_absolute() || relative.has_root_name()) return false;
        for (const auto& component : relative) if (component == "..") return false;
        if (user.zip) return user.zip->exists(path) && user.zip->load(path, out);
        std::ifstream file(user.folder / path, std::ios::binary);
        if (!file) return false;
        out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        return !out.empty();
    }

public:
    explicit UserTextures(const std::vector<std::filesystem::path>& user_packs) {
        for (auto it = user_packs.rbegin(); it != user_packs.rend(); ++it) {
            UserPack user;
            std::error_code error;
            if (std::filesystem::is_directory(*it, error)) {
                user.folder = *it;
            } else if (!(user.zip = RT64::FileSystemZip::create(*it, ""))) {
                continue;
            }
            packs.push_back(std::move(user));
        }
        std::vector<uint8_t> bytes;
        for (UserPack& user : packs) {
            if (!read(user, "rt64.json", bytes)) continue;
            const nlohmann::json db = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
            if (!db.is_object() || !db.contains("textures") || !db["textures"].is_array()) continue;
            for (const nlohmann::json& texture : db["textures"]) {
                if (!texture.is_object() || !texture.contains("path") || !texture.contains("hashes")) continue;
                const nlohmann::json& hashes = texture["hashes"];
                if (!hashes.is_object() || !hashes.contains("rt64") || !hashes["rt64"].is_string()) continue;
                if (!texture["path"].is_string()) continue;
                const std::string hex = hashes["rt64"].get<std::string>();
                if (hex.empty()) continue;
                user.paths[std::strtoull(hex.c_str(), nullptr, 16)] = texture["path"].get<std::string>();
            }
        }
    }

    bool contains(uint64_t hash) const {
        for (const auto& user : packs) if (user.paths.count(hash)) return true;
        return false;
    }

    bool load(uint64_t hash, std::vector<uint8_t>& bytes) const {
        for (const auto& user : packs) {
            auto path = user.paths.find(hash);
            if (path != user.paths.end() && read(user, path->second, bytes)) return true;
        }
        return false;
    }
};

} // namespace conker::memory_pack
