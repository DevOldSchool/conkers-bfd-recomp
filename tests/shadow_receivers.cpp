// Exercise the game's bit numbering, including the edges of a 32-triangle word.
// No ROM, generated code or renderer is needed.
#include "fixes/fence_projection.hpp"
#include "fixes/shadow_receivers.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <limits>
#include <vector>

namespace {
using namespace conker::shadow;

void check_sides() {
    // A slanted fence on x + 2z = 0. Check both windings and move the
    // camera and actor independently across the plane.
    const Point a{8, 8, -4}, b{-8, 6, 4}, c{8, 0, -4};
    const Point conker{2, 1, -3}, camera{0, 11, 15}, other{-3, 9, -12};
    assert(!same_side(a, b, c, conker, camera));
    assert(!same_side(c, b, a, conker, camera));
    assert(same_side(a, b, c, conker, other));
    assert(same_side(c, b, a, conker, other));
    assert(same_side(a, b, c, {2, 1, 3}, camera));
    assert(!same_side(a, b, c, {2, 1, 3}, other));
    assert(!same_side(a, b, c, conker, a));
    assert(!same_side(a, b, c, c, camera));
    assert(!same_side(a, a, c, conker, other));
    assert(!same_side(a, b, c, conker, {std::numeric_limits<double>::infinity(), 0, 0}));

    // Rotate a gate through ninety degrees with the actor and eye held still.
    const Point feet{2, 0, 3}, eye{-2, 1, 2};
    assert(same_side({}, {1, 0, 0}, {0, 1, 0}, feet, eye));
    assert(!same_side({}, {0, 0, 1}, {0, 1, 0}, feet, eye));
    assert(!same_side({}, {1, 0, 0}, {0, 1, 0}, feet, {1, 2, 0.01}));
}

void check_opacity() {
    auto known = [](int id) {
        return std::count_if(std::begin(materials), std::end(materials), [=](Material m) { return m.id == id; }) == 1;
    };
    for (const Fence& f : fences) assert(known(f.texture));
    for (const FenceProp& f : fence_props) assert(known(f.texture));
    assert(address(-1, 32, Address::wrap) == 31);
    assert(address(32, 32, Address::mirror) == 31);
    assert(address(31, 32, Address::mirror) == 31);
    assert(address(-2, 32, Address::mirror) == 1);
    assert(address(-2, 32, Address::clamp) == 0);
    assert(address(34, 32, Address::clamp) == 31);

    for (Material tile : materials) {
        const int w = tile.width, h = tile.height;
        const bool ci4 = w * h == 4096;
        const int palette = (ci4 ? 32 : 512);
        const int image = ci4 ? 2048 : w * h;
        std::vector<uint8_t> resource(image + 384 + palette);
        resource[image + 384 + 3] = 1;  // palette entry 1 is opaque
        // Three opaque texels in a corner, including odd-row and nibble cases.
        resource[0] = ci4 ? 0x11 : 1;
        if (!ci4) resource[1] = 1;
        resource[(ci4 ? w / 2 : w) + 4] = ci4 ? 0x10 : 1;
        Opacity mask;
        assert(!mask.decode(tile, std::span(resource).first(image)));
        assert(mask.decode(tile, resource));
        assert(mask.rows[0] == 3 && mask.rows[1] == 1 && mask.rows[2] == 0);
        // Each tile repeats, mirrors or clamps according to its own addressing.
        // No transparent texel may be touched by a rectangle, even partially.
        std::vector<int> hits((w + 4) * (h + 4));
        mask.rectangles(-2, -2, w + 2, h + 2, [&](double x0, double y0, double x1, double y1) {
            for (int y = std::max(-2, int(std::floor(y0))); y < std::min(h + 2, int(std::ceil(y1))); ++y) {
                for (int x = int(std::floor(x0)); x < int(std::ceil(x1)); ++x) {
                    assert(mask.rows[address(y, h, tile.t)] & (uint64_t{1} << address(x, w, tile.s)));
                    if (x0 <= x + 0.5 && x + 0.5 < x1 && y0 <= y + 0.5 && y + 0.5 < y1)
                        ++hits[(y + 2) * (w + 4) + x + 2];
                }
            }
        });
        for (int y = -2; y < h + 2; ++y) {
            for (int x = -2; x < w + 2; ++x) {
                int expected = (mask.rows[address(y, h, tile.t)] >> address(x, w, tile.s)) & 1;
                assert(hits[(y + 2) * (w + 4) + x + 2] == expected);
            }
        }
        assert(!mask.decode(tile, {}));
        assert(!mask.tile.id && !mask.rows[0]);
    }
}

void check_clipping() {
    // A slope under a post, the opposite winding, a vertical face and a roof.
    const Point a{0, 0, 0}, b{10, 5, 0}, c{0, 0, 10}, query{4, 8, 2};
    assert(ground_height(a, b, c, query, -1, 5) == 2);
    assert(ground_height(c, b, a, query, -1, 5) == 2);
    assert(ground_height(a, b, c, {8, 0, 8}, -1, 5) == -1);
    assert(ground_height(a, b, c, query, -1, 1) == -1);
    assert(ground_height(a, {0, 10, 0}, c, query, -1, 5) == -1);

    // The base rises five units over a ten-unit horizontal run.
    // The upper triangle's diagonal is not a second bottom edge.
    const Point low{0, 10, 0}, high{6, 15, -8}, top{6, 40, -8};
    const Point middle{3, 12, -4};
    assert(panel_base(low, high, top, middle) == 12.5);
    assert(panel_base(top, high, low, middle) == 12.5);
    assert(panel_base(high, low, top, high) == 15);
    assert(panel_base(low, {-1, 35, -1}, top, middle) == 10);
    assert(panel_base(low, low, top, middle) == 10);

    // The bottom of a gate cuts through an opaque post. The
    // mirrored texture alone would allow the shadow to extend past it.
    const Point uv[] = {{0, 32, 0}, {64, 32, 0}, {0, 3.125, 0}};
    const PanelBounds gate(uv, {272, 32, 32, Address::mirror, Address::mirror}, true);
    double x0 = -1, y0 = 3, x1 = 1, y1 = 4;
    assert(gate.trim(x0, y0, x1, y1));
    assert(x0 == 0.625 && y0 == 3.375 && x1 == 1 && y1 == 4);
    y1 = 3.25;
    assert(!gate.trim(x0, y0, x1, y1));
    x0 = 63.5;
    x1 = 64;
    y1 = 20;
    assert(!gate.trim(x0, y0, x1, y1));
    const PanelBounds rail(uv, {2247, 32, 32, Address::wrap, Address::clamp}, false);
    x0 = -1;
    x1 = 1;
    y0 = 31;
    y1 = 33;
    assert(rail.trim(x0, y0, x1, y1));
    assert(x0 == -1 && y1 == 31.75);

    const std::array<Vertex, 3> tri{{
        {{0, 0, 5}, 0, 0, 0, 0, 10},
        {{4, 0, 5}, 4, 0, 40, 0, 50},
        {{0, 4, 5}, 0, 4, 0, 80, 50},
    }};
    Polygon result;
    assert(intersect(tri, 3, 3, 4, 4, result) == 0);
    assert(intersect(tri, 0, 0, 4, 4, result) == 3);
    auto buried = tri;
    buried[0].clearance = -1;
    assert(intersect(buried, 0, 0, 4, 4, result) == 4);
    for (int i = 0; i < 4; ++i) assert(result[i].u + result[i].v >= 2);
    buried[1].clearance = buried[2].clearance = -1;
    assert(intersect(buried, 0, 0, 4, 4, result) == 0);
    const int n = intersect(tri, 1, 1, 2, 2, result);
    assert(n == 4);
    for (int i = 0; i < n; ++i) {
        const Vertex& v = result[i];
        assert(v.u >= 1 && v.u <= 2 && v.v >= 1 && v.v <= 2);
        assert(v.position.x == v.u && v.position.y == v.v && v.position.z == 5);
        assert(std::abs(v.s - 10 * v.u) < 1e-10 && std::abs(v.t - 20 * v.v) < 1e-10);
        assert(std::abs(v.alpha - (10 + 10 * (v.u + v.v))) < 1e-10);
    }
}
}  // namespace

