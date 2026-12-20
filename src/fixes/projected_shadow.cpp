// Projected shadow lighting and receivers. See the hooks in config/us.toml.
//
// func_15186794 draws Conker's silhouette into a 64x64 8-bit buffer (0x800DE080) and lays it on the floor
// around him, projected from a light: func_15184368 picks the nearest point light from the scene's light list
// (D_800DCD78) and, when there is none, uses one 600 units above him (D_800DE010, set to (1, 600, -200)).
// In the Heist intro (scene 64) the nearest light sits low and off to one side, so the silhouette is thrown
// sideways and lands as a dark streak beside Conker. The console hides most of it: the camera sits low on the
// floor, the quads reach in front of the near plane, and the RSP's guard-band clipping and screen-Z clamp push
// them behind the floor. RT64 interpolates the true depth and shows it. Turning off the light search
// (D_800DE034, which only func_15184368 reads and only scene 33 sets) while the intro's cutscenes play casts
// the shadow from the overhead fallback instead.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>

#include "enhancements/sharp_menus/menu_art.hpp"
#include "fixes/fence_projection.hpp"
#include "fixes/shadow_receivers.hpp"
#include "recomp.h"
#include "runtime/test_off.hpp"

namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kScene = 0x800BE9F0;            // D_800BE9F0: the scene being played
constexpr uint32_t kCutscenePlaying = 0x800C35EA;  // 1 while a cutscene script runs
constexpr uint32_t kNoPointLights = 0x800DE034;    // D_800DE034: nonzero to skip the light search
constexpr uint32_t kHeistScene = 64;
constexpr uint32_t kLevelTriangles = 0x800DBE18;  // D_800DBE18[0], set by func_150026E8

bool fence_filter_enabled() {
    static const bool enabled = !conker::test_off("shadow_fences");
    return enabled;
}

// The camera and the caster must be on the same side of the panel. For
// eligible panels retain the game's projection and clip only its fence
// triangles. The ordinary pass still draws every other surface.
using namespace conker::shadow;

constexpr uint32_t kStoryPlayer = 0x80088720;  // pointer to the active player actor
constexpr uint32_t kConker = 0x800CC2D0;       // actor 0
constexpr uint32_t kMultiplayer = 0x800BE616;
constexpr uint32_t kFrameSet = 0x800BE9C0;     // the alternating graphics buffers
constexpr uint32_t kFaces = 0x800DBE3C;        // switched by func_1510F800 for props
constexpr uint32_t kPropVertices = 0x800DBEF8;  // transformed by func_150A44F0

bool address_ok(uint32_t p, uint32_t bytes) {
    return p >= 0x80000000 && p <= 0x80400000 - bytes && (p & 3) == 0;
}

Point read_point(uint8_t* rdram, gpr p) {
    float xyz[3];
    std::memcpy(xyz, &MEM_W(0, p), sizeof(xyz));
    return {xyz[0], xyz[1], xyz[2]};
}

Point position(uint8_t* rdram, uint32_t vertex) {
    const gpr p = kseg0(vertex);
    return {double(MEM_H(0, p)), double(MEM_H(2, p)), double(MEM_H(4, p))};
}

const Opacity* opacity(int texture) {
    struct Tile {
        bool tried = false;
        Opacity mask;
    };
    static Tile tiles[std::size(materials)];
    for (size_t i = 0; i < std::size(materials); ++i) {
        if (materials[i].id != texture) continue;
        Tile& tile = tiles[i];
        if (!tile.tried) {
            tile.tried = true;
            tile.mask.decode(materials[i], conker::menu_art::load_resource(texture));
        }
        return tile.mask.tile.id ? &tile.mask : nullptr;
    }
    return nullptr;
}

