// Smooths the zoom of "FOR MATURE AUDIENCES ONLY", the first boot screen. Native helpers called from
// the [[patches.hook]] snippets for func_151EBB50 and func_15043384 in config/us.toml.
//
// func_151EBB50 grows the text from 0.75 to 1.5 times its size over its first 135 ticks, a smooth
// float scale, and queues it centred (text flag 1) at x 148. On the console (checked against the
// Angrylion emulator) and under RT64 the zoom still jerks, for three reasons:
//
// * func_15043384 centres a text by moving its x left by half its width in whole N64 pixels (the
//   width truncated after scaling, halved with a shift, kept in the node's s16 x), so the line
//   shifts sideways by up to a pixel as it grows. Here that node is drawn from its exact left edge
//   instead: its integer centre less half its exact scaled width.
// * func_150417AC places each glyph's TEXRECT in quarter pixels from a float x, but the RDP fills
//   whole pixels and starts the texture at the first pixel it fills, and RT64 does the same, so every
//   letter moves in steps of a whole N64 pixel (about 3 pixels of a 960-pixel-wide window), each at
//   its own moment, and the gaps between letters open and close. Here each texture is placed at the
//   glyph's float x (noted before func_150417AC truncates it): its box starts on the whole pixel at
//   or left of it, with s moved back by the fraction. Vertically the game already does this: a box
//   starts on the whole pixel above the glyph's top and its t starts the texture where the exact top
//   needs it. Each box also reaches past its texture on the right and the bottom, and RT64 draws the
//   node's boxes cut exactly where their clamped textures end (rt64-exact-rects.patch, turned on by a
//   no-op around the node): RT64 otherwise ends a box on a whole pixel, and the F, R, T, L and Y, which
//   have ink in their last column, flickered as that column was repeated or cut off by a different
//   amount every frame. Without the patch the boxes are drawn as the RDP would.
// * The game keeps the line's top still, so as the text grows it also slides down. Here the line
//   grows about its middle instead, ending where the game puts it at the zoom's last size.
//
// The font's F, M, T, E and C are a row taller than its other capitals, so they stand a little
// above their neighbours at every size; that is the font, not the zoom.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include "recomp.h"

