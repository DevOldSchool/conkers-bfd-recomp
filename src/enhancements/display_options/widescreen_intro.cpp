// Things a widened view would show that Rare left just outside the 4:3 view: Conker waiting for
// his cue in the intro, and the microphone Gregg throws away after the first death. Native helpers
// called from the [[patches.hook]] snippets in config/us.toml (func_1502C974, func_150311C4).
//
// Scene 0x21 is the intro after the boot logos: the N64 logo under a spotlight, Conker attacking
// it and the Rareware logo. Through its first shots, while the camera moves around the N, Conker
// (actor 0) stands at (0, 0, -491), just past the right edge of the 4:3 view, until the shot cuts
// and he is moved on. A widened view showed him standing there. In widescreen neither he nor his
// attachments (the chainsaw, a glove, drawn separately on their parent actor) are drawn while he
// is on that spot; in 4:3 nothing changes.
//
// Scene 0x22 is Gregg's lesson after the first death. He throws his microphone off the right of
// the shot ("RIDICULOUS CONTRAPTION"): the microphone, actor 2 (model 72), flies there for about 40
// frames and then lies at (-181, 100, 634) for the rest of the scene, past the 4:3 view's right
// edge but inside 16:9. In widescreen it is not drawn once it lies there; its flight still is.
#include <cmath>
#include <cstdint>
#include <cstring>

#include "recomp.h"
#include "platform/display_mode.hpp"

namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kScene = 0x800BE9F0;    // D_800BE9F0: the scene being played
constexpr uint32_t kIntroScene = 0x21;
constexpr uint32_t kConker = 0x800CC2D0;   // D_800CC2D0: the actors, 0x32C bytes each; Conker is 0
constexpr int kActorModel = 0x04;          // applied model byte; Conker's is 0
constexpr int kActorX = 0x14;              // position, floats
constexpr float kWaitX = 0.0f, kWaitY = 0.0f, kWaitZ = -491.0f;
constexpr uint32_t kActorSize = 0x32C;
constexpr uint32_t kGreggScene = 0x22;
constexpr uint32_t kMicrophoneIndex = 2;
constexpr uint32_t kMicrophone = kConker + kMicrophoneIndex * kActorSize;
constexpr uint8_t kMicrophoneModel = 72;
constexpr float kMicX = -181.0f, kMicY = 100.0f, kMicZ = 634.0f;

float read_float(uint8_t* rdram, uint32_t address) {
    const uint32_t bits = MEM_W(0, kseg0(address));
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// Whether the actor at `actor` (its address) is the model given and stands on the spot given.
bool actor_on_spot(uint8_t* rdram, uint32_t actor, uint8_t model, float spot_x, float spot_y, float spot_z) {
    if (MEM_BU(0, kseg0(actor + kActorModel)) != model) {
        return false;
    }
    const float x = read_float(rdram, actor + kActorX);
    const float y = read_float(rdram, actor + kActorX + 4);
    const float z = read_float(rdram, actor + kActorX + 8);
    return std::fabs(x - spot_x) < 1.0f && std::fabs(y - spot_y) < 1.0f && std::fabs(z - spot_z) < 1.0f;
}

// Whether the actor at `actor` (its address) is one of those left off the 4:3 view, and the
// picture is widened.
bool hidden_off_view(uint8_t* rdram, uint32_t actor) {
    if (!conker::display::logic_widescreen()) {
        return false;
    }
    const int32_t scene = MEM_W(0, kseg0(kScene));
    if (scene == kIntroScene && actor == kConker) {
        return actor_on_spot(rdram, kConker, 0, kWaitX, kWaitY, kWaitZ);
    }
    if (scene == kGreggScene && actor == kMicrophone) {
        return actor_on_spot(rdram, kMicrophone, kMicrophoneModel, kMicX, kMicY, kMicZ);
    }
    return false;
}

}  // namespace

// At func_1502C974's entry, which draws actor $a1 (`index`) into the display list at $a0 and
// returns the display list's new end: nonzero to return $a0 without drawing it.
extern "C" int conker_widescreen_hide_actor(uint8_t* rdram, gpr index) {
    const int32_t slot = static_cast<int32_t>(index);
    return slot >= 0 && slot < 25 && hidden_off_view(rdram, kConker + static_cast<uint32_t>(slot) * kActorSize);
}

// At func_150311C4's entry, which draws an attachment on its parent actor $a2 (`parent`, the
// actor's address) into the display list at $a0 and returns the display list's new end: nonzero
// to return $a0 without drawing it.
extern "C" int conker_widescreen_hide_attachment(uint8_t* rdram, gpr parent) {
    return hidden_off_view(rdram, static_cast<uint32_t>(parent));
}