// RT64's extended position stream keeps the mask edges on the original
// plane. Integer Vtx positions alone can move an edge several screen pixels.
// Use separate scratch storage per graphics buffer above the game's 4 MiB.
constexpr uint32_t kScratch = 0x80700000;
constexpr uint32_t kStride = 0x40000;
constexpr uint32_t kListSize = kStride / 2;  // fixed panels, then moving panels
constexpr int kMaxVertices = 3584;
constexpr int kVertexBytes = 16 * kMaxVertices;
constexpr int kPointBytes = 12 * kMaxVertices;
constexpr int kCommands = kVertexBytes + kPointBytes;
constexpr int kSetupCommands = 10;
// Each n-gon needs a vertex load and n - 2 triangles. Allow for the
// material, state saves and restores, and a private 16-byte viewport.
static_assert(kCommands + 8 * (kMaxVertices + kSetupCommands + 20) + 16 <= kListSize);

struct ShadowList {
    uint32_t base, next = 0;
    int count = 0;
    bool overflow = false;
    gpr setup = 0;  // only moving panels need to reload the shadow material

    uint32_t viewport() const { return base + kListSize - 16; }

    void emit(uint8_t* rdram, uint32_t a, uint32_t b) {
        MEM_W(0, kseg0(next)) = a;
        MEM_W(4, kseg0(next)) = b;
        next += 8;
    }

    void polygon(uint8_t* rdram, const Polygon& poly, int n) {
        if (n < 3 || overflow) return;
        if (count + n > kMaxVertices) {
            overflow = true;
            return;
        }
        if (!count) {
            next = base + kCommands;
            emit(rdram, 0xE0525464, 0x10000064);  // RT64 enable extended GBI
            if (setup) {
                emit(rdram, 0x64000015, 0);  // push viewport
                emit(rdram, 0x64000019, 0);  // push other mode
                emit(rdram, 0x6400001B, 0);  // push combine
                emit(rdram, 0x64000029, 0);  // push geometry mode
                for (int i = 0; i < kSetupCommands; ++i) {
                    emit(rdram, MEM_W(8 * i, setup), i == 1 ? viewport() : MEM_W(8 * i + 4, setup));
                }
            }
            emit(rdram, 0x64000031, 1);           // gEXSetVertexSegment, positions
            emit(rdram, base + kVertexBytes, base);
        }
        emit(rdram, 0x01000000 | (n << 12) | (n << 1), base + count * 16);
        for (int i = 0; i < n; ++i, ++count) {
            const Vertex& v = poly[i];
            const gpr p = kseg0(base + count * 16);
            const float xyz[] = {float(v.position.x), float(v.position.y), float(v.position.z)};
            std::memcpy(&MEM_W(0, kseg0(base + kVertexBytes + count * 12)), xyz, sizeof(xyz));
            for (int j = 0; j < 3; ++j) MEM_H(2 * j, p) = std::clamp(std::lround(xyz[j]), -32768L, 32767L);
            MEM_H(6, p) = 0;
            MEM_H(8, p) = int16_t(std::round(v.s));
            MEM_H(10, p) = int16_t(std::round(v.t));
            MEM_W(12, p) = int(std::round(v.alpha));
        }
        for (int i = 1; i < n - 1; ++i) emit(rdram, 0x05000000 | (i << 9) | (2 * i + 2), 0);
    }

    uint32_t finish(uint8_t* rdram) {
        if (!count || overflow) return 0;
        emit(rdram, 0x64000031, 0);  // restore ordinary vertex loads
        emit(rdram, 0, 0);
        if (setup) {
            emit(rdram, 0xE7000000, 0);
            emit(rdram, 0x6400002A, 0);  // pop geometry mode
            emit(rdram, 0x6400001C, 0);  // pop combine
            emit(rdram, 0x6400001A, 0);  // pop other mode
            emit(rdram, 0x64000016, 0);  // pop viewport
        }
        emit(rdram, 0xE0525464, 0x20000000);
        // Repeat the command replaced by our call, keeping the game's
        // original list size. Props end in geometry cleanup, floors in sync.
        emit(rdram, setup ? 0xD9AFFDFF : 0xE7000000, 0);
        emit(rdram, 0xDF000000, 0);
        return base + kCommands;
    }
};

struct Panel {
    uint32_t vertices[3];   // static addresses, or byte offsets into the prop
    uint32_t model;         // the prop's original vertices with texture coordinates
    uint32_t transformed;   // pointer to the prop's world vertex base
    int texture;
};

