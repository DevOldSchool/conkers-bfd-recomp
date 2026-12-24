// The 60 fps mode and frame interpolation (frame_rate.cpp), for other enhancements that count frames and
// for the GRAPHICS page's FRAME RATE and FRAME INTERPOLATION rows.
#pragma once

#include <cstdint>

namespace conker::frame_rate {

// True only for a single-retrace frame in 60 fps mode. Continuous motion takes half a step.
bool half_frame(uint8_t* rdram);

// Whether this frame takes a 30 Hz step: always at 30 fps, and on every second frame at 60 fps.
// Code that waits a number of frames counts only these, so it waits as long at either rate.
bool thirty_hz_step(uint8_t* rdram);

// Whether the game runs at 60 fps (off unless conker-recomp-data/frame_rate.cfg or CONKER_60FPS=1
// says otherwise). Online matches always run at 30 fps.
bool sixty_fps();

// Frame interpolation: RT64 draws pictures between the game's frames, up to the display's refresh rate
// (src/platform/renderer_rt64.cpp). Only what this machine shows; the game itself is unchanged.
bool smooth();

// Each sets one of the two and saves both (conker-recomp-data/frame_rate.cfg).
void request_sixty_fps(bool on);
void request_smooth(bool on);

}  // namespace conker::frame_rate
