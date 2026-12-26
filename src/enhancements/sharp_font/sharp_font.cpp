// The game's text font is 95 grayscale RLE glyphs at ROM 0x40F10..0x42450. At boot func_15015920
// walks them and func_15015A38 decodes each into its own I8 buffer: a zero row above and below the
// glyph, a zero column at its left, rows padded to a multiple of 8 bytes and odd rows word-swapped
// for TMEM. A glyph is drawn by loading its buffer to TMEM 0 as it is, so each glyph is one texture
// with a stable RT64 hash. Upscaled by RT64, their soft one-texel edges blur.
//
// This redraws each glyph eight times larger as a solid shape with clean edges. A glyph's grey edge
// texels say how much of each texel its strokes cover, so the shape is found by trial: enlarge the
// glyph, smooth it along its strokes, cut it to a solid shape, see how much of each texel that
// covers, and correct where it differs from the ROM's glyph. The result goes to RT64 as a texture
// pack in memory, keyed by the hash RT64 computes for each glyph (TMEMHasher). The game draws each
// glyph a little short of its edges; src/platform/font_rects.cpp widens those rectangles so the
// sharper glyphs are not cut off.
//
// CONKER_DUMP_SHARP_FONT=<dir> writes the pack's files to <dir>, to edit by hand and load from
// conker-recomp-data/texture_packs. Packs in conker-recomp-data/texture_packs load after this one
// and win where they replace the same glyphs.
// CONKER_SHARP_FONT=0 leaves the font as it is.
#include "enhancements/sharp_font/sharp_font.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "hle/rt64_application.h"
#include "common/rt64_filesystem.h"
#include "common/rt64_load_types.h"
#include "common/rt64_tmem_hasher.h"
#include "platform/memory_pack.hpp"

namespace conker::sharp_font {

namespace {

constexpr uint32_t kFontStart = 0x40F10;
constexpr uint32_t kFontEnd = 0x42450;
constexpr int kScale = 8;  // RT64 loads PNGs without mipmaps; 8 suits pictures drawn at 5x to 10x
constexpr int kWorkScale = 4;  // the shape is found at half the size, for speed: it is smooth, so nothing is lost
constexpr int kPad = 3;        // empty texels around a glyph, so its outer edges are found like the others
constexpr int kFull = 240;     // the font's brightest intensity

struct Glyph {
    int width = 0;   // source width + 1: the columns the game advances over
    int stride = 0;  // row length in the glyph's buffer
    int rows = 0;    // rows sampled: the zero row above and the glyph's own
    int extra = 0;   // record byte 2: added to the advance
    int top = 0;     // record byte 3: below the line's top
    std::vector<uint8_t> image;  // stride x rows intensities, without the TMEM word swap
};

// Decodes every record as func_15015A38 does.
std::vector<Glyph> decode(std::span<const uint8_t> rom) {
    std::vector<Glyph> glyphs;
    if (rom.size() < kFontEnd) {
        return glyphs;
    }
    uint32_t cursor = kFontStart;
    while (cursor + 0xF < kFontEnd) {
        const uint8_t* record = rom.data() + cursor;
        const uint32_t size = (uint32_t(record[4]) << 24) | (uint32_t(record[5]) << 16) | (uint32_t(record[6]) << 8) | record[7];
        Glyph glyph;
        glyph.width = record[0] + 1;
        const int height = record[1] + 1;
        glyph.stride = (glyph.width + 7) & ~7;
        glyph.rows = height + 1;
        glyph.extra = record[2];
        glyph.top = record[3];
        glyph.image.assign(size_t(glyph.stride) * glyph.rows, 0);
        uint32_t offset = 8;
        for (int y = 1; y <= height; y++) {
            for (int x = 1; x < glyph.width;) {
                if (cursor + offset >= kFontEnd) {
                    return {};
                }
                const uint8_t packed = record[offset++];
                const int run = (packed & 0xF) + 1;
                for (int i = 0; i < run && x + i < glyph.stride; i++) {
                    glyph.image[size_t(y) * glyph.stride + x + i] = packed & 0xF0;
                }
                x += run;
            }
        }
        glyphs.push_back(std::move(glyph));
        if (size == 0) {
            return {};
        }
        cursor += size;
    }
    return glyphs;
}

// RT64's hash for a glyph's draw: its buffer in TMEM 0, I 8-bit, stride x rows texels.
uint64_t hash(const Glyph& glyph) {
    std::vector<uint8_t> tmem(4096, 0);
    for (int y = 0; y < glyph.rows; y++) {
        const int swap = (y & 1) ? 4 : 0;
        for (int x = 0; x < glyph.stride; x++) {
            tmem[size_t(y) * glyph.stride + x] = glyph.image[size_t(y) * glyph.stride + (x ^ swap)];
        }
    }
    RT64::LoadTile tile{};
    tile.fmt = 4;  // G_IM_FMT_I
    tile.siz = 1;  // G_IM_SIZ_8b
    tile.line = uint16_t(glyph.stride / 8);
    return RT64::TMEMHasher::hash(tmem.data(), tile, uint16_t(glyph.stride), uint16_t(glyph.rows), 0,
                                  RT64::TMEMHasher::CurrentHashVersion);
}

// --- Finding a glyph's shape ---------------------------------------------------------------------

// Lengths below are in pixels at kWorkScale. The values are the ones that came closest to a set of
// glyphs redrawn by hand.
constexpr int kRounds = 8;               // corrections made
constexpr int kDirectionRounds = 3;      // rounds between looking again at which way the strokes run: slow, and they barely turn
constexpr float kCorrection = 0.6f;      // how much of the difference each round puts right
constexpr float kEdge = 0.4f;            // the level the shape is cut at
constexpr float kEdgeSoftness = 0.25f;   // the levels its edge fades over
constexpr float kStrokeStep = 1.0f;      // spacing of the samples averaged along a stroke
constexpr int kStrokeSamples = 4;        // and how many each way
constexpr float kDirectionBlur = 4.0f;   // how far around a pixel its stroke's direction is judged
constexpr float kGradientBlur = 0.75f;
constexpr float kSmoothing = 0.5f;       // blur in every direction, each round

struct Plane {
    int width = 0;
    int height = 0;
    std::vector<float> values;

