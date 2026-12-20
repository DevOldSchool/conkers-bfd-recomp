// Soften sprite edges and light flares while keeping the game's animation,
// depth test and per-frame opacity.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>

#include <vector>
#include "enhancements/sharp_menus/menu_art.hpp"
#include "platform/memory_pack.hpp"
#include "platform/user_textures.hpp"
#include "stb/stb_image.h"
#include "runtime/memory.hpp"

namespace conker::soft_glows {

using Pack = memory_pack::Pack;

// RT64 v5 hash of the original lantern LoadBlock tile.
constexpr uint64_t kLanternHash = 0xf34676d9ced2fadfULL;
constexpr const char* kLanternPath = "glows/lantern.png";

// Apply the same radial edge fade to the original tile and its replacements.
inline void soften(uint8_t* rgba, int size) {
    const float scale = 31.f / (size - 1);
    for (int row = 0; row < size; ++row) {
        for (int col = 0; col < size; ++col) {
            const float radius = std::hypot(col * scale - 15.5f, row * scale - 15.5f);
            const float t = std::clamp((15.f - radius) / 7.f, 0.f, 1.f);
            auto& alpha = rgba[(row * size + col) * 4 + 3];
            alpha = uint8_t(std::lround(alpha * t * t * (3 - 2 * t)));
        }
    }
}

inline std::shared_ptr<Pack> make_pack() {
    const char* setting = std::getenv("CONKER_SOFT_GLOWS");
    if (setting && std::strcmp(setting, "0") == 0) return {};

    const auto tile = menu_art::load_tile(287);
    if (!tile) return {};
    auto rgba = menu_art::to_rgba8(menu_art::decode_tile(*tile));
    soften(rgba.data(), 32);
    auto pack = std::make_shared<Pack>();
    pack->add(kLanternPath, kLanternHash, 32, 32, rgba.data());
    pack->finish();
    return pack;
}

// The HD lantern's rays and ring are narrow opacity peaks over a diffuse
// halo. Keep the halo and the bright centre, reducing only the excess.
inline void soften_lantern_flare(uint8_t* rgba, int size) {
    const float centre = (size - 1) * 0.5f;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float radius = std::hypot(x - centre, y - centre) / (size - 1);
            if (radius <= 0.07f) continue;
            const float halo = 255.f * 0.07f / radius;
            auto& alpha = rgba[(y * size + x) * 4 + 3];
            if (alpha > halo) alpha = uint8_t(std::lround(halo + 0.077f * (alpha - halo)));
        }
    }
}

inline std::shared_ptr<Pack> pack_glows(const memory_pack::UserTextures& textures) {
    std::vector<uint8_t> bytes;
    if (!textures.load(kLanternHash, bytes) || bytes.empty() || bytes.size() > 32 * 1024 * 1024) return {};
    int w, h, channels;
    const int length = static_cast<int>(bytes.size());
    if (!stbi_info_from_memory(bytes.data(), length, &w, &h, &channels) ||
        w != h || w < 2 || w > 2048) return {};
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> rgba(
        stbi_load_from_memory(bytes.data(), length, &w, &h, &channels, 4), stbi_image_free);
    if (!rgba) return {};
    soften_lantern_flare(rgba.get(), w);
    soften(rgba.get(), w);
    auto pack = std::make_shared<Pack>();
    pack->add(kLanternPath, kLanternHash, Pack::encode_png(w, h, rgba.get()), "half");
    pack->finish();
    return pack;
}

// Restore the original display list command after RT64 processes the task.
class GlowPass {
    uint8_t* command = nullptr;
    uint32_t original[2];

    // RGBA32. LoadBlock expects pairs exchanged on odd rows.
    enum class Source { Lantern, Mansion };
    template<Source source>
    static const auto& light_texture() {
        static const auto pixels = [] {
            std::array<uint32_t, 32 * 32> texels{};
            for (int y = 0; y < 32; ++y) {
                for (int x = 0; x < 32; ++x) {
                    const float dx = (x - 15.5f) / 15.0f;
                    const float dy = (y - 15.5f) / 15.0f;
                    const float f = std::max(0.0f, 1.0f - dx * dx - dy * dy);
                    const int index = y * 32 + ((y & 1) ? x ^ 2 : x);
                    if constexpr (source == Source::Lantern) {
                        // The metal base shades the ground directly below the lamp.
                        // Light from the side panes reaches farther out. Soften the
                        // shadow as more of the panes come into view.
                        const float visible = 1.0f - std::exp(-10.0f * (dx * dx + dy * dy));
                        texels[index] = 0xFFCF7200u | uint32_t(std::lround(255 * f * f * visible));
                    } else if constexpr (source == Source::Mansion) {
                        // Warm ivory like the panes. A small bright centre and a much softer fringe.
                        const float falloff = f * f;
                        texels[index] = 0xFFDA8F00u | uint32_t(std::lround(255 * falloff * falloff));
                    }
                }
            }
            return texels;
        }();
        return pixels;
    }

