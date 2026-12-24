// Exercise the actual hooks with a small RDRAM image and no running game.
#include "enhancements/frame_rate/frame_rate.cpp"
#include <cassert>

static bool online;
bool conker::net::active() { return online; }

int main() {
    alignas(8) static uint8_t memory[0x400000];
    auto* rdram = memory;
    const gpr slot = kseg0(0x800CC2D0);
    const gpr args = kseg0(0x80010000);
    const gpr script = kseg0(0x80020000);
    const gpr cursor = script + 0x21E;
    MEM_W(0, kseg0(kScene)) = 6;
    MEM_W(0, args) = 500;
    MEM_H(6, cursor) = 0x212;
    MEM_H(12, cursor) = 10;

    for (bool smooth : {false, true}) for (bool sixty : {false, true})
    for (bool net : {false, true}) for (int ticks : {1, 2, 3}) {
        settings().smooth = smooth;
        settings().sixty = sixty;
        online = net;
        MEM_W(0, kseg0(kFrameTicks)) = ticks;
        const bool active = sixty && !net && ticks == 1;
        for (int step : {0, 1}) {
            MEM_B(0, kseg0(kHalfSteps)) = step;
            assert(conker_60fps_script_miss(rdram, args, script, cursor) == (active && !step ? 10 : 0));
            assert(conker_60fps_script_miss(rdram, args, script + 2, cursor) == 0);
            // func_1501E400's countdown: the one it is about to take away is added first.
            for (int count : {0, 1, 2}) {
                MEM_B(0, kseg0(kSceneCountdown)) = count;
                conker_60fps_scene_countdown(rdram);
                assert(MEM_BU(0, kseg0(kSceneCountdown)) == (active && !step && count ? count + 1 : count));
            }
            for (int phase : {0, 1, 2, 3}) {
                float decay = 0.02f;
                conker_60fps_pickup_decay(rdram, phase, &decay);
                assert(decay == (active && !(phase & 1) ? 0.0f : 0.02f));
            }
        }
    }

    // Restore the slot between the paired samples. A 30 fps draw must
    // leave the saved flags alone, and a new pair must replace them.
    settings().sixty = true;
    online = false;
    MEM_W(0, kseg0(kFrameTicks)) = 1;
    recomp_context ctx{};
    ctx.r16 = slot;
    for (int flip = 0; flip < 4; ++flip) {
        MEM_B(0xC, slot) = 32;
        MEM_H(0xA, slot) = 6;
        ctx.r17 = flip;
        conker_60fps_sprite_flip(rdram, &ctx);
        const uint8_t saved = MEM_BU(0xC, slot);
        MEM_H(0xA, slot) = 5;
        settings().sixty = false;
        ctx.r17 = flip ^ 3;
        conker_60fps_sprite_flip(rdram, &ctx);
        assert(ctx.r17 == (flip ^ 3) && MEM_BU(0xC, slot) == saved);
        settings().sixty = true;
        MEM_H(0xA, slot) = 4;
        conker_60fps_sprite_flip(rdram, &ctx);
        assert(MEM_BU(0xC, slot) == (32 | ((flip ^ 3) << 6)));
        MEM_H(0xA, slot) = 5;
        MEM_B(0xC, slot) = saved;
        conker_60fps_sprite_flip(rdram, &ctx);
        assert(ctx.r17 == flip && MEM_BU(0xC, slot) == 32);
    }
}
