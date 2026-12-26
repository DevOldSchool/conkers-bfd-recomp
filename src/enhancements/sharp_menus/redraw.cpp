// The menus' pictures redrawn larger with clean edges. Enlarging alone leaves an edge soft, and
// Super-xBR leaves it uneven where the ROM's pixels step along it. This enlarges the picture, then
// repeats three steps: smooth it along its strokes, which straightens their edges; narrow each edge
// between the colours on its two sides; and correct it wherever its average over one of the ROM's
// pixels is no longer that pixel's colour, so shapes and shading stay Rare's. Slow changes of
// colour (the shading inside letters, a lit sign's glow) are not edges and are left smooth. The
// sharper text (src/enhancements/sharp_font/sharp_font.cpp) is made in the same way, as one solid
// shape a letter.
#include "enhancements/sharp_menus/menu_art.hpp"

#include <algorithm>
#include <cmath>

namespace conker::menu_art {

namespace {

// Lengths are in pixels of the enlarged picture, colours 0..1.
constexpr int kScale = kRedrawScale;
constexpr int kPad = 3;                    // the border repeated around the picture, in ROM pixels
constexpr int kRounds = 8;
constexpr int kDirectionRounds = 3;        // rounds between finding the strokes' and edges' directions again
constexpr float kCorrection = 0.6f;        // how much of the difference each round puts right
// A stroke is averaged over four pixels each way, weighted by a bell curve of deviation 2. Two
// samples each way do it: one taken between two pixels, nearer the heavier, reads both at once.
constexpr float kStrokeOffsets[2] = {1.4073f, 3.2942f};
constexpr float kStrokeWeights[2] = {0.3040f, 0.0939f};
constexpr float kStrokeCentre = 0.2042f;   // the pixel's own; with the four samples these add up to 1
constexpr float kStrokeBlur = 3.0f;        // how far around a pixel its stroke's direction is judged
constexpr float kEdgeBlur = 1.0f;          // the same for the edge it is on
constexpr float kGradientBlur = 0.75f;
constexpr float kEdgeReach = 2.0f;         // how far to each side an edge's two colours are taken
// What is an edge: a clear difference between its two sides, most of it within kEdgeReach. Of a
// steady ramp's change over kRampReach, 0.16 (squared) is within kEdgeReach.
constexpr float kRampReach = 5.0f;
constexpr float kLeastEdge = 1.0f / 512;   // too little of an edge to change a colour
constexpr int kFinishScale = 2;            // the finish is done this much larger again, to keep edges smooth
constexpr float kFinishBlur = 1.5f;        // kEdgeBlur at that size

struct Treatment {
    float smoothing;         // blur in every direction, each round
    float gain;              // how much narrower each round makes an edge
    float edge_share[2];     // the share of the change that is within kEdgeReach, squared: from no edge to a full one
    float edge_contrast[2];  // the same for the difference between its sides
    bool follow_edges;       // look for more edges as they get clearer
    int finish;              // extra sharpening at the end
};

const Treatment& treatment(Look look) {
    // Painted letters are flat fills inside bright rims, so even soft edges are sharpened, but only
    // strong ones: their shading has weak ones that would turn to blotches. A lit sign's glow
    // would get an outline that way.
    static constexpr Treatment kPainted = {0.3f, 2.2f, {0.15f, 0.35f}, {0.14f, 0.3f}, true, 4};
    static constexpr Treatment kGlowing = {0.4f, 1.6f, {0.25f, 0.5f}, {0.08f, 0.25f}, false, 2};
    static constexpr Treatment kPicture = {0.4f, 1.6f, {0.25f, 0.5f}, {0.08f, 0.25f}, false, 0};
    return look == Look::Painted ? kPainted : look == Look::Glowing ? kGlowing : kPicture;
}

// `Channels` values a pixel, interleaved.
template <int Channels>
struct Plane {
    int width = 0;
    int height = 0;
    std::vector<float> values;

