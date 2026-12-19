// What the game culls to its 4:3 view, culled to the widened view instead. Native helpers called
// from the [[patches.hook]] snippets in config/us.toml (func_1501B22C, func_1510B958, func_151408A4).
//
// Widened, the picture showed holes at its sides where the game had left out what lay past the
// edges of the 4:3 view: the green of the never-cleared frame buffer, or whatever was drawn there
// before (scene 41, looking down from the ledge at the fenced yard). Two geometry tests are
// worked out from a camera's horizontal field of view in degrees (camera struct
// *D_800BE628 + 0x180 * index, +0x74; the vertical one is +0x78):
//
// * func_1501B22C builds the left and right view planes (+0x88..+0x9C) from it, and the top and
//   bottom ones (+0xA4..+0xB4) from the vertical one. func_150A6360, a sphere-in-view test for
//   props and actors, is the only reader of those planes.
// * func_1510B958 turns it into an x scale, D_800D35E0 (D_800D35E4 for y), that func_150A6210,
//   func_150A5378 and func_150A50C0 multiply a view-space x by before comparing it with the depth.
//   This is the test that left out the level geometry.
//
// RT64 widens the view at the same height, so the vertical field of view is kept and the
// horizontal one is opened to the picture's rendered shape: tan(h/2) grows, and the x scale
// shrinks, by the ratio of the rendered shape to the picture's 292:216. A little more is added for
// the tests' coarse treatment of big spheres near the edges; culling a little wider than needed
// only draws a little more. In 4:3 these two geometry tests stay unchanged.
// CONKER_WIDESCREEN_CULLING=0 keeps the 4:3 width. Glows use their size at every aspect ratio.
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "recomp.h"
#include "enhancements/display_options/widescreen_culling.hpp"
#include "enhancements/switches.hpp"
#include "runtime/test_off.hpp"
#include "platform/display_mode.hpp"
#include "runtime/exact_math.hpp"
#include "runtime/snapshot.hpp"

namespace {

constexpr float kPictureAspect = float(conker::display::kPictureWidth) / conker::display::kPictureHeight;
constexpr float kMargin = 1.05f;
constexpr float kDegrees = 3.14159265358979f / 180.0f;
constexpr float kMaxFov = 170.0f;  // the planes stay in front of the camera

std::atomic<bool> g_culling{[] {
    const char* value = std::getenv("CONKER_WIDESCREEN_CULLING");
    return value == nullptr || value[0] != '0';
}()};  // the debug menu switches it

bool culling_enabled() { return g_culling.load(std::memory_order_relaxed); }

}  // namespace

// At 0x1501B264 in func_1501B22C, with the camera's horizontal field of view (degrees, from +0x74)
// loaded in $f4 just before it is halved and turned into the left and right planes' angle.
extern "C" void conker_widescreen_culling(uint8_t* /*rdram*/, recomp_context* ctx) {
    const float widening = conker::display::logic_aspect() / kPictureAspect;
    if (widening <= 1.0f || !culling_enabled()) {
        return;
    }
    const float fov = ctx->f4.fl;
    if (!(fov > 0.0f && fov < kMaxFov)) {
        return;
    }
    const float wide = 2.0f * conker::exact_math::atan(conker::exact_math::tan(fov * 0.5f * kDegrees) * widening * kMargin) / kDegrees;
    ctx->f4.fl = wide < kMaxFov ? wide : kMaxFov;
}

// At 0x1510B9A0 in func_1510B958, with the x scale in $f4 just before it is stored to D_800D35E0.
extern "C" void conker_widescreen_culling_scale(uint8_t* /*rdram*/, recomp_context* ctx) {
    const float widening = conker::display::logic_aspect() / kPictureAspect;
    if (widening <= 1.0f || !culling_enabled()) {
        return;
    }
    ctx->f4.fl /= widening * kMargin;
}

namespace {

float read_float(uint8_t* rdram, gpr base, int offset) {
    return std::bit_cast<float>(MEM_W(offset, base));
}

// func_151408A4 interpolates between two pairs of half-extents and scales both by +0x48.
struct GlowSize {
    float width;
    float height;
};

GlowSize glow_size(uint8_t* rdram, gpr effect) {
    const gpr glow = effect + 0x110;
    const float scale = std::abs(read_float(rdram, glow, 0x48));
    const auto extent = [&](int axis) {
        return scale * std::max(std::abs(read_float(rdram, glow, axis)), std::abs(read_float(rdram, glow, axis + 8)));
    };
    return {extent(0), extent(4)};
}

}  // namespace