    Plane(int w, int h) : width(w), height(h), values(size_t(w) * h) {}
    float& at(int x, int y) { return values[size_t(y) * width + x]; }
    float at(int x, int y) const { return values[size_t(y) * width + x]; }
    float clamped(int x, int y) const { return at(std::clamp(x, 0, width - 1), std::clamp(y, 0, height - 1)); }

    // Between pixels, bilinear.
    float sample(float x, float y) const {
        x = std::clamp(x, 0.0f, float(width - 1));
        y = std::clamp(y, 0.0f, float(height - 1));
        const int left = std::min(int(x), width - 2), above = std::min(int(y), height - 2);
        const float across = x - float(left), down = y - float(above);
        return (at(left, above) * (1 - across) + at(left + 1, above) * across) * (1 - down) +
               (at(left, above + 1) * (1 - across) + at(left + 1, above + 1) * across) * down;
    }
};

Plane blurred(const Plane& plane, float sigma) {
    const int reach = int(3 * sigma + 0.5f);
    std::vector<float> weights(size_t(2 * reach + 1));
    float total = 0;
    for (int i = -reach; i <= reach; i++) total += weights[i + reach] = std::exp(-0.5f * float(i * i) / (sigma * sigma));
    for (float& weight : weights) weight /= total;

    // Empty beyond the edges, as the space around a glyph is.
    Plane rows(plane.width, plane.height), out(plane.width, plane.height);
    for (int y = 0; y < plane.height; y++)
        for (int x = 0; x < plane.width; x++)
            for (int i = std::max(-reach, -x); i <= std::min(reach, plane.width - 1 - x); i++)
                rows.at(x, y) += weights[i + reach] * plane.at(x + i, y);
    for (int y = 0; y < plane.height; y++)
        for (int i = std::max(-reach, -y); i <= std::min(reach, plane.height - 1 - y); i++)
            for (int x = 0; x < plane.width; x++) out.at(x, y) += weights[i + reach] * rows.at(x, y + i);
    return out;
}

// `scale` times larger, bicubic (Catmull-Rom), each pixel's value at the centre of its block.
Plane enlarged(const Plane& plane, int scale) {
    auto weight = [](float d) {
        d = std::fabs(d);
        if (d < 1) return (1.5f * d - 2.5f) * d * d + 1;
        if (d < 2) return ((-0.5f * d + 2.5f) * d - 4) * d + 2;
        return 0.0f;
    };
    Plane rows(plane.width * scale, plane.height), out(plane.width * scale, plane.height * scale);
    for (int x = 0; x < rows.width; x++) {
        const float from = (float(x) + 0.5f) / float(scale) - 0.5f;
        const int first = int(std::floor(from)) - 1;
        for (int i = first; i < first + 4; i++)
            for (int y = 0; y < rows.height; y++) rows.at(x, y) += weight(from - float(i)) * plane.clamped(i, y);
    }
    for (int y = 0; y < out.height; y++) {
        const float from = (float(y) + 0.5f) / float(scale) - 0.5f;
        const int first = int(std::floor(from)) - 1;
        for (int i = first; i < first + 4; i++)
            for (int x = 0; x < out.width; x++) out.at(x, y) += weight(from - float(i)) * rows.clamped(x, i);
    }
    return out;
}

// The step along each pixel's stroke, shorter where no one direction stands out (a corner, a dot).
struct Strokes {
    Plane dx;
    Plane dy;
};

Strokes find_strokes(const Plane& plane) {
    const Plane soft = blurred(plane, kGradientBlur);
    Plane xx(plane.width, plane.height), yy = xx, xy = xx;
    for (int y = 0; y < plane.height; y++) {
        for (int x = 0; x < plane.width; x++) {
            const float dx = (soft.clamped(x + 1, y) - soft.clamped(x - 1, y)) / 2;
            const float dy = (soft.clamped(x, y + 1) - soft.clamped(x, y - 1)) / 2;
            xx.at(x, y) = dx * dx;
            yy.at(x, y) = dy * dy;
            xy.at(x, y) = dx * dy;
        }
    }
    xx = blurred(xx, kDirectionBlur);
    yy = blurred(yy, kDirectionBlur);
    xy = blurred(xy, kDirectionBlur);

    Strokes strokes{Plane(plane.width, plane.height), Plane(plane.width, plane.height)};
    for (int y = 0; y < plane.height; y++) {
        for (int x = 0; x < plane.width; x++) {
            const float difference = xx.at(x, y) - yy.at(x, y), cross = 2 * xy.at(x, y);
            // 0 where edges run every way, 1 where they all run one way.
            const float certainty = std::sqrt(difference * difference + cross * cross) / (xx.at(x, y) + yy.at(x, y) + 1e-6f);
            // Across the strongest gradient is along the stroke.
            const float angle = 0.5f * std::atan2(cross, difference) + 1.5707963f;
            strokes.dx.at(x, y) = std::cos(angle) * certainty * kStrokeStep;
            strokes.dy.at(x, y) = std::sin(angle) * certainty * kStrokeStep;
        }
    }
    return strokes;
}

// Each pixel averaged with the ones before and after it along its stroke, which straightens the
// stroke's edges without rounding it off.
Plane smoothed(const Plane& plane, const Strokes& strokes) {
    float weights[kStrokeSamples + 1];
    float total = 0;
    for (int i = 0; i <= kStrokeSamples; i++) {
        weights[i] = std::exp(-0.125f * float(i * i));
        total += i == 0 ? weights[i] : 2 * weights[i];
    }
    Plane out(plane.width, plane.height);
    for (int y = 0; y < plane.height; y++) {
        for (int x = 0; x < plane.width; x++) {
            const float dx = strokes.dx.at(x, y), dy = strokes.dy.at(x, y);
            float sum = weights[0] * plane.at(x, y);
            for (int i = 1; i <= kStrokeSamples; i++)
                sum += weights[i] * (plane.sample(float(x) + dx * float(i), float(y) + dy * float(i)) +
                                     plane.sample(float(x) - dx * float(i), float(y) - dy * float(i)));
            out.at(x, y) = sum / total;
        }
    }
    return blurred(out, kSmoothing);
}

float cut(float level) {
    return std::clamp((level - kEdge) / kEdgeSoftness + 0.5f, 0.0f, 1.0f);
}

// How much of each of the ROM glyph's texels the shape cut from `levels` covers.
Plane coverage(const Plane& levels) {
    Plane out(levels.width / kWorkScale, levels.height / kWorkScale);
    for (int y = 0; y < levels.height; y++)
        for (int x = 0; x < levels.width; x++)
            out.at(x / kWorkScale, y / kWorkScale) += cut(levels.at(x, y)) / float(kWorkScale * kWorkScale);
    return out;
}

// The glyph kScale times larger as RGBA, white with its shape as alpha. The colour stops at the
// font's own brightest intensity, as in the original, where it is also the alpha.
std::vector<uint8_t> enlarge(const Glyph& glyph, int& out_width, int& out_height) {
    Plane texels(glyph.stride + 2 * kPad, glyph.rows + 2 * kPad);
    for (int y = 0; y < glyph.rows; y++)
        for (int x = 0; x < glyph.stride; x++)
            texels.at(x + kPad, y + kPad) = float(glyph.image[size_t(y) * glyph.stride + x]) / float(kFull);

    Plane levels = enlarged(texels, kWorkScale);
    Strokes strokes = find_strokes(levels);
    levels = smoothed(levels, strokes);
    for (int round = 1; round <= kRounds; round++) {
        Plane missing = coverage(levels);
        for (size_t i = 0; i < missing.values.size(); i++) missing.values[i] = texels.values[i] - missing.values[i];
        const Plane correction = enlarged(missing, kWorkScale);
        for (size_t i = 0; i < levels.values.size(); i++) levels.values[i] += kCorrection * correction.values[i];
        if (round % kDirectionRounds == 0) strokes = find_strokes(levels);
        levels = smoothed(levels, strokes);
    }
    levels = enlarged(levels, kScale / kWorkScale);

    out_width = glyph.stride * kScale;
    out_height = glyph.rows * kScale;
    const int edge = kPad * kScale;
    std::vector<uint8_t> rgba(size_t(out_width) * out_height * 4);
    for (int y = 0; y < out_height; y++) {
        for (int x = 0; x < out_width; x++) {
            const uint8_t alpha = uint8_t(std::lround(cut(levels.at(x + edge, y + edge)) * 255));
            uint8_t* px = &rgba[(size_t(y) * out_width + x) * 4];
            px[0] = px[1] = px[2] = std::min(alpha, uint8_t(kFull));
            px[3] = alpha;
        }
    }
    return rgba;
}

} // namespace

bool enabled() {
    const char* value = std::getenv("CONKER_SHARP_FONT");
    return value == nullptr || std::string(value) != "0";
}

void dump_pack(const RT64::FileSystem& pack) {
    const char* dir = std::getenv("CONKER_DUMP_SHARP_FONT");
    if (dir == nullptr || dir[0] == '\0') {
        return;
    }
    memory_pack::write_files(pack, dir);
    std::printf("[conker] sharp font written to %s\n", dir);
}

std::shared_ptr<RT64::FileSystem> make_pack(std::span<const uint8_t> rom) {
    const std::vector<Glyph> glyphs = decode(rom);
    if (glyphs.size() != 95) {
        std::fprintf(stderr, "[conker] sharp font: %zu glyphs in the ROM's font, expected 95; left as it is\n", glyphs.size());
        return nullptr;
    }
    auto pack = std::make_shared<memory_pack::Pack>();
    for (size_t i = 0; i < glyphs.size(); i++) {
        int width = 0, height = 0;
        const std::vector<uint8_t> rgba = enlarge(glyphs[i], width, height);
        char name[32];
        std::snprintf(name, sizeof(name), "font/glyph_%02zu.png", i);
        // "half": the shape is centred on the ROM's texels, unlike the sharper menus' Super-xBR.
        pack->add(name, hash(glyphs[i]), memory_pack::Pack::encode_png(width, height, rgba.data()), "half");
    }
    pack->finish();
    return pack;
}

std::vector<LargeGlyph> large_glyphs(std::span<const uint8_t> rom) {
    const std::vector<Glyph> glyphs = decode(rom);
    std::vector<LargeGlyph> out;
    if (glyphs.size() != 95) {
        return out;
    }
    for (const Glyph& glyph : glyphs) {
        int width = 0, height = 0;
        const std::vector<uint8_t> rgba = enlarge(glyph, width, height);
        LargeGlyph large;
        large.width = glyph.width;
        large.height = glyph.rows - 1;
        large.top = glyph.top;
        large.advance = glyph.width + glyph.extra - 1;  // as func_150428D4 lays text out
        large.scale = kScale;
        const int w = large.width * kScale, h = large.height * kScale;
        large.alpha.resize(size_t(w) * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) large.alpha[size_t(y) * w + x] = rgba[(size_t(y + kScale) * width + x) * 4 + 3];
        out.push_back(std::move(large));
    }
    return out;
}

} // namespace conker::sharp_font