namespace {

// A text node (Game70200TextNode in the decomp).
constexpr int kNodeScale = 0x04;  // f32
constexpr int kNodeX = 0x08;      // s16, already moved left by half the truncated width
constexpr int kNodeFlags = 0x0C;  // 1: centred
constexpr int kNodeKind = 0x0D;   // 0 for text
constexpr uint8_t kCentred = 1;

constexpr uint32_t kQueuedScale = 0x800CBD80;  // D_800CBD80: the scale the next queued text gets
constexpr float kLastScale = 1.5f;             // func_151EBB50's scale once the zoom is over

// func_150417AC writes each glyph as G_TEXRECT (ulx, uly, lrx, lry in quarter pixels), then
// G_RDPHALF_1 with s, t (10.5) and G_RDPHALF_2 with dsdx, dtdy (5.10), 8 bytes each, after a
// SETTILESIZE for the glyph's texture whenever its size changes.
constexpr uint32_t kTexRect = 0xE4;
constexpr uint32_t kHalf1 = 0xE1;
constexpr uint32_t kHalf2 = 0xF1;
constexpr uint32_t kSetTileSize = 0xF2;
constexpr int kMaxCommands = 4096;
constexpr int kMaxGlyphs = 128;  // the shadow's and the text's

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

// The zoomed text queued and not drawn yet, by its scale. Only the game thread touches these.
bool g_queued = false;
float g_scale = 0.0f;
// The node being drawn is the zoomed text: its unscaled width from func_150428D4, where its glyphs
// start in the display list (0 until the first func_150417AC call for it), and whether it has a
// shadow (a pixel right of and below it, drawn first).
bool g_drawing = false;
int32_t g_width = 0;
gpr g_list = 0;
bool g_shadow = false;
// Each of the node's glyphs' exact left edge, in drawing order.
float g_left[kMaxGlyphs];
int g_lefts = 0;

float read_float(uint8_t* rdram, int offset, gpr base) {
    return std::bit_cast<float>(static_cast<uint32_t>(MEM_W(offset, base)));
}

gpr as_gpr(float value) { return static_cast<gpr>(static_cast<int32_t>(std::bit_cast<uint32_t>(value))); }

uint32_t word(uint8_t* rdram, gpr address) { return static_cast<uint32_t>(MEM_W(0, address)); }

// G_SPNOOP with RT64_EXACT_RECTS (rt64-exact-rects.patch): RT64 draws textured rects at their exact
// edges until it is turned off. Returns the display list past it.
constexpr uint32_t kExactRects = 0xE03C7A11;
gpr write_exact_rects(uint8_t* rdram, gpr list, bool on) {
    MEM_W(0, list) = static_cast<int32_t>(kExactRects);
    MEM_W(4, list) = on ? 1 : 0;
    return list + 8;
}

// A glyph's TEXRECT in the node's display list, and where its texture starts and ends, in pixels.
struct Glyph {
    gpr rect;
    float top;
    float bottom;
    uint32_t columns;
};

// Lines the node's glyphs up as the game meant them, and grows the line about its middle: every
// glyph moves down by as much as the line's middle (its textures' highest top and lowest bottom,
// which grow with the scale) is above where it is at the zoom's last size, so the last frame is
// the game's own. Each rectangle then starts on a whole pixel, left and top, with its texture
// moved by the rest.
void align_glyphs(uint8_t* rdram, gpr start, gpr end, float scale, float line_top) {
    if (end <= start || end - start > kMaxCommands * 8 || scale <= 0.0f) {
        return;
    }
    Glyph glyphs[kMaxGlyphs];
    int count = 0;
    uint32_t rows = 0;     // the tile's height in texels, from the last SETTILESIZE
    uint32_t columns = 0;  // and its width
    for (gpr command = start; command + 24 <= end && count < kMaxGlyphs; command += 8) {
        const uint32_t w0 = word(rdram, command);
        if ((w0 >> 24) == kSetTileSize) {
            rows = ((word(rdram, command + 4) & 0xFFF) >> 2) + 1;
            columns = (((word(rdram, command + 4) >> 12) & 0xFFF) >> 2) + 1;
            continue;
        }
        if ((w0 >> 24) != kTexRect || (word(rdram, command + 8) >> 24) != kHalf1 ||
            (word(rdram, command + 16) >> 24) != kHalf2) {
            continue;
        }
        const int32_t t = static_cast<int16_t>(word(rdram, command + 12) & 0xFFFF);
        const int32_t dtdy = static_cast<int16_t>(word(rdram, command + 20) & 0xFFFF);
        if (dtdy > 0) {
            const float pixels_per_row = 1024.0f / static_cast<float>(dtdy);
            const float uly = static_cast<float>(word(rdram, command + 4) & 0xFFF) / 4.0f;
            const float top = uly - static_cast<float>(t) / 32.0f * pixels_per_row;
            glyphs[count++] = {command, top, top + static_cast<float>(rows) * pixels_per_row, columns};
        }
        command += 16;
    }
    if (count == 0) {
        return;
    }
    float highest = glyphs[0].top;
    float lowest = glyphs[0].bottom;
    for (int i = 1; i < count; i++) {
        highest = std::min(highest, glyphs[i].top);
        lowest = std::max(lowest, glyphs[i].bottom);
    }
    const float middle = (highest + lowest) / 2.0f - line_top;  // grows with the scale
    const float drop = middle * (kLastScale / scale - 1.0f);

    for (int i = 0; i < count; i++) {
        const gpr rect = glyphs[i].rect;
        const uint32_t w0 = word(rdram, rect);
        const uint32_t w1 = word(rdram, rect + 4);
        const uint32_t st = word(rdram, rect + 12);
        const uint32_t steps = word(rdram, rect + 20);
        const int32_t dsdx = static_cast<int16_t>(steps >> 16);
        const int32_t dtdy = static_cast<int16_t>(steps & 0xFFFF);
        const uint32_t ulx = (w1 >> 12) & 0xFFF;
        const uint32_t uly = w1 & 0xFFF;
        const uint32_t lry = w0 & 0xFFF;
        // The texture's exact left edge, before func_150417AC truncated it to quarter pixels.
        const float left = i < g_lefts ? g_left[i] : static_cast<float>(ulx) / 4.0f;
        const int32_t column = static_cast<int32_t>(std::floor(left));
        // The box moves down by the drop's whole pixels from its whole top and the texture by the rest.
        const float top = static_cast<float>(uly) / 4.0f + drop;
        const int32_t row = static_cast<int32_t>(std::floor(top));
        const int32_t down = row * 4 - static_cast<int32_t>(uly);  // quarter pixels
        const int32_t new_uly = static_cast<int32_t>(uly) + down;
        // The box reaches at least to where the texture ends (each glyph's last row is empty), so
        // moving the texture by part of a row never cuts off its lowest row.
        const int32_t texture_end = static_cast<int32_t>(std::ceil(glyphs[i].bottom + drop)) * 4;
        const int32_t new_lry = std::max(static_cast<int32_t>(lry) + down, texture_end);
        // s is 10.5 and dsdx 5.10 per pixel, so a step times pixels is / 32.
        const int32_t s = static_cast<int16_t>(st >> 16) -
                          static_cast<int32_t>(std::lround((left - static_cast<float>(column)) * dsdx / 32.0f));
        const int32_t t = static_cast<int16_t>(st & 0xFFFF) -
                          static_cast<int32_t>(std::lround((top - static_cast<float>(row)) * dtdy / 32.0f));
        // The box reaches past where the texture ends on the right too; RT64 cuts it there exactly
        // (rt64-exact-rects.patch). Without that the last column of the F, R, T, L and Y, which have ink
        // in it, repeats into the box's last pixel or is cut off, by a different amount every frame.
        uint32_t lrx = (w0 >> 12) & 0xFFF;
        if (dsdx > 0) {
            const float texture_right = left + static_cast<float>(glyphs[i].columns) * 1024.0f / static_cast<float>(dsdx);
            lrx = std::max(lrx, static_cast<uint32_t>(std::ceil(texture_right)) * 4);
        }
        if (s < INT16_MIN || t < INT16_MIN || new_uly < 0 || new_lry > 0xFFF || column < 0 ||
            column * 4 > static_cast<int32_t>(ulx) + 4 || lrx > 0xFFF) {
            continue;
        }
        MEM_W(0, rect) = static_cast<int32_t>((w0 & 0xFF000000u) | (lrx << 12) | static_cast<uint32_t>(new_lry));
        MEM_W(4, rect) = static_cast<int32_t>((w1 & 0xFF000000u) | (static_cast<uint32_t>(column * 4) << 12) |
                                              static_cast<uint32_t>(new_uly));
        MEM_W(12, rect) = static_cast<int32_t>((static_cast<uint32_t>(s & 0xFFFF) << 16) | static_cast<uint32_t>(t & 0xFFFF));
    }
}

}  // namespace

