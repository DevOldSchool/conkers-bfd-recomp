// Puts the candle on the table beside Gregg in the Cock and Plucker (scene 29, seen in the boot intro
// as the camera comes in through the door) back under its flame. Native helper called from the
// [[patches.hook]] snippet for func_1510B958 in config/us.toml.
//
// The candle is level geometry: two flat candles, one facing each way, each made of two cards bent
// along the candle's axis (one card carries the left half of the candle picture, the other the right
// half, and they meet at the axis). The flame is a separate quad the game turns to face the camera
// every frame, around a fixed axis at x 93.5, z 284.5. Rare placed the two candles' axes 26 units
// apart, at (85, 304) and (85, 277) at the top, with the flame between them. So from most angles the
// flame floats beside the candle, and as the camera swings round, the candle seen changes and jumps.
// The console does the same. Moving both candles (each card's four vertices) so that their axes run up
// through the flame's puts the flame on the wick from every side. Each candle keeps its own lean.
//
// The pub's candles are also drawn translucent without writing depth (render mode 005049D8: Z_CMP,
// no Z_UPD), so anything drawn after the level, such as the squirrels sitting behind the table, paints
// over them. With the candle now standing in front of them, their arms and tails cut across it. The
// candle textures have one-bit alpha and the blend colour's alpha is 1, so turning on depth writes
// together with alpha compare (threshold) makes the candles depth-writing cut-outs: their
// transparent texels are dropped and write nothing. The level's display list sets the mode once
// before the pub's candle cards (this one and the others, which share its textures) and sets its own
// mode again right after them, so the pipe sync just before the candles' first texture load becomes
// a SETOTHERMODE_L with the cut-out mode, which applies to the candle cards only.
//
// The level's vertices and display list are loaded into the heap, at an address that depends on what
// was loaded before, so the candle is found by its positions (vertices are 16 bytes: s16 x, y, z,
// flag, s16 s, t, colour) and the display list by its commands. Both candles are in one 32-vertex
// buffer: vertices 0-3 and 24-27 make the candle facing +z, 4-7 and 28-31 the one facing -z. Every
// copy found is changed, and the heap is searched again every kSearchFrames frames for a copy loaded
// since.
#include <cstdint>
#include <cstring>

#include "recomp.h"
#include "enhancements/my_view/my_view.hpp"
#include "runtime/snapshot.hpp"

namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kScene = 0x800BE9F0;  // D_800BE9F0: the scene being played
constexpr int32_t kPubScene = 29;
constexpr uint32_t kRdramStart = 0x80000400;
constexpr uint32_t kRdramEnd = 0x80800000;
constexpr int kVertexSize = 16;

struct Position {
    int16_t x, y, z;
};

struct Card {
    int first;            // the card's first vertex in the buffer
    Position corners[4];  // its vertices, as Rare placed them
};

struct Candle {
    Card cards[2];
    int16_t move_x;
    int16_t move_z;
};

// Each candle moves so that the top of its axis lands at (94, 286): the flame's axis, nudged half a
// unit toward the middle of the tray the candle stands on (x 67-122, z 264-312).
constexpr Candle kCandles[] = {
    // Facing +z, axis from (89, 81, 301) to (85, 124, 304).
    {{{0, {{89, 81, 301}, {104, 83, 301}, {101, 125, 305}, {85, 124, 304}}},
      {24, {{89, 81, 301}, {85, 124, 304}, {70, 122, 290}, {78, 81, 290}}}},
     9,
     -18},
    // Facing -z, axis from (88, 84, 275) to (85, 127, 277).
    {{{4, {{88, 84, 275}, {78, 81, 290}, {70, 122, 290}, {85, 127, 277}}},
      {28, {{88, 84, 275}, {85, 127, 277}, {105, 128, 270}, {104, 86, 272}}}},
     9,
     9},
};

constexpr Position kFirst = {89, 81, 301};  // vertex 0 of the buffer

// The display list around the candles: the level's render mode, a quad of another card, then the pipe
// sync to replace, and seven commands on (after the candle texture's loads) the load of the candles'
// vertex buffer. The two texture addresses between depend on where the level was loaded.
struct Command {
    uint32_t w0, w1;
};
constexpr Command kTranslucentMode = {0xEF08AC3F, 0x005049D8};  // G_SETOTHERMODE_L, XLU, Z_CMP only
constexpr Command kOtherCard = {0x06383A3C, 0x00383E3A};         // G_TRI2 of the card before
constexpr Command kPipeSync = {0xE7000000, 0x00000000};
constexpr uint32_t kCandleVertices = 7 * 8;                     // from the pipe sync
constexpr Command kCandleVertexLoad = {0x01020040, 0x0100D860};  // G_VTX 32 from segment 1 + D860
constexpr uint32_t kZUpdate = 0x20;                              // Z_UPD
constexpr uint32_t kAlphaThreshold = 0x1;                        // G_AC_THRESHOLD
constexpr Command kCutOutMode = {kTranslucentMode.w0, kTranslucentMode.w1 | kZUpdate | kAlphaThreshold};

