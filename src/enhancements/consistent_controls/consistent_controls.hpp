// CONSISTENT CONTROLS (src/enhancements/consistent_controls/consistent_controls.cpp).
#pragma once

namespace conker::consistent_controls {

// This machine's CONSISTENT CONTROLS switch. Online each player's goes with their port
// (frame_input::Port::kConsistentControls), and the remap follows the port's.
bool enabled();

// Whether this machine's pad aimed in the last pad hook (a sight, a gun, R's look, a mounted gun): the
// right stick is scaled by STICK AIM only then, not while it turns the view.
bool stick_aiming(int pad);

// The CONTROLS page's SLOW ZOOM AIM: whether aiming slows down as a sight zooms in, or keeps the
// N64's speed. Online it is the host's for everyone (a switch that is not local).
bool slow_zoom_aim();
// The same, kept in input.cfg.
void keep_slow_zoom_aim(bool on);
// Asks input.cfg again (frame_input::reload_input_settings).
void reload_slow_zoom_aim();

}  // namespace conker::consistent_controls
