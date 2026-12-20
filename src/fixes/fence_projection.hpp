// Geometry for the projected-shadow pass. The fence's own (u,v) and the game's
// silhouette (s,t) are independent. Keep both when clipping the latter to the former.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace conker::shadow {

struct Point {
    double x, y, z;
    Point operator+(Point b) const { return {x + b.x, y + b.y, z + b.z}; }
    Point operator-(Point b) const { return {x - b.x, y - b.y, z - b.z}; }
    Point operator*(double k) const { return {x * k, y * k, z * k}; }
    double dot(Point b) const { return x * b.x + y * b.y + z * b.z; }
    Point cross(Point b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
};

// Both windings of a two-sided panel give the same answer. Leave the panel
// unshadowed on the plane itself, including a small margin for camera jitter.
inline bool same_side(Point a, Point b, Point c, Point caster, Point eye) {
    const Point n = (b - a).cross(c - a);
    const double margin = 0.1 * std::sqrt(n.dot(n));
    const double actor = n.dot(caster - a), camera = n.dot(eye - a);
    if (!std::isfinite(actor) || !std::isfinite(camera)) return false;
    return (actor > margin && camera > margin) || (actor < -margin && camera < -margin);
}

// A post can end above the terrain. The two lower corners of a sloping
// panel need not have the same texture coordinate or world height. Follow
// the lower edge in XZ, leaving the diagonal of the upper triangle alone.
inline double panel_base(Point a, Point b, Point c, Point p) {
    if (a.y > b.y) std::swap(a, b);
    if (a.y > c.y) std::swap(a, c);
    if (b.y > c.y) std::swap(b, c);
    const Point edge{b.x - a.x, 0, b.z - a.z};
    const double length2 = edge.dot(edge);
    if (b.y - a.y >= c.y - b.y || length2 == 0) return a.y;
    const double t = std::clamp((p - a).dot(edge) / length2, 0.0, 1.0);
    return a.y + (b.y - a.y) * t;
}

// The game's depth bias can draw a buried fence post over the grass. Find
// the ground height at the projection, using only nearby floor triangles.
inline double ground_height(Point a, Point b, Point c, Point p, double lower, double upper) {
    const Point e = b - a, f = c - a, h = p - a;
    const Point normal = e.cross(f);
    if (normal.y == 0) return lower;
    const double u = h.cross(f).y / normal.y, v = e.cross(h).y / normal.y;
    if (u < 0 || v < 0 || u + v > 1) return lower;
    const double y = a.y + u * e.y + v * f.y;
    return y > lower && y <= upper ? y : lower;
}

enum class Address { wrap, clamp, mirror };

struct Material {
    int id, width, height;
    Address s = Address::wrap, t = Address::wrap;
};

inline constexpr Material materials[] = {
    { 272, 32, 32, Address::mirror, Address::mirror},
    { 279, 64, 64, Address::mirror, Address::mirror},
    { 286, 64, 32, Address::wrap, Address::clamp},
    {1831, 32, 32},
    {2247, 32, 32, Address::wrap, Address::clamp},
    {2248, 64, 32, Address::wrap, Address::clamp},
    {2735, 64, 64},
    {2851, 64, 64, Address::wrap, Address::clamp},
    {4160, 32, 32},
};

inline int address(int x, int size, Address mode) {
    if (mode == Address::clamp) return std::clamp(x, 0, size - 1);
    // The original tiles have power-of-two dimensions.
    if (mode == Address::mirror && (x & size)) x = ~x;
    return x & (size - 1);
}

struct Opacity {
    Material tile{};
    std::array<uint64_t, 64> rows{};

    // The nine US materials are CI4 (64x64) or CI8. Their RGBA16 palette follows
    // all mip levels. LoadBlock swaps the halves of each 8-byte word on odd rows.
    bool decode(Material m, std::span<const uint8_t> bytes) {
        tile = {};
        rows.fill(0);
        if ((m.width != 32 && m.width != 64) || (m.height != 32 && m.height != 64)) return false;
        const bool ci4 = m.width == 64 && m.height == 64;
        const size_t palette = ci4 ? 32 : 512;
        if (bytes.size() < size_t(m.width * m.height) / (ci4 ? 2 : 1) + palette) return false;
        tile = m;
        for (int y = 0; y < m.height; ++y) {
            for (int x = 0; x < m.width; ++x) {
                int i = (y * m.width + x) / (ci4 ? 2 : 1);
                int index = bytes[i ^ ((y & 1) * 4)];
                if (ci4) index = (x & 1) ? index & 15 : index >> 4;
                if (bytes[bytes.size() - palette + 2 * index + 1] & 1) rows[y] |= uint64_t{1} << x;
            }
        }
        return true;
    }