// func_151408A4 rejects a glow when its projected centre crosses the original viewport.
// The hanging lanterns in Spooky still have much of their glow in view at that point.
// At the reject branch, keep the quad if its bounding sphere reaches the rendered view.
// The game still builds the vertices and applies its normal facing and distance fades.
extern "C" int conker_glow_overlaps_view(uint8_t* rdram, gpr sp, gpr camera, gpr effect) {
    // func_15144CEC must have projected the centre successfully before $v0 holds the camera.
    if (!MEM_W(0x88, sp)) {
        return 0;
    }

    const auto read = [rdram](gpr base, int offset) { return read_float(rdram, base, offset); };
    const auto [width, height] = glow_size(rdram, effect);
    const float inverse_w = read(sp, 0x8C);
    const float radius_sq = (width * width + height * height) * inverse_w * inverse_w;

    // Use the same view-projection matrix and pixel mapping as func_15144CEC. For each
    // missed edge, compare the centre's overshoot to the radius along that plane's normal.
    const gpr matrix = static_cast<int32_t>(0x800D9D10) + 0x40 * MEM_BU(0x11F, sp);
    const auto overlaps = [&](int axis, float widening) {
        const float delta = read(sp, 0x98 + axis) - read(camera, 0x34 + axis);
        const float half = read(camera, 0xC + axis);
        const float edge = half * widening;
        const float outside = std::abs(delta) - edge;
        if (outside <= 0.0f) return true;

        // Screen y runs downwards. The projection adds five pixels to each half-size.
        const float pixels = std::copysign(half + 5.0f, axis == 0 ? delta : -delta);
        float normal_sq = 0.0f;
        for (int row = 0; row < 0x30; row += 0x10) {
            const float component = pixels * read(matrix, row + axis) - edge * read(matrix, row + 12);
            normal_sq += component * component;
        }
        return outside * outside <= radius_sq * normal_sq;
    };
    if (!overlaps(0, conker::display::culling_widening()) || !overlaps(4, 1.0f)) {
        return 0;
    }

    // For depth-tested glows, 0x15140D24 and 0x15140D3C save these pixels for the next
    // frame. Outside the buffer, 0x151413E0 substitutes 0x7FFF, which can fade a visible
    // lantern to almost zero. Sample the nearest pixel in this view instead. The vertices
    // are built from the world position, so the glow itself stays anchored to the lamp.
    if (MEM_W(0x58, effect) & 0x10) {
        const auto clamp_sample = [&](int offset, int bounds) {
            const float low = read(camera, bounds);
            const float high = read(camera, bounds + 4) - 1.0f;
            if (low <= high) {
                MEM_W(offset, sp) = std::bit_cast<int32_t>(std::clamp(read(sp, offset), low, high));
            }
        };
        clamp_sample(0x98, 0x2C);
        clamp_sample(0x9C, 0x24);
    }
    return 1;
}

// The depth test compares a single pixel with the centre of a glow, often inside
// its fixture. In Gregg's close-up the swinging lantern's own face is up to 50
// world units nearer than its centre. The original fixed tolerance of 30 depth
// steps only covers a few world units there, so it fades out on every swing.
//
// For all depth-tested glows, allow half the shorter radius for the light source,
// capped at 56 world units so a large halo cannot see through distant scenery.
// At 0x15140D74, $f4 is clip Z / W and $f6 is 1 / W. Only the comparison uses
// this depth. The glow's vertices and the pixel sampled stay unchanged.
extern "C" void conker_glow_depth(uint8_t* rdram, recomp_context* ctx) {
    constexpr gpr planes = static_cast<int32_t>(0x800D9B1C);
    const float far_plane = read_float(rdram, planes, 0);
    const float near_plane = read_float(rdram, planes, 4);
    const float inverse_w = ctx->f6.fl;
    if (!(far_plane > near_plane && near_plane > 0.0f && inverse_w > 0.0f)) {
        return;
    }

    const auto [width, height] = glow_size(rdram, ctx->r16);
    const float bias = std::min(0.5f * std::min(width, height), 56.0f);
    if (!(bias > 0.0f)) {
        return;
    }

    // Perspective depth is A - B / W. Subtract the change from W to W - bias,
    // stopping at the near plane so the game's signed depth cannot wrap.
    const float b = 2.0f * near_plane * far_plane / (far_plane - near_plane);
    const float front_w = std::max(near_plane, 1.0f / inverse_w - bias);
    ctx->f4.fl = std::max(-1.0f, ctx->f4.fl - b * (1.0f / front_w - inverse_w));
}