    Plane(int w, int h) : width(w), height(h), values(size_t(w) * h * Channels) {}
    float* at(int x, int y) { return &values[(size_t(y) * width + x) * Channels]; }
    const float* at(int x, int y) const { return &values[(size_t(y) * width + x) * Channels]; }
    const float* clamped(int x, int y) const { return at(std::clamp(x, 0, width - 1), std::clamp(y, 0, height - 1)); }
};
using Colours = Plane<4>;  // premultiplied
using Scalars = Plane<1>;

struct Colour {
    float v[4];
};

// Between pixels, bilinear.
inline Colour sample(const Colours& plane, float x, float y) {
    x = std::min(std::max(x, 0.0f), float(plane.width - 1));
    y = std::min(std::max(y, 0.0f), float(plane.height - 1));
    const int left = std::min(int(x), plane.width - 2), above = std::min(int(y), plane.height - 2);
    const float across = x - float(left), down = y - float(above);
    const float* p = plane.at(left, above);
    const float* q = p + size_t(plane.width) * 4;
    const float p_left = (1 - across) * (1 - down), p_right = across * (1 - down);
    const float q_left = (1 - across) * down, q_right = across * down;
    Colour out;
    for (int k = 0; k < 4; k++) out.v[k] = p[k] * p_left + p[k + 4] * p_right + q[k] * q_left + q[k + 4] * q_right;
    return out;
}

template <int Channels>
Plane<Channels> blurred(const Plane<Channels>& plane, float sigma) {
    const int reach = int(3 * sigma + 0.5f);
    std::vector<float> weights(size_t(2 * reach + 1));
    float total = 0;
    for (int i = -reach; i <= reach; i++) total += weights[i + reach] = std::exp(-0.5f * float(i * i) / (sigma * sigma));
    for (float& weight : weights) weight /= total;

    Plane<Channels> rows(plane.width, plane.height), out(plane.width, plane.height);
    // A row with its first and last pixels repeated past its ends.
    std::vector<float> row(size_t(plane.width + 2 * reach) * Channels);
    for (int y = 0; y < plane.height; y++) {
        for (int i = 0; i < reach; i++) {
            std::copy_n(plane.at(0, y), Channels, &row[size_t(i) * Channels]);
            std::copy_n(plane.at(plane.width - 1, y), Channels, &row[size_t(reach + plane.width + i) * Channels]);
        }
        std::copy_n(plane.at(0, y), plane.width * Channels, &row[size_t(reach) * Channels]);
        float* to = rows.at(0, y);
        for (int i = 0; i <= 2 * reach; i++) {
            const float* from = &row[size_t(i) * Channels];
            const float weight = weights[i];
            for (int j = 0; j < plane.width * Channels; j++) to[j] += weight * from[j];
        }
    }
    for (int y = 0; y < plane.height; y++) {
        float* to = out.at(0, y);
        for (int i = -reach; i <= reach; i++) {
            const float* from = rows.at(0, std::clamp(y + i, 0, plane.height - 1));
            const float weight = weights[i + reach];
            for (int j = 0; j < plane.width * Channels; j++) to[j] += weight * from[j];
        }
    }
    return out;
}

// `scale` times larger, bicubic (Catmull-Rom), each pixel's colour at the centre of its block.
Colours enlarged(const Colours& plane, int scale) {
    auto weight = [](float d) {
        d = std::fabs(d);
        if (d < 1) return (1.5f * d - 2.5f) * d * d + 1;
        if (d < 2) return ((-0.5f * d + 2.5f) * d - 4) * d + 2;
        return 0.0f;
    };
    Colours rows(plane.width * scale, plane.height), out(plane.width * scale, plane.height * scale);
    for (int x = 0; x < rows.width; x++) {
        const float from = (float(x) + 0.5f) / float(scale) - 0.5f;
        const int first = int(std::floor(from)) - 1;
        for (int i = first; i < first + 4; i++) {
            const float w = weight(from - float(i));
            for (int y = 0; y < rows.height; y++)
                for (int k = 0; k < 4; k++) rows.at(x, y)[k] += w * plane.clamped(i, y)[k];
        }
    }
    for (int y = 0; y < out.height; y++) {
        const float from = (float(y) + 0.5f) / float(scale) - 0.5f;
        const int first = int(std::floor(from)) - 1;
        for (int i = first; i < first + 4; i++) {
            const float w = weight(from - float(i));
            const float* source = rows.clamped(0, i);
            float* to = out.at(0, y);
            for (int j = 0; j < out.width * 4; j++) to[j] += w * source[j];
        }
    }
    return out;
}

// `scale` times smaller, averaging. By kScale, the average over each of the ROM's pixels.
Colours reduced(const Colours& plane, int scale) {
    Colours out(plane.width / scale, plane.height / scale);
    const float share = 1.0f / float(scale * scale);
    for (int y = 0; y < plane.height; y++) {
        const float* from = plane.at(0, y);
        for (int x = 0; x < out.width; x++) {
            float* to = out.at(x, y / scale);
            for (int i = 0; i < scale; i++, from += 4)
                for (int k = 0; k < 4; k++) to[k] += share * from[k];
        }
    }
    return out;
}

// Which way colours change most around each pixel (a unit vector), and how much one way stands out:
// 0 where edges run every way (a corner, a flat area), 1 where they all run one way.
struct Direction {
    float x, y, certainty;
};

std::vector<Direction> find_directions(const Colours& plane, float blur) {
    const Colours soft = blurred(plane, kGradientBlur);
    Plane<3> tensor(plane.width, plane.height);  // xx, yy, xy
    for (int y = 0; y < plane.height; y++) {
        for (int x = 0; x < plane.width; x++) {
            const float *left = soft.clamped(x - 1, y), *right = soft.clamped(x + 1, y);
            const float *above = soft.clamped(x, y - 1), *below = soft.clamped(x, y + 1);
            float* t = tensor.at(x, y);
            for (int k = 0; k < 4; k++) {
                const float dx = (right[k] - left[k]) / 2, dy = (below[k] - above[k]) / 2;
                t[0] += dx * dx, t[1] += dy * dy, t[2] += dx * dy;
            }
        }
    }
    tensor = blurred(tensor, blur);
    std::vector<Direction> out(size_t(plane.width) * plane.height);
    for (size_t i = 0; i < out.size(); i++) {
        const float* t = &tensor.values[i * 3];
        const float difference = t[0] - t[1], cross = 2 * t[2];
        const float length = std::sqrt(difference * difference + cross * cross);
        if (length < 1e-9f) {
            out[i] = {1, 0, 0};
            continue;
        }
        // (difference, cross) points at twice the angle; halve it.
        const float x = std::sqrt(std::max(0.0f, (1 + difference / length) / 2));
        const float y = std::sqrt(std::max(0.0f, (1 - difference / length) / 2));
        out[i] = {x, cross < 0 ? -y : y, length / (t[0] + t[1] + 1e-6f)};
    }
    return out;
}

// Each pixel averaged with the ones before and after it along its stroke.
Colours smoothed(const Colours& plane, const std::vector<Direction>& strokes, float blur) {
    Colours out(plane.width, plane.height);
    for (int y = 0; y < plane.height; y++) {
        for (int x = 0; x < plane.width; x++) {
            const Direction& across = strokes[size_t(y) * plane.width + x];
            const float dx = -across.y * across.certainty, dy = across.x * across.certainty;
            float* to = out.at(x, y);
            if (across.certainty < 0.01f) {  // every sample would be the pixel itself
                std::copy_n(plane.at(x, y), 4, to);
                continue;
            }
            for (int k = 0; k < 4; k++) to[k] = kStrokeCentre * plane.at(x, y)[k];
            for (int i = 0; i < 2; i++) {
                const float ox = dx * kStrokeOffsets[i], oy = dy * kStrokeOffsets[i];
                const Colour a = sample(plane, float(x) + ox, float(y) + oy);
                const Colour b = sample(plane, float(x) - ox, float(y) - oy);
                for (int k = 0; k < 4; k++) to[k] += kStrokeWeights[i] * (a.v[k] + b.v[k]);
            }
        }
    }
    return blurred(out, blur);
}

// The change of colour across a pixel, `reach` to each side, squared.
float change_across(const Colours& plane, int x, int y, const Direction& across, float reach) {
    const Colour a = sample(plane, float(x) - across.x * reach, float(y) - across.y * reach);
    const Colour b = sample(plane, float(x) + across.x * reach, float(y) + across.y * reach);
    float sum = 0;
    for (int k = 0; k < 4; k++) sum += (b.v[k] - a.v[k]) * (b.v[k] - a.v[k]);
    return sum;
}

float ramp(float value, const float (&from_to)[2]) {
    const float t = std::clamp((value - from_to[0]) / (from_to[1] - from_to[0]), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// How much each pixel of the enlarged picture is on an edge, 0..1.
Scalars find_edges(const Colours& plane, const std::vector<Direction>& directions, const Treatment& how) {
    Scalars out(plane.width, plane.height);
    for (int y = 0; y < plane.height; y++) {
        for (int x = 0; x < plane.width; x++) {
            const Direction& across = directions[size_t(y) * plane.width + x];
            const float across_edge = change_across(plane, x, y, across, kEdgeReach);
            if (across_edge <= how.edge_contrast[0] * how.edge_contrast[0]) continue;  // the last ramp is 0
            const float across_ramp = change_across(plane, x, y, across, kRampReach);
            *out.at(x, y) = ramp(across_edge / (across_ramp + 1e-4f), how.edge_share) *
                            ramp(std::sqrt(across_edge), how.edge_contrast);
        }
    }
    return blurred(out, 1.0f);
}

// Each pixel on an edge moved towards the colour of the side it is nearer to.
Colours sharpened(const Colours& plane, const Scalars& edges, const std::vector<Direction>& directions, float gain) {
    Colours out = plane;
    for (int y = 0; y < plane.height; y++) {
        for (int x = 0; x < plane.width; x++) {
            const float edge = *edges.at(x, y);
            if (edge < kLeastEdge) continue;
            const Direction& across = directions[size_t(y) * plane.width + x];
            const Colour a = sample(plane, float(x) - across.x * kEdgeReach, float(y) - across.y * kEdgeReach);
            const Colour b = sample(plane, float(x) + across.x * kEdgeReach, float(y) + across.y * kEdgeReach);
            float* to = out.at(x, y);
            float along = 0, whole = 1e-5f;
            for (int k = 0; k < 4; k++) {
                const float d = b.v[k] - a.v[k];
                along += (to[k] - a.v[k]) * d;
                whole += d * d;
            }
            const float place = along / whole;  // 0 at one side's colour, 1 at the other's
            const float moved = std::clamp((place - 0.5f) * gain + 0.5f, 0.0f, 1.0f) - std::clamp(place, 0.0f, 1.0f);
            for (int k = 0; k < 4; k++) to[k] += (b.v[k] - a.v[k]) * moved * edge;
        }
    }
    return out;
}

Image redraw_whole(const Image& image, const Treatment& how) {
    Colours rom(image.width + 2 * kPad, image.height + 2 * kPad);
    for (int y = 0; y < rom.height; y++) {
        for (int x = 0; x < rom.width; x++) {
            const float* p = image.at(std::clamp(x - kPad, 0, image.width - 1), std::clamp(y - kPad, 0, image.height - 1));
            for (int k = 0; k < 4; k++) rom.at(x, y)[k] = p[k] / 255.0f;
        }
    }

    Colours large = enlarged(rom, kScale);
    Scalars edges = find_edges(large, find_directions(large, kEdgeBlur), how);
    std::vector<Direction> strokes = find_directions(large, kStrokeBlur);
    large = smoothed(large, strokes, how.smoothing);
    std::vector<Direction> across_edges = find_directions(large, kEdgeBlur);
    large = sharpened(large, edges, across_edges, how.gain);
    for (int round = 1; round <= kRounds; round++) {
        Colours missing = reduced(large, kScale);
        for (size_t i = 0; i < missing.values.size(); i++) missing.values[i] = rom.values[i] - missing.values[i];
        const Colours correction = enlarged(missing, kScale);
        for (size_t i = 0; i < large.values.size(); i++) large.values[i] += kCorrection * correction.values[i];
        const bool look_again = round % kDirectionRounds == 0;
        if (look_again) strokes = find_directions(large, kStrokeBlur);
        large = smoothed(large, strokes, how.smoothing);
        if (look_again) across_edges = find_directions(large, kEdgeBlur);
        if (look_again && how.follow_edges) {
            const Scalars now = find_edges(large, across_edges, how);
            for (size_t i = 0; i < edges.values.size(); i++) edges.values[i] = std::max(edges.values[i], now.values[i]);
        }
        large = sharpened(large, edges, across_edges, how.gain);
    }
    if (how.finish > 0) {
        Colours finished = enlarged(large, kFinishScale);
        Scalars finished_edges(finished.width, finished.height);
        for (int y = 0; y < finished.height; y++) {
            for (int x = 0; x < finished.width; x++) *finished_edges.at(x, y) = *edges.at(x / kFinishScale, y / kFinishScale);
        }
        across_edges = find_directions(finished, kFinishBlur);
        for (int i = 0; i < how.finish; i++) finished = sharpened(finished, finished_edges, across_edges, how.gain);
        large = reduced(finished, kFinishScale);
    }

    Image out(image.width * kScale, image.height * kScale);
    for (int y = 0; y < out.height; y++) {
        for (int x = 0; x < out.width; x++) {
            const float* from = large.at(x + kPad * kScale, y + kPad * kScale);
            float* to = out.at(x, y);
            to[3] = std::clamp(from[3], 0.0f, 1.0f) * 255.0f;
            for (int k = 0; k < 3; k++) to[k] = std::clamp(from[k] * 255.0f, 0.0f, to[3]);
        }
    }
    return out;
}

} // namespace

Image redraw(const Image& image, Look look) {
    // Many signs leave much of their tiles empty: only the part with something in it is worked on.
    const Box used = opaque_box(image, 0);
    Image out(image.width * kScale, image.height * kScale);
    if (used.x1 == 0) return out;
    const Box box = {std::max(used.x0 - kPad, 0), std::min(used.x1 + kPad, image.width),
                     std::max(used.y0 - kPad, 0), std::min(used.y1 + kPad, image.height)};
    Image part(box.x1 - box.x0, box.y1 - box.y0);
    for (int y = 0; y < part.height; y++) std::copy_n(image.at(box.x0, box.y0 + y), part.width * 4, part.at(0, y));
    const Image large = redraw_whole(part, treatment(look));
    for (int y = 0; y < large.height; y++) {
        std::copy_n(large.at(0, y), large.width * 4, out.at(box.x0 * kScale, box.y0 * kScale + y));
    }
    return out;
}

} // namespace conker::menu_art
