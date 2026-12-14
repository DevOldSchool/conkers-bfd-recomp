// A free camera for looking over a level (the debug menu's DEBUG VIEW, FREE CAMERA): the view leaves
// Conker and flies with the keyboard and mouse while the game goes on underneath, its pads empty, so
// he stands still. W A S D fly, Space and C (or E and Q) go up and down, Shift is faster, and the
// mouse looks while the right button is held (the arrow keys look too). A pad flies it as well: the
// left stick moves, the right stick looks, R and L go up and down and Z (either trigger) is faster.
// H (or the pad's D-pad down) holds it where it is, for screenshots, and lets it go again. With INSPECT on as well, the
// mouse can still pick things out in between, so textures far from Conker can be looked at closely.
//
// The view is set at the start of func_1512C490, the camera's last step each frame (it runs even
// while the game is paused), which makes the view from the camera's eye and look-at: the free
// camera's are written there, so everything after it (the view matrix, the culling, the sky)
// follows. The function adds to what it is given (Conker's sway as he stands, bob, shake, roll and
// wobble), so once it has run the view and its matrix are made again from the free camera alone,
// and nothing Conker does moves it. Turning it off gives the game's own camera back.
#pragma once

#include <cstdint>

namespace conker::free_camera {

bool active();
void set_active(bool on);

// Held still: nothing moves it until it is let go (H or D-pad down again).
bool held();
void toggle_held();

// The keys that fly it, held now (main thread, after any key goes down or up).
enum Key : uint32_t {
    kForward = 1 << 0,
    kBack = 1 << 1,
    kLeft = 1 << 2,
    kRight = 1 << 3,
    kUp = 1 << 4,
    kDown = 1 << 5,
    kFast = 1 << 6,
    kLookLeft = 1 << 7,
    kLookRight = 1 << 8,
    kLookUp = 1 << 9,
    kLookDown = 1 << 10,
};
void set_keys(uint32_t keys);

// The window's mouse motion (main thread), in pixels, with whether the right button is held.
void mouse_moved(float dx, float dy, bool right_held);

}  // namespace conker::free_camera
