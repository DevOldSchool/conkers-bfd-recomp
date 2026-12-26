// Exercise the actual hooks with a small RDRAM image and no running game.
#include "enhancements/frame_rate/frame_rate.cpp"
#include <array>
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

    // Two sides on alternate frames, each counting down its own wait: both must reach the end after
    // as long as at 30 fps. The turn changes before the countdown for canisters, as in the script.
    const gpr turn_store = script + 0x4290;
    MEM_H(0, script) = 0x1000 | 186;
    MEM_H(0, turn_store) = 0x200E;
    MEM_H(2, turn_store) = 0x1FE0;
    settings().smooth = false;
    online = false;
    for (bool sixty : {false, true}) for (int first : {0, 1}) {
        settings().sixty = sixty;
        MEM_W(0, kseg0(kFrameTicks)) = sixty ? 1 : 2;
        int turn = 0;
        int counted[2] = {0, 0};
        const int frames = sixty ? 240 : 120; // four seconds
        for (int frame = 0; frame < frames; ++frame) {
            const int step = sixty ? (frame + first) & 1 : 1;
            MEM_B(0, kseg0(kHalfSteps)) = step;
            gpr result = 1 - turn;
            conker_60fps_script_turn(rdram, script, turn_store, &result);
            turn = static_cast<int>(result);
            counted[turn] += step;
        }
        assert(counted[0] == 60 && counted[1] == 60);
    }
    // Any other subtraction or script is left alone.
    MEM_B(0, kseg0(kHalfSteps)) = 0;
    for (gpr store : {turn_store + 2, turn_store}) {
        MEM_H(0, script) = store == turn_store ? 188 : 186;
        gpr result = 1;
        conker_60fps_script_turn(rdram, script, store, &result);
        assert(result == 1);
    }

    // Heist's waits counted by frames last as long at either rate.
    MEM_H(0, script) = 0x1000 | 183;
    for (auto [next, variable, wait] : {std::array{0x3A02, 0x1FA0, 60}, std::array{0x0AC4, 0x23B0, 32}}) {
        const gpr after = script + next;
        MEM_H(-8, after) = 0x2602;
        MEM_H(-6, after) = variable;
        MEM_H(-4, after) = variable;
        MEM_H(-2, after) = 1;
        for (bool sixty : {false, true}) {
            settings().sixty = sixty;
            MEM_W(0, kseg0(kFrameTicks)) = sixty ? 1 : 2;
            int left = wait;
            int frames = 0;
            for (; left > 0; ++frames) {
                MEM_B(0, kseg0(kHalfSteps)) = sixty ? frames & 1 : 1;
                gpr result = left - 1;
                conker_60fps_script_turn(rdram, script, after, &result);
                left = static_cast<int>(result);
            }
            assert(frames == (sixty ? 2 * wait : wait));
        }
        // The same subtraction in another script is left alone.
        MEM_B(0, kseg0(kHalfSteps)) = 0;
        MEM_H(0, script) = 0x1000 | 184;
        gpr result = 5;
        conker_60fps_script_turn(rdram, script, after, &result);
        assert(result == 5);
        MEM_H(0, script) = 0x1000 | 183;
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