int main() {
    check_sides();
    check_opacity();
    check_clipping();
    using namespace conker::shadow;
    constexpr int bits = 0x1760;
    using Set = std::array<int32_t, bits / 32>;

    for (const Fence& run : fences) {
        assert(known_layout(run.scene, run.triangles));
        assert(!known_layout(run.scene, run.triangles + 1));
        assert(run.first >= 0 && run.count > 0 && run.first + run.count <= run.triangles);
        assert(run.triangles <= bits);
        for (const int32_t pattern : {-1, 0, 0x55555555, ~0x55555555}) {
            Set original;
            original.fill(pattern);
            Set filtered = original;
            filter_fences(run.scene, run.triangles, filtered.data());
            for (int i = 0; i < bits; ++i) {
                bool fence = false;
                for (const Fence& other : fences) {
                    if (other.scene == run.scene && i >= other.first && i < other.first + other.count) {
                        fence = true;
                    }
                }
                const uint32_t mask = 1u << (i % 32);
                assert((filtered[i / 32] & mask) == (fence ? 0u : (pattern & mask)));
            }
            Set wrong_layout = original;
            filter_fences(run.scene, run.triangles + 1, wrong_layout.data());
            assert(wrong_layout == original);
        }
    }

    // Independent checks on the two reported panels, the floor beside them and
    // other geometry that shares a material. Unknown scenes keep every bit.
    Set all;
    all.fill(-1);
    Set level = all;
    filter_fences(41, 2293, level.data());
    assert(level[34] == 0x1FFF && level[35] == 0 && level[36] == -2);
    assert(level[1256 / 32] == -1);
    level = {};
    level[35] = 0xF00;  // Game selected faces 1128 through 1131.
    int visited = 0;
    filter_fences(41, 2293, level.data(), [&](int index, int texture) {
        assert(texture == 2247 && index == 1128 + visited);
        ++visited;
        return index >= 1129;
    });
    assert(visited == 4 && level[35] == 0xE00);
    level = all;
    filter_fences(65, 2724, level.data());
    assert(static_cast<uint32_t>(level[43]) == ~(3u << 23));  // separate grille, triangles 1399 and 1400
    assert(level[72] == 1 && level[73] == -2);
    level = all;
    filter_fences(12, 2959, level.data());
    assert(level[2120 / 32] == -1);  // same grille texture on sloping lamp bowls
    level = all;
    filter_fences(64, 2293, level.data());
    assert(level == all);

    for (const FenceProp& prop : fence_props) {
        const uint16_t model = 0x8000 | prop.segment;
        assert(fence_prop(prop.scene, model, prop.triangles) == &prop);
        assert(!fence_prop(prop.scene, prop.segment, prop.triangles));  // shared model
        assert(!fence_prop(prop.scene, model, prop.triangles + 1));     // different layout
        assert(!fence_prop(64, model, prop.triangles));                 // unrelated scene
    }
    assert(fence_prop(41, 0x8016, 4));    // gate
    assert(!fence_prop(12, 0x8016, 4));   // same segment number, different level
    assert(fence_prop(12, 0x800D, 4));
    assert(!fence_prop(44, 0x800C, 6));   // horizontal grates
    assert(!fence_prop(0, 0x800F, 12));
}