struct Projection {
    bool active;
    Point caster, eye;
    std::array<Panel, 128> panels;
    size_t size;
    Point clipped[26];      // func_15185F24's vertex limit
    ShadowList list, props;
    uint32_t pending;
    // func_1518652C's bitset is on its stack and gone by the clipping pass.
    uint32_t mesh;
    std::array<uint32_t, 0x1760 / 32> receivers;
    int triangles;

    double clearance(uint8_t* rdram, Point point, double bottom) const {
        // Ignore overhead geometry. Allow one unit of rounding at the
        // feet and leave the same clearance for the biased projection.
        constexpr double margin = 1.0;
        double floor = bottom;
        for (int i = 0; i < triangles; i += 32) {
            for (uint32_t word = receivers[i / 32]; word; word &= word - 1) {
                const int index = i + std::countr_zero(word);
                if (index >= triangles) break;
                const gpr face = kseg0(mesh + 12 * index);
                const uint32_t a = MEM_W(0, face), b = MEM_W(4, face), c = MEM_W(8, face);
                if (!address_ok(a, 16) || !address_ok(b, 16) || !address_ok(c, 16)) continue;
                floor = ground_height(position(rdram, a), position(rdram, b), position(rdram, c),
                                      point, floor, caster.y + margin);
            }
        }
        return point.y - floor - margin;
    }

    bool add(uint8_t* rdram, uint32_t face, int texture, uint32_t model = 0, uint32_t transformed = 0,
             uint32_t model_bytes = 0) {
        if (size == panels.size() || !address_ok(face, 12)) return false;
        Panel panel{{}, model, transformed, texture};
        for (int j = 0; j < 3; ++j) {
            panel.vertices[j] = MEM_W(4 * j, kseg0(face));
            if (model) {
                if (panel.vertices[j] >= model_bytes || (panel.vertices[j] & 15)) return false;
            } else if (!address_ok(panel.vertices[j], 16)) {
                return false;
            }
        }
        if (!model && !same_side(position(rdram, panel.vertices[0]), position(rdram, panel.vertices[1]),
                                 position(rdram, panel.vertices[2]), caster, eye)) return false;
        panels[size++] = panel;
        return true;
    }

    const Panel* lookup(uint8_t* rdram, const uint32_t* world) const {
        for (size_t i = 0; i < size; ++i) {
            const auto& p = panels[i];
            const uint32_t base = p.transformed ? MEM_W(0, kseg0(p.transformed)) : 0;
            if (p.vertices[0] + base == world[0] && p.vertices[1] + base == world[1] &&
                p.vertices[2] + base == world[2]) return &p;
        }
        return nullptr;
    }
};

Projection projection;

void draw_triangle(uint8_t* rdram, ShadowList& list, const Opacity& mask, const PanelBounds& bounds,
                   const std::array<Vertex, 3>& tri) {
    auto [left, right] = std::minmax({tri[0].u, tri[1].u, tri[2].u});
    auto [top, bottom] = std::minmax({tri[0].v, tri[1].v, tri[2].v});
    if (left < -1024 || top < -1024 || right > 1024 || bottom > 1024) return;
    mask.rectangles(int(std::floor(left)), int(std::floor(top)), int(std::ceil(right)), int(std::ceil(bottom)),
        [&](double x0, double y0, double x1, double y1) {
            if (!bounds.trim(x0, y0, x1, y1)) return;
            Polygon polygon;
            const int n = intersect(tri, x0, y0, x1, y1, polygon);
            list.polygon(rdram, polygon, n);
        }, bounds.inset);
}