// func_151EBB50, as it queues the zoomed text (its scale is set).
extern "C" void conker_mature_zoom_queue(uint8_t* rdram, recomp_context*) {
    g_queued = true;
    g_scale = read_float(rdram, 0, kseg0(kQueuedScale));
}

// func_15043384, after func_150428D4 has measured a node: $s0 the node, its width at 0xE4($sp).
extern "C" void conker_mature_zoom_measured(uint8_t* rdram, recomp_context* ctx) {
    const gpr node = ctx->r16;
    g_drawing = g_queued && MEM_BU(kNodeKind, node) == 0 && MEM_BU(kNodeFlags, node) == kCentred &&
                read_float(rdram, kNodeScale, node) == g_scale;
    g_list = 0;
    if (g_drawing) {
        g_queued = false;
        g_width = MEM_W(0xE4, ctx->r29);
    }
}

// func_15043384, at each func_150417AC call for the node (its shadow, `shadow` 1 pixel to the
// right and down, then the text): $a0 the display list, $a1 the float x the game passes.
extern "C" void conker_mature_zoom_draw(uint8_t* rdram, recomp_context* ctx, int shadow) {
    const gpr node = ctx->r16;
    if (!g_drawing || MEM_BU(kNodeFlags, node) != kCentred) {
        return;
    }
    if (g_list == 0) {
        // RT64 draws the node's rects at their exact edges (rt64-exact-rects.patch).
        ctx->r4 = write_exact_rects(rdram, ctx->r4, true);
        g_list = ctx->r4;
        g_shadow = shadow != 0;
        g_lefts = 0;
    }
    const float scale = read_float(rdram, kNodeScale, node);
    const float width = static_cast<float>(g_width) * scale;
    const int32_t truncated = static_cast<int32_t>(width);
    const float centre = static_cast<float>(MEM_H(kNodeX, node) + (truncated >> 1));
    ctx->r5 = as_gpr(centre - width / 2.0f + static_cast<float>(shadow));
}

// func_150417AC, as it turns a glyph's left edge ($f20, pixels) into quarter pixels for its TEXRECT.
extern "C" void conker_mature_zoom_glyph_left(uint8_t*, recomp_context* ctx) {
    if (g_drawing && g_list != 0 && g_lefts < kMaxGlyphs) {
        g_left[g_lefts++] = ctx->f20.fl;
    }
}

// func_15043384, after a visible text node is drawn: $s0 the node, $v0 the display list past its
// glyphs.
extern "C" void conker_mature_zoom_drawn(uint8_t* rdram, recomp_context* ctx) {
    if (!g_drawing || g_list == 0) {
        return;
    }
    // Measured from the node's y. With the shadow, the glyphs span half a pixel more each way about
    // a middle half a pixel lower.
    constexpr int kNodeY = 0x0A;  // s16
    const gpr node = ctx->r16;
    const float line_top = static_cast<float>(MEM_H(kNodeY, node)) + (g_shadow ? 0.5f : 0.0f);
    align_glyphs(rdram, g_list, ctx->r2, read_float(rdram, kNodeScale, node), line_top);
    ctx->r2 = write_exact_rects(rdram, ctx->r2, false);
    g_drawing = false;
    g_list = 0;
}