// The pub's level is loaded with the scene, but the heap is searched again now and then in case it
// was loaded again. A search reads one word every 8 bytes of RDRAM (vertex buffers are loaded by DMA,
// so 8-byte aligned).
constexpr int32_t kSearchFrames = 30;

int32_t g_wait = 0;
int32_t g_scene = -1;
// Native state the game's memory depends on, carried by a snapshot (runtime/snapshot.hpp).
const bool g_snapshot_fields = [] {
    conker::snapshot::add("pub_candle.wait", &g_wait, sizeof(g_wait), [](const uint8_t* bytes) {
        int32_t wait;
        std::memcpy(&wait, bytes, sizeof(wait));
        return wait >= 0 && wait <= kSearchFrames;
    });
    conker::snapshot::add("pub_candle.scene", &g_scene, sizeof(g_scene));
    return true;
}();

bool vertex_at(uint8_t* rdram, uint32_t address, const Position& p) {
    return MEM_H(0, kseg0(address)) == p.x && MEM_H(2, kseg0(address)) == p.y && MEM_H(4, kseg0(address)) == p.z;
}

// Whether every card vertex of both candles is where Rare put it, in the buffer starting at `buffer`.
bool candles_at(uint8_t* rdram, uint32_t buffer) {
    for (const Candle& candle : kCandles) {
        for (const Card& card : candle.cards) {
            for (int i = 0; i < 4; i++) {
                if (!vertex_at(rdram, buffer + (card.first + i) * kVertexSize, card.corners[i])) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool command_at(uint8_t* rdram, uint32_t address, const Command& command) {
    return static_cast<uint32_t>(MEM_W(0, kseg0(address))) == command.w0 &&
           static_cast<uint32_t>(MEM_W(4, kseg0(address))) == command.w1;
}

// Whether `address` holds the pipe sync before the candles' textures, in the level's display list.
bool candle_sync_at(uint8_t* rdram, uint32_t address) {
    return address >= kRdramStart + 16 && address + kCandleVertices + 8 <= kRdramEnd &&
           command_at(rdram, address, kPipeSync) && command_at(rdram, address - 8, kOtherCard) &&
           command_at(rdram, address - 16, kTranslucentMode) &&
           command_at(rdram, address + kCandleVertices, kCandleVertexLoad);
}

uint32_t first_word(const Position& p) {
    return (static_cast<uint32_t>(static_cast<uint16_t>(p.x)) << 16) | static_cast<uint16_t>(p.y);
}

}  // namespace

// func_1510B958 runs once a frame before the level geometry is drawn, so the level is loaded.
extern "C" void conker_pub_candle(uint8_t* rdram, recomp_context* /*ctx*/) {
    // The online "my view" pass draws again from memory that is put back after; the frames counted
    // here have to be the game's own.
    if (conker::my_view::drawing_again()) {
        return;
    }
    const int32_t scene = MEM_W(0, kseg0(kScene));
    if (scene != g_scene) {
        g_scene = scene;
        g_wait = 0;
    }
    if (scene != kPubScene) {
        return;
    }
    if (g_wait > 0) {
        g_wait--;
        return;
    }
    g_wait = kSearchFrames;
    const uint32_t first = first_word(kFirst);
    constexpr uint32_t kBufferSize = 32 * kVertexSize;
    for (uint32_t buffer = kRdramStart; buffer + kBufferSize <= kRdramEnd; buffer += 8) {
        if (static_cast<uint32_t>(MEM_W(0, kseg0(buffer))) == kPipeSync.w0 && candle_sync_at(rdram, buffer)) {
            MEM_W(0, kseg0(buffer)) = static_cast<int32_t>(kCutOutMode.w0);
            MEM_W(4, kseg0(buffer)) = static_cast<int32_t>(kCutOutMode.w1);
            continue;
        }
        if (static_cast<uint32_t>(MEM_W(0, kseg0(buffer))) != first || !candles_at(rdram, buffer)) {
            continue;
        }
        for (const Candle& candle : kCandles) {
            for (const Card& card : candle.cards) {
                for (int i = 0; i < 4; i++) {
                    const uint32_t address = buffer + (card.first + i) * kVertexSize;
                    MEM_H(0, kseg0(address)) = static_cast<int16_t>(card.corners[i].x + candle.move_x);
                    MEM_H(4, kseg0(address)) = static_cast<int16_t>(card.corners[i].z + candle.move_z);
                }
            }
        }
    }
}
