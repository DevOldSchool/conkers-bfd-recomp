// UNCENSORED: the US game's bleeped dialogue with the words spoken again, and its censored subtitles
// written out. The words are AI-generated audio (assets/uncensored/fills.cuf, tools/uncensored),
// each exactly as long as the bleep it covers, laid over the game's own decode of the stream by the
// MP3 stream hook in src/enhancements/mp3_streams. CONKER_UNCENSORED=1 turns it on; the debug menu's
// ENHANCEMENTS page switches it.
#pragma once

#include <cstdint>
#include <vector>

namespace conker::uncensored {

bool enabled();
bool available();

// The bubble can still point into the subtitle ring when a guest joins.
void register_snapshot_fields(uint8_t* rdram);

// One generated word: `length` samples (22050 Hz) replacing the stream's own from `start`. Both are
// as the stream decodes offline (FFmpeg); overlaps() and overlay() move them to the game's own decode.
struct Fill {
    int32_t start;
    int32_t length;
    const int16_t* samples;
};

// The stream's fills in order, or null when it has none or UNCENSORED is off.
const std::vector<Fill>* fills(uint32_t stream);

// True when [first, first + count), positions of the game's own decode, touches one of `fills`.
bool overlaps(const std::vector<Fill>& fills, int32_t first, uint32_t count);

// Lays `fills` over `samples`, which hold the stream's samples `first`.. `first + count - 1` of the
// game's own decode. Each fill fades in and out over a few milliseconds against those samples, so it
// joins them without a click.
void overlay(const std::vector<Fill>& fills, int32_t first, int16_t* samples, uint32_t count);

}  // namespace conker::uncensored