// Recover the barycentric coordinates of the clipped points from their
// light-space positions. The integer positions in the generated Vtx have
// already been truncated at each clipping plane.
void draw_panel(uint8_t* rdram, const Panel& panel, const uint32_t* world, gpr input, gpr output, const int32_t* ends) {
    const auto& p = projection;
    const Point a = position(rdram, world[0]), b = position(rdram, world[1]), c = position(rdram, world[2]);
    // Static faces were checked when the game built its bitset. A prop
    // only has world coordinates now, after the game's model transform.
    if (panel.model && (!p.props.setup || !same_side(a, b, c, p.caster, p.eye))) return;
    auto& list = panel.model ? projection.props : projection.list;
    const Opacity* mask = opacity(panel.texture);
    if (!mask) return;
    const Point origin = read_point(rdram, input);
    const Point e = read_point(rdram, input + 20) - origin, f = read_point(rdram, input + 40) - origin;
    const Point normal = e.cross(f);
    const double det = normal.dot(normal);
    if (!(det > 1e-9)) return;

    // Tile upper left is (256, 256). The moving models except the Bluff's
    // grille start half a texel later. Use the game's 0xffff texture scale.
    const double offset = panel.model && MEM_W(0, kseg0(kScene)) != 55 ? 256.0 : 255.5;
    Point uv[3];
    for (int j = 0; j < 3; ++j) {
        const gpr v = kseg0(panel.model + panel.vertices[j]);
        constexpr double scale = 65535.0 / (65536.0 * 32.0);
        uv[j] = {MEM_H(8, v) * scale - offset, MEM_H(10, v) * scale - offset, 0};
    }
    const PanelBounds bounds(uv, mask->tile, panel.model != 0);
    std::array<Vertex, 26> out;
    for (int j = 0; j < 4; ++j) {
        const int begin = ends[j], end = ends[j + 1];
        if (begin < 0 || end < begin || end > int(out.size())) return;
        for (int i = begin; i < end; ++i) {
            const Point h = p.clipped[i] - origin;
            const double u = h.cross(f).dot(normal) / det, v = e.cross(h).dot(normal) / det;
            if (!(u >= -0.001 && v >= -0.001 && u + v <= 1.001)) return;
            const Point tex = uv[0] + (uv[1] - uv[0]) * u + (uv[2] - uv[0]) * v;
            const gpr vertex = output + 16 * i;
            const Point pos = a + (b - a) * u + (c - a) * v;
            out[i] = {pos, tex.x, tex.y, double(MEM_H(8, vertex)), double(MEM_H(10, vertex)),
                      double(MEM_BU(15, vertex)), p.clearance(rdram, pos, panel_base(a, b, c, pos))};
        }
        for (int i = begin + 2; i < end; ++i) {
            draw_triangle(rdram, list, *mask, bounds, {out[begin], out[i - 1], out[i]});
        }
    }
}

}  // namespace

// At func_15186794's entry, which draws the projected shadows. Scene 64 keeps the light search off (its
// default, from func_151872B0, is on) while a cutscene plays.
extern "C" void conker_projected_shadow_light(uint8_t* rdram) {
    projection.pending = 0;
    if (MEM_W(0, kseg0(kScene)) != static_cast<int32_t>(kHeistScene)) {
        return;
    }
    MEM_W(0, kseg0(kNoPointLights)) = MEM_BU(0, kseg0(kCutscenePlaying)) == 1 ? 1 : 0;
}

// func_15184DF0 fits the 64x64 silhouette to the outermost bones each frame.
// A flick of the tail can therefore resample even the stationary feet. Give
// the standing idle (0x0F) room for the full cycle in either facing direction.
// Keep larger bounds during blends and leave the animated mesh alone.
extern "C" void conker_idle_shadow_bounds(uint8_t* rdram, recomp_context* ctx) {
    static const bool enabled = !conker::test_off("idle_shadow");
    const gpr actor = kseg0(kConker);
    if (!enabled || ctx->r17 != 0 || MEM_BU(0, kseg0(kMultiplayer)) || MEM_BU(0, kseg0(kCutscenePlaying)) ||
        uint32_t(MEM_W(0, kseg0(kStoryPlayer))) != kConker || MEM_BU(4, actor) != 0 || MEM_HU(0x84, actor) != 0x0F) {
        return;
    }

    // The padded idle reach exceeds 56 during a flick. Allow 60 horizontally
    // and 124 vertically at the normal 0.5 model scale.
    const float radius = 120.0f * std::bit_cast<float>(MEM_W(0x14C, actor));
    const float height = 248.0f * std::bit_cast<float>(MEM_W(0x150, actor));
    auto expand = [&](int offset, float minimum) {
        int32_t& bits = MEM_W(offset, ctx->r29);
        if (std::bit_cast<float>(bits) < minimum) bits = std::bit_cast<int32_t>(minimum);
    };
    expand(0xD8, radius);
    expand(0xD4, height);
    expand(0xD0, radius);
}