    static uint32_t word(const uint8_t* p) {
        uint32_t value;
        std::memcpy(&value, p, sizeof(value));
        return value;
    }

    void redirect(uint8_t* cmd, uint32_t list) {
        command = cmd;
        std::memcpy(original, cmd, sizeof(original));
        const uint32_t replacement[] = {0xDE000000, 0x80000000 | list};
        std::memcpy(cmd, replacement, sizeof(replacement));
    }

    // Both lantern scenes enter a sprite pass with identity model matrix and
    // half-scale UVs. Share the texture load and depth-tested translucent material.
    static constexpr uint32_t list_address = 0x7C0000;  // before the overlay lists at 0x7D0000
    static constexpr uint32_t texture = list_address + 1024;
    static constexpr uint32_t corners = texture + 4096;
    using Draw = std::array<uint32_t, 256>;

    template<Source source>
    static size_t setup_lanterns(uint8_t* rdram, Draw& draw) {
        const auto& pixels = light_texture<source>();
        std::memcpy(rdram + texture, pixels.data(), sizeof(pixels));
        // Match the glow pass's RGBA32 material. Clamp both axes: the level
        // triangles extend well beyond the footprint of the light.
        constexpr uint32_t setup[] = {
            0xD9FDFFFF, 0,           // the displaced command clears lighting
            0xD9FFF9FF, 0,           // no face culling
            0xD9FFFFFF, 1,           // Z buffer
            0xE7000000, 0,           // pipe sync
            0xFD180000, 0x80000000 | texture,
            0xF5180000, 0x07000000,
            0xF3000000, 0x073FF000,
            0xF5181000, 0x00094250,
            0xF2000000, 0x0007C07C,
            0xFA00F200, 0,
            0xFCFF9BFF, 0xFF34FE7F,
            0xEF082CAF, 0x00504350,  // translucent, depth test without depth writes
        };
        std::memcpy(draw.data(), setup, sizeof(setup));
        return std::size(setup);
    }

    // Scene 60, the two skull lanterns flanking the portrait. The side panes
    // show less light when viewed past the solid cap or base.
    void mansion_lanterns(uint8_t* rdram, uint8_t* cmd) {
        if (word(rdram + 0xDBE18) != 5530) return;
        const uint32_t view = word(rdram + 0xCC2D0 + 0x31C);  // player 0's view
        if (view < 0x80000000 || view > 0x80400000 - 0x148) return;
        float eye[3];
        std::memcpy(eye, rdram + (view - 0x80000000) + 0x13C, sizeof(eye));
        struct Centre { int x, y, z; };
        constexpr Centre panes[] = {{-834, 911, 2690}, {821, 914, 2687}};
        Draw draw{};
        size_t n = setup_lanterns<Source::Mansion>(rdram, draw);
        uint32_t next = corners;
        for (const auto& lamp : panes) {
            const float dx = eye[0] - lamp.x, dy = eye[1] - lamp.y, dz = eye[2] - lamp.z;
            const float distance = std::hypot(dx, dz);
            const float range = std::hypot(distance, dy);
            if (!std::isfinite(range) || distance < 1.0f) continue;
            const float side = distance / range;
            const auto alpha = uint32_t(std::lround(64 * side * side));
            if (!alpha) continue;
            // Place the halo just in front of the 108-unit-wide housing.
            // Offset along the line of sight to keep it centred on the glass.
            const float front = std::min(78.0f / range, 0.5f);
            draw[n++] = 0xE7000000;
            draw[n++] = 0;
            draw[n++] = 0xFB000000;
            draw[n++] = alpha;
            draw[n++] = 0x01004008;
            draw[n++] = 0x80000000 | next;
            for (int i = 0; i < 4; ++i) {
                const bool right = i == 1 || i == 2;
                const float offset = right ? 182.0f : -182.0f;
                const int x = lamp.x + std::lround(dx * front + dz / distance * offset);
                const int y = lamp.y + std::lround(dy * front) + (i < 2 ? 158 : -158);
                const int z = lamp.z + std::lround(dz * front - dx / distance * offset);
                const uint32_t st = (right ? 0x07C00000u : 0) | (i >= 2 ? 0x07C0u : 0);
                const uint32_t vertex[] = {(uint32_t(x) << 16) | uint16_t(y), uint32_t(z) << 16, st, 0xFFFFFFFF};
                std::memcpy(rdram + next, vertex, sizeof(vertex));
                next += sizeof(vertex);
            }
            draw[n++] = 0x06000204;
            draw[n++] = 0x00000406;
        }
        finish_lanterns(rdram, cmd, draw, n);
    }