// The tiled sky: func_15110CFC puts four vertices in a frame's vertex buffer (D_800DBE88) for each
// tile that passes func_150A6210, the x-scale test above. func_15000AD0 gives each buffer room for
// 0x130 vertices (0x1C0 with two views), enough for the tiles a 4:3 view keeps; widened, more pass,
// and the overflow ran into the next heap block (scene 6, entered from scene 41's tunnel, crashed in
// func_80004250 a frame later). Scene 6 measured 272 vertices in 4:3 and 316 in 16:9. With the
// wider culling the buffers get room for kSkyVertices, enough for a picture past 32:9, and a tile
// that would still not fit is left out, so a window of any shape cannot overflow them.
namespace {
constexpr int32_t kSkyVertices = 0x400;
// The most a real sky buffer holds: culling forces exactly kSkyVertices, and the game's own values are
// smaller (scene 6 measured ~300); this is generously above both. A snapshot's capacity past it is
// refused, since it is the only bound conker_sky_tile_fits has against overrunning the buffer.
constexpr int32_t kSkyMaxCapacity = 0x4000;
int32_t g_sky_capacity = 0;  // vertices per buffer, 0 when this scene has no tiled sky
// Native state the game's memory depends on, carried by a snapshot (runtime/snapshot.hpp). A hostile
// host's snapshot is untrusted, so the value is range-checked on load before it is believed.
const bool g_snapshot_fields = (conker::snapshot::add(
    "widescreen_culling.sky_capacity", &g_sky_capacity, sizeof(g_sky_capacity),
    [](const uint8_t* bytes) {
        int32_t value = 0;
        std::memcpy(&value, bytes, sizeof(value));
        return value >= 0 && value <= kSkyMaxCapacity;  // else not loaded: the guest replays from frame 1
    }), true);
}  // namespace

// At the start of func_15000AD0, which sets up a scene's sky.
extern "C" void conker_sky_vertices_reset(uint8_t* /*rdram*/, recomp_context* /*ctx*/) {
    g_sky_capacity = 0;
}

// At 0x15000B6C in func_15000AD0, with the vertices per buffer in $a0 before both buffers of each
// view are allocated (one block of $a0 * 32 bytes).
extern "C" void conker_sky_vertices(uint8_t* /*rdram*/, recomp_context* ctx) {
    int32_t vertices = static_cast<int32_t>(ctx->r4);
    if (culling_enabled() && vertices < kSkyVertices && !conker::test_off("sky_vertices")) {
        vertices = kSkyVertices;
        ctx->r4 = vertices;
    }
    g_sky_capacity = vertices;
}

// At 0x15111128 in func_15110CFC, after func_150A6210 ($v0, nonzero when the tile is in view). The
// buffer holds the vertices flushed so far (sp+0xD8) and the ones not yet flushed ($t4). With the fix
// off for a test (CONKER_TEST_OFF=sky_vertices) the tile is kept and the overrun only reported.
extern "C" void conker_sky_tile_fits(uint8_t* rdram, recomp_context* ctx) {
    if (ctx->r2 == 0 || g_sky_capacity == 0) {
        return;
    }
    const int32_t used = MEM_W(0xD8, ctx->r29) + static_cast<int32_t>(ctx->r12);
    if (used + 4 > g_sky_capacity) {
        if (conker::test_off("sky_vertices")) {
            static bool reported = false;
            if (!reported) {
                reported = true;
                std::printf("[conker] sky buffer overrun: %d vertices in a buffer of %d\n", used + 4, g_sky_capacity);
            }
            return;
        }
        ctx->r2 = 0;
    }
}

float conker::display::culling_widening() {
    const float widening = conker::display::logic_aspect() / kPictureAspect;
    return widening > 1.0f && culling_enabled() ? widening * kMargin : 1.0f;
}

conker::switches::Switch conker::switches::widescreen_culling() {
    return {"WIDESCREEN CULLING", culling_enabled, [](bool on) { g_culling.store(on); }};
}