// One projection per caster. Only Conker in the single-player view gets
// masked fence shadows. Other passes retain the panel exclusion.
extern "C" void conker_shadow_begin(uint8_t* rdram, recomp_context* ctx) {
    // Another caster can reuse the silhouette buffer before the props draw.
    projection.props = {};
    projection.pending = 0;
    projection.active = false;
    projection.size = 0;
    projection.triangles = 0;
#ifdef CONKER_RENDERER_RT64
    static const bool enabled = fence_filter_enabled() && !conker::test_off("fence_projection");
    if (!enabled || uint32_t(MEM_W(0x74, ctx->r29)) != kConker || MEM_BU(0, kseg0(kMultiplayer))) return;
    if (!known_layout(MEM_W(0, kseg0(kScene)), MEM_W(0, kseg0(kLevelTriangles)))) return;
    const uint32_t view = MEM_W(0x31C, kseg0(kConker));
    if (!address_ok(view, 0x148)) return;
    projection.caster = read_point(rdram, kseg0(kConker + 0x14));
    projection.eye = read_point(rdram, kseg0(view + 0x13C));
    const uint32_t base = kScratch + kStride * (MEM_BU(0, kseg0(kFrameSet)) & 1);
    projection.list = {base};
    projection.props = {base + kListSize};
    projection.active = true;
#endif
}

// The static receiver bitset is local to func_1518652C. Keep a matching
// panel only when we can clip it before the game's regular triangle draw.
extern "C" void conker_shadow_fence(uint8_t* rdram, gpr receivers) {
    if (!fence_filter_enabled()) return;
    const int scene = MEM_W(0, kseg0(kScene)), count = MEM_W(0, kseg0(kLevelTriangles));
    int32_t* bits = &MEM_W(0, receivers);
    if (!projection.active) {
        filter_fences(scene, count, bits);
        return;
    }
    const uint32_t mesh = MEM_W(0, kseg0(kFaces));
    if (count > 0 && count <= int(projection.receivers.size()) * 32 && address_ok(mesh, count * 12)) {
        projection.mesh = mesh;
        projection.triangles = count;
        std::copy_n(bits, (count + 31) / 32, projection.receivers.begin());
    }
    filter_fences(scene, count, bits, [&](int i, int texture) {
        return projection.add(rdram, mesh + 12 * i, texture);
    });
}

// A moving gate has its UVs in the original model and its positions in
// a separate array, filled after this bounds check by func_150A44F0.
extern "C" void conker_shadow_prop(uint8_t* rdram, recomp_context* ctx) {
    if (ctx->r1 != 0 || !fence_filter_enabled()) return;
    const auto* prop = fence_prop(MEM_W(0, kseg0(kScene)), MEM_HU(0x54, ctx->r2), MEM_HU(0x56, ctx->r2));
    if (!prop) return;
    const uint32_t model = MEM_W(0x28, ctx->r2);
    const uint32_t model_bytes = 16 * MEM_HU(0x16, ctx->r2);
    const uint32_t transformed = MEM_W(0, kseg0(kPropVertices)) + uint32_t(ctx->r7) * 4;
    const uint32_t first = MEM_W(0, kseg0(kFaces)) + 12 * MEM_HU(0x58, ctx->r2);
    if (projection.active && model_bytes && address_ok(model, model_bytes) && address_ok(transformed, 4)) {
        const size_t before = projection.size;
        for (int i = 0; i < prop->triangles; ++i) {
            if (!projection.add(rdram, first + 12 * i, prop->texture, model, transformed, model_bytes)) break;
        }
        if (projection.size == before + prop->triangles) return;
        projection.size = before;
    }
    ctx->r1 = 1;  // use the game's out-of-bounds branch for the whole prop
}