    // Merge equal scanlines and consecutive opaque texels. Inset exposed
    // edges to keep filtering and rounding out of the gaps. The narrow
    // strip between different rows uses their intersection.
    template <class Emit>
    void rectangles(int left, int top, int right, int bottom, Emit emit, double inset = 0.125) const {
        auto row = [&](int y) { return rows[address(y, tile.height, tile.t)]; };
        auto runs = [&](uint64_t bits, double y0, double y1) {
            if (!bits) return;
            auto solid = [&](int x) { return (bits >> address(x, tile.width, tile.s)) & 1; };
            for (int x = left; x < right;) {
                if (!solid(x)) {
                    ++x;
                    continue;
                }
                const int first = x++;
                while (x < right && solid(x)) ++x;
                emit(first + (solid(first - 1) ? 0.0 : inset), y0, x - (solid(x) ? 0.0 : inset), y1);
            }
        };
        for (int y = top; y < bottom;) {
            const int start = y;
            const uint64_t bits = row(y++);
            while (y < bottom && row(y) == bits) ++y;
            runs(bits & row(start - 1), start - inset, start + inset);
            runs(bits, start + inset, y - inset);
            if (y == bottom) runs(bits & row(y), y - inset, y + inset);
        }
    }
};

// Clamp and mirror can leave a solid texel extending to the edge of the
// actual geometry. Keep the shadow inside the mesh even there. The game
// rounds the transformed positions of moving props to whole world units.
struct PanelBounds {
    double left = -1024, top = -1024, right = 1024, bottom = 1024;
    double inset;

    PanelBounds(const Point (&uv)[3], const Material& tile, bool moving) : inset(moving ? 0.25 : 0.125) {
        if (moving) {
            // A swinging panel is rounded independently on X and Z. Leave
            // room for both errors at the joint with the fixed fence.
            constexpr double endInset = 0.625;
            left = std::min({uv[0].x, uv[1].x, uv[2].x}) + endInset;
            right = std::max({uv[0].x, uv[1].x, uv[2].x}) - endInset;
        }
        if (moving || tile.t == Address::clamp) {
            top = std::min({uv[0].y, uv[1].y, uv[2].y}) + 0.25;
            bottom = std::max({uv[0].y, uv[1].y, uv[2].y}) - 0.25;
        }
    }

    bool trim(double& x0, double& y0, double& x1, double& y1) const {
        x0 = std::max(x0, left);
        x1 = std::min(x1, right);
        y0 = std::max(y0, top);
        y1 = std::min(y1, bottom);
        return x0 < x1 && y0 < y1;
    }
};

struct Vertex {
    Point position;
    double u, v, s, t, alpha;
    double clearance = 1;

    Vertex towards(const Vertex& b, double f) const {
        return {position + (b.position - position) * f, u + (b.u - u) * f, v + (b.v - v) * f,
                s + (b.s - s) * f, t + (b.t - t) * f, alpha + (b.alpha - alpha) * f,
                clearance + (b.clearance - clearance) * f};
    }
};

// Intersect one shadow triangle with an opaque rectangle in fence texture
// space. Each clipping plane adds at most one vertex to a convex polygon.
using Polygon = std::array<Vertex, 8>;  // Three vertices plus the ground and four texture edges.
inline int intersect(const std::array<Vertex, 3>& triangle, double left, double top, double right, double bottom,
                     Polygon& result) {
    auto clip = [](std::span<const Vertex> in, Polygon& out, double Vertex::*axis, double edge, double side) {
        if (in.empty()) return 0;
        int count = 0;
        const Vertex* prev = &in.back();
        double a = (prev->*axis - edge) * side;
        for (const Vertex& vertex : in) {
            const double b = (vertex.*axis - edge) * side;
            if ((a > 0 && b < 0) || (a < 0 && b > 0)) out[count++] = prev->towards(vertex, a / (a - b));
            if (b >= 0) out[count++] = vertex;
            a = b;
            prev = &vertex;
        }
        return count;
    };
    Polygon temp;
    int n = clip(triangle, result, &Vertex::clearance, 0, 1);
    n = clip(std::span(result).first(n), temp, &Vertex::u, left, 1);
    n = clip(std::span(temp).first(n), result, &Vertex::u, right, -1);
    n = clip(std::span(result).first(n), temp, &Vertex::v, top, 1);
    return clip(std::span(temp).first(n), result, &Vertex::v, bottom, -1);
}

}  // namespace conker::shadow
