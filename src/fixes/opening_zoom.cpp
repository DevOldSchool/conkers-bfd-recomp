// The three new-game credit cards are tiled pictures. func_150F5420 centres them at (146, 100)
// and func_1509629C draws columns of 32x64 tiles. Each shares two texels with its neighbour,
// so the picture advances by 30x62. The game rounds each edge down to a whole pixel and backs
// the texture up by the fraction. At high resolution this can sample past the shared border,
// and rounding the viewport separately from the texture makes the joins crawl as the card grows.
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fixes/exact_rects.hpp"

namespace {

constexpr int kTileBytes = 9 * 8;  // six texture setup commands, TEXRECT and its two halves
constexpr int kRectOffset = 6 * 8;

struct Span {
    int first, last;  // quarter pixels
    int origin;       // 10.5 texels
    int step;         // 5.10 texels per pixel
};

// Round the shared boundary once. At that position both tiles must sample the same point in
// the overlap. The tile starts at texel 256 (SETTILESIZE), with one border texel on each side.
// Filtering blends texels 0 and 1 at the first edge and the last two at the other edge.
bool make_spans(Span* spans, int count, int stride, float centre, float scale) {
    if (!(scale >= 0.25f && scale <= 2.0f) || !std::isfinite(centre)) {
        return false;
    }
    int previous = 0, previous_offset = 0;
    for (int i = 0; i <= count; i++) {
        const float edge = centre + (i - count * 0.5f) * stride * scale;
        if (!(edge >= 0 && edge <= 1023)) {
            return false;
        }
        const int quarter = std::lround(edge * 4);
        const int offset = std::lround((quarter * 0.25f - edge) * 32 / scale);
        if (i > 0) {
            // Fit the step to the two rounded texture coordinates. The next tile starts at
            // this one's end less the stride, even when their screen widths differ.
            const int distance = stride * 32 + offset - previous_offset;
            const int step = std::lround(distance * 128.0f / (quarter - previous));
            spans[i - 1] = {previous, quarter, 256 * 32 + 16 + previous_offset, step};
        }
        previous = quarter;
        previous_offset = offset;
    }
    return true;
}

}  // namespace

// func_15169A48 after func_1509629C: $s0 still holds the effect and $v0 points past its tiles.
extern "C" void conker_opening_zoom(uint8_t* rdram, recomp_context* ctx, gpr start) {
    const gpr effect = ctx->r16;
    const uint32_t image = MEM_W(0x10, effect);
    if (image != 0x80091930 && image != 0x8009193C && image != 0x80091948) {
        return;
    }
    const int columns = image == 0x80091948 ? 8 : 9;
    const int rows = image == 0x80091948 ? 3 : 2;
    const int bytes = columns * rows * kTileBytes;
    if (ctx->r2 - start != bytes || RDRAM_OFFSET(start) + bytes + 16 > 0x800000) {
        return;
    }
    for (gpr rect = start + kRectOffset; rect < ctx->r2; rect += kTileBytes) {
        if (MEM_BU(0, rect) != 0xE4 || MEM_BU(8, rect) != 0xE1 || MEM_BU(16, rect) != 0xF1) {
            return;
        }
    }

    Span x[9], y[3];
    if (!make_spans(x, columns, 30, std::bit_cast<float>(MEM_W(0x2C, effect)), MEM_H(0x38, effect) / 4096.0f) ||
        !make_spans(y, rows, 62, std::bit_cast<float>(MEM_W(0x30, effect)), MEM_H(0x3A, effect) / 4096.0f)) {
        return;
    }

    // Use exact viewports and filter minified HD tiles just for this card. The thin gold
    // strokes shimmer when a pixel spans several replacement texels (rt64-filtered-rects.patch).
    std::memmove(&MEM_W(8, start), &MEM_W(0, start), bytes);
    gpr rect = conker::write_exact_rects(rdram, start, conker::ExactRects::FilterHD) + kRectOffset;
    for (int col = 0; col < columns; col++) {
        for (int row = 0; row < rows; row++, rect += kTileBytes) {
            MEM_W(0, rect) = static_cast<int32_t>(0xE4000000u | (x[col].last << 12) | y[row].last);
            MEM_W(4, rect) = (x[col].first << 12) | y[row].first;
            MEM_W(12, rect) = (x[col].origin << 16) | y[row].origin;
            MEM_W(20, rect) = (x[col].step << 16) | y[row].step;
        }
    }
    ctx->r2 = conker::write_exact_rects(rdram, ctx->r2 + 8, conker::ExactRects::Off);
}