extern "C" void conker_shadow_vertex(uint8_t* rdram, recomp_context* ctx) {
    if (!projection.size) return;
    const uint32_t i = (uint32_t(ctx->r3) - uint32_t(MEM_W(0x4A4, ctx->r29))) / 16;
    if (i < std::size(projection.clipped)) projection.clipped[i] = read_point(rdram, ctx->r2);
}

// func_15186794 has just emitted the material list, viewport, render
// mode and silhouette texture load. Reuse them for the late gate draw.
extern "C" void conker_shadow_setup(uint8_t* rdram, recomp_context* ctx) {
    if (!projection.active) return;
    const gpr setup = ctx->r16 - 8 * kSetupCommands;
    if (uint32_t(MEM_W(0, setup)) == 0xDE000000 && uint32_t(MEM_W(8, setup)) == 0xDC080008 &&
        uint32_t(MEM_W(24, setup)) == 0xFD900000 && uint32_t(MEM_W(28, setup)) == 0x800DE080) {
        projection.props.setup = setup;
    }
}

extern "C" void conker_shadow_polygon(uint8_t* rdram, recomp_context* ctx) {
    if (!projection.size) return;
    int32_t* ends = &MEM_W(0xFC, ctx->r29);
    if (!ends[4]) return;
    // fp is the last vertex index in this group of three 20-byte records.
    const gpr input = MEM_W(0x134, ctx->r29) + 20 * (ctx->r30 - 2);
    const uint32_t world[] = {uint32_t(MEM_W(12, input)), uint32_t(MEM_W(32, input)), uint32_t(MEM_W(52, input))};
    const Panel* panel = projection.lookup(rdram, world);
    if (!panel) return;
    if (address_ok(world[0], 16) && address_ok(world[1], 16) && address_ok(world[2], 16)) {
        draw_panel(rdram, *panel, world, input, ctx->r22, ends);
    }
    // The masked draw replaces this face. Leave no unmasked polygons and
    // consume no slots in the game's output vertex buffer.
    std::fill_n(ends, 5, 0);
}

extern "C" void conker_shadow_finish(uint8_t* rdram, recomp_context* ctx) {
    if (projection.active) {
        if (const uint32_t list = projection.list.finish(rdram)) {
            MEM_W(0, ctx->r16) = 0xDE000000;
            MEM_W(4, ctx->r16) = list;
        }
    }
    projection.active = false;
    projection.size = 0;
}

// The usual floor bias can put a gate shadow on Conker when he stands
// close to the bars. Use one depth step from the game's normal viewport.
extern "C" void conker_shadow_viewport(uint8_t* rdram, recomp_context* ctx) {
    auto& props = projection.props;
    if (!props.count || uint32_t(MEM_W(0, ctx->r2)) != 0xDC080008) return;
    const uint32_t view = MEM_W(4, ctx->r2);
    if (!address_ok(view, 16)) return;
    const gpr biased = kseg0(props.viewport());
    std::memcpy(&MEM_W(0, biased), &MEM_W(0, kseg0(view)), 16);
    MEM_H(12, biased) -= 1;
    projection.pending = props.finish(rdram);
}

// func_151135C4 draws the moving surfaces after shadows. Wait until
// the late prop pass has restored the identity model matrix.
extern "C" void conker_shadow_draw_props(uint8_t* rdram, recomp_context* ctx) {
    if (!projection.pending || MEM_W(0x48, ctx->r29) != 0) return;
    const uint32_t list = std::exchange(projection.pending, 0);
    const gpr cleanup = ctx->r18 - 8;
    if (uint32_t(MEM_W(0, cleanup)) != 0xD9AFFDFF || MEM_W(4, cleanup) != 0) return;
    MEM_W(0, cleanup) = 0xDE000000;
    MEM_W(4, cleanup) = list;
}
