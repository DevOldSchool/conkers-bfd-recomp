// A player out of lives no longer hears: in a split-screen match a knife or a shot passing where they
// died sounded as if it passed someone's head. Native helper called from the [[patches.hook]] snippet
// for func_80011BB8 in config/us.toml.
//
// func_80011BB8 makes a listener for every view at its camera (D_80041F68), and a sound at a point is
// as loud as the nearest listener hears it (func_8000F6B8, func_800114D0). The original keeps the
// listener of a view that has gone black for good, at the camera over the body. Here that view takes
// the listener of the first player still in the match, so it adds nothing to what the others hear.
// Every machine of an online match does the same: whether a sound starts or ends depends on it. Where
// each player hears their own view alone (the online "my view"), a player out of lives keeps their own.
#include "fixes/dead_listeners.hpp"

#include <algorithm>

#include "recomp.h"
#include "runtime/test_off.hpp"

namespace {

using conker::dead_listeners::Listener;

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kMultiplayer = 0x800BE616;  // D_800BE616 (u8): nonzero during a match
constexpr uint32_t kLastView = 0x80082FA0;     // D_80082FA0: the scene's views less one
constexpr uint32_t kOut = 0x800D18A0;          // D_800D18A0 (u16): a bit per player out of lives
constexpr uint32_t kListeners = 0x80041F68;    // D_80041F68: a listener per view
constexpr uint32_t kListenerSize = sizeof(Listener);
constexpr int kViews = 4;

std::array<Listener, kViews> own_listeners;
std::array<bool, kViews> replaced{};

gpr listener(int view) { return kseg0(kListeners + static_cast<uint32_t>(view) * kListenerSize); }

}  // namespace

const Listener* conker::dead_listeners::own(int view) {
    return view >= 0 && view < kViews && replaced[view] ? &own_listeners[view] : nullptr;
}

// In func_80011BB8, once every view has its listener and before any sound is heard from them.
extern "C" void conker_dead_listeners(uint8_t* rdram) {
    replaced = {};
    if (MEM_BU(0, kseg0(kMultiplayer)) == 0 || conker::test_off("dead_listeners")) {
        return;
    }
    const int views = std::min(static_cast<int>(MEM_W(0, kseg0(kLastView))) + 1, kViews);
    const uint32_t out = MEM_HU(0, kseg0(kOut));
    int living = 0;
    while (living < views && (out >> living & 1) != 0) {
        living++;
    }
    if (living == views) {
        return;
    }
    for (int view = 0; view < views; view++) {
        if ((out >> view & 1) == 0) {
            continue;
        }
        for (size_t i = 0; i < own_listeners[view].size(); i++) {
            const int offset = static_cast<int>(i) * 4;
            own_listeners[view][i] = static_cast<uint32_t>(MEM_W(offset, listener(view)));
            MEM_W(offset, listener(view)) = MEM_W(offset, listener(living));
        }
        replaced[view] = true;
    }
}