    void light_lanterns(uint8_t* rdram, uint8_t* cmd) {
        if (word(rdram + 0xDBE18) != 2724) return;
        Draw draw{};
        size_t n = setup_lanterns<Source::Lantern>(rdram, draw);
        draw[n++] = 0xFB000000;
        draw[n++] = 39;
        uint32_t next = corners;
        // Spooky, scene 65. Project onto the level's own triangles as
        // for projected shadows. Exclude fences, headstones and water.
        const uint32_t table = word(rdram + 0xDBDD8) & 0xFFFFFF;
        if (!table || table + 2724 * 12 > 0x400000) return;
        struct Lamp {
            int x, z;
            std::initializer_list<int> triangles;
        };
        static const Lamp lamps[] = {
            {-3163, -1813, {630, 631}},
            {  506, -1784, {399, 401}},
            {-3812, -6567, {603, 620, 621}},
            { 2243,  1356, {683, 692, 693, 694, 939, 940, 941, 942, 2276, 2302}},
            { 3893,  3135, {745, 746, 752, 753, 754, 847, 848, 849, 850, 924}},
            { 5467,  1879, {671, 715, 716, 718, 719, 720, 721, 722, 723, 732, 879, 883, 885, 886,
                            905, 907, 908, 909, 910, 2285}},
        };
        for (const Lamp& lamp : lamps) {
            for (int triangle : lamp.triangles) {
                if (n + 8 > draw.size()) return;
                draw[n++] = 0x01003006;  // load 3 vertices
                draw[n++] = 0x80000000 | next;
                for (int i = 0; i < 3; ++i) {
                    const uint32_t address = word(rdram + table + triangle * 12 + i * 4) & 0xFFFFFF;
                    if (!address || address + 16 > 0x400000) return;
                    const uint32_t xy = word(rdram + address), z = word(rdram + address + 4);
                    // The glow pass scales UVs by 1/2. Project 31 texels over
                    // 580 world units, clamping to transparent edge texels.
                    const auto uv = [](int delta) {
                        return uint16_t(992 + delta * 992 / 290);
                    };
                    const uint32_t st = (uint32_t(uv(int16_t(xy >> 16) - lamp.x)) << 16) |
                                        uv(int16_t(z >> 16) - lamp.z);
                    const uint32_t vertex[] = {(xy & 0xFFFF0000) | uint16_t(xy + 2), z & 0xFFFF0000, st, 0xFFFFFFFF};
                    std::memcpy(rdram + next, vertex, sizeof(vertex));
                    next += sizeof(vertex);
                }
                draw[n++] = 0x05000204;  // TRI1
                draw[n++] = 0;
            }
        }
        finish_lanterns(rdram, cmd, draw, n);
    }

    void finish_lanterns(uint8_t* rdram, uint8_t* cmd, Draw& draw, size_t n) {
        draw[n++] = 0xE7000000;
        draw[n++] = 0;
        draw[n++] = 0xDF000000;
        draw[n++] = 0;
        std::memcpy(rdram + list_address, draw.data(), n * sizeof(uint32_t));
        redirect(cmd, list_address);
    }

public:
    GlowPass(uint8_t* rdram, uint32_t list, const Pack* pack) {
        if (!pack) return;
        const uint32_t scene = word(rdram + 0xBE9F0);
        if (scene != 60 && scene != 65) return;
        uint32_t pc = list & 0xFFFFFF;
        for (int i = 0; i < 32768 && pc + 16 <= memory::kRdramSize; ++i, pc += 8) {
            const uint8_t* cmd = rdram + pc;
            const uint32_t op = word(cmd);
            if (op == 0xDF000000) break;
            // The glow pass sets up an identity matrix and half-scale UVs
            // even when every flare is off screen. Insert before its first
            // sprite so a visible pool stays put when the camera tilts down.
            if (op == 0xDE000000 && word(cmd + 4) == (scene == 60 ? 0x8008A470u : 0x80089EB8u) &&
                word(cmd + 8) == 0xD9FDFFFF && word(cmd + 12) == 0) {
                if (scene == 60) mansion_lanterns(rdram, rdram + pc + 8);
                else light_lanterns(rdram, rdram + pc + 8);
                return;
            }
        }
    }

    ~GlowPass() {
        if (command) std::memcpy(command, original, sizeof(original));
    }
};

} // namespace conker::soft_glows
