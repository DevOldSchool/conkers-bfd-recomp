// MP3 streams: follows the dialogue streams (bank 0x16) as the mixer loads them, so UNCENSORED
// (src/enhancements/uncensored) can lay its generated words over the game's own decode.
//
// mp3_make_samples (func_151F2E88) queues A_LOADBUFF commands that read the decoded frame in RDRAM.
// The hook runs it, then notes which of those loads read the playing stream and at what stream
// position. mp3_make_samples queues the RSP's decode of a frame in the same audio task that first
// reads it, so the samples are only there for certain when the RSP loads them: conker_rsp_dma_read
// lays the words over them then, as each load's DMA arrives (rsp_dma_hook.hpp).
//
// CONKER_UNCENSORED_DUMP=<stream> (or "all") writes that stream's samples as the RSP loaded them to
// uncensored_dump_<stream>.raw (s16, 22050 Hz, by stream position), to check where the words land.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "enhancements/uncensored/uncensored.hpp"
#include "librecomp/rsp.hpp"
#include "recomp.h"

extern "C" void func_151F2E88(uint8_t* rdram, recomp_context* ctx);

namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

// g_Mp3Vars (decomp lib/libultrare/src/libultrare/mp3/playback.c) at 0x800E0D80.
constexpr uint32_t kMp3Vars = 0x800E0D80;
constexpr int kFrameBuffer = 0x68;  // u16 *var8009c3c8: the decoded frame the loads read
constexpr int kFrameLength = 0x6C;  // var8009c3cc: 0x240 after a frame is decoded
constexpr int kFrameRead = 0x70;    // var8009c3d0: samples of the frame already loaded
constexpr int kState = 0x84;
constexpr int kDualChannel = 0x99;
constexpr int32_t kPlaying = 1;
constexpr int32_t kLoading = 5;
constexpr int32_t kUnpausing = 7;
constexpr int32_t kSamplesPerFrame = 0x240;  // MPEG-2 layer III at 22050 Hz

// func_1001263C(stream, volume, pan) starts every stream and keeps its index here.
constexpr uint32_t kCurrentStream = 0x800427F4;

constexpr uint32_t kOpLoadBuffer = 4;  // A_LOADBUFF

bool g_inside = false;
bool g_checked_env = false;
uint32_t g_stream = 0xFFFFFFFF;  // the playing stream's index
int32_t g_frames = 0;            // frames decoded since the stream started
int32_t g_dump_stream = -1;      // CONKER_UNCENSORED_DUMP; -2: every stream

// A stream load queued by mp3_make_samples, waiting for the RSP to run it.
struct ExpectedLoad {
    uint32_t address;  // physical, 8-byte aligned, as the RSP's DMA reads it
    int32_t first;     // stream position of the sample at `address`
    uint32_t skip;     // samples before the load's own first one (its address's low bits)
    uint32_t count;    // the load's own samples
    uint32_t stream;
};
std::mutex g_expected_mutex;
std::vector<ExpectedLoad> g_expected;
std::atomic<bool> g_expecting{false};  // g_expected is not empty: every RSP DMA checks this first
std::vector<int16_t> g_dump;           // the dumped stream as the RSP loaded it
bool dumping() { return g_dump_stream == -2 || (g_dump_stream >= 0 && static_cast<int32_t>(g_stream) == g_dump_stream); }

void check_env() {
    if (g_checked_env) {
        return;
    }
    g_checked_env = true;
    if (const char* v = std::getenv("CONKER_UNCENSORED_DUMP"); v != nullptr && v[0] != '\0') {
        g_dump_stream = std::strcmp(v, "all") == 0 ? -2 : static_cast<int32_t>(std::strtol(v, nullptr, 10));
    }
}

void write_dump() {
    std::vector<int16_t> samples;
    {
        std::lock_guard lock(g_expected_mutex);
        samples = g_dump;
    }
    if (samples.empty()) {
        return;
    }
    char name[48];
    std::snprintf(name, sizeof(name), "uncensored_dump_%04u.raw", g_stream);
    if (FILE* f = std::fopen(name, "wb")) {
        std::fwrite(samples.data(), sizeof(int16_t), samples.size(), f);
        std::fclose(f);
    }
}

void start_stream(uint32_t index) {
    if (dumping()) {
        write_dump();
    }
    g_stream = index;
    g_frames = 0;
    std::lock_guard lock(g_expected_mutex);
    g_dump.clear();
}

}  // namespace

extern "C" int conker_mp3_streams_inside() { return g_inside ? 1 : 0; }

// Runs mp3_make_samples, then notes the stream loads it queued. Called from the [[patches.hook]] at
// the entry of func_151F2E88; the nested call runs the function itself.
extern "C" void conker_mp3_streams_wrap(uint8_t* rdram, recomp_context* ctx) {
    check_env();
    const gpr vars = kseg0(kMp3Vars);
    const int32_t count = static_cast<int32_t>(ctx->r4);
    const gpr list_pointer = ctx->r5;
    const uint32_t list_start = static_cast<uint32_t>(MEM_W(0, list_pointer));
    const int32_t state_before = MEM_W(kState, vars);
    uint32_t buffer_before = static_cast<uint32_t>(MEM_W(kFrameBuffer, vars));
    int32_t length_before = MEM_W(kFrameLength, vars);
    int32_t read_before = MEM_W(kFrameRead, vars);

    g_inside = true;
    func_151F2E88(rdram, ctx);
    g_inside = false;

    const int32_t state_after = MEM_W(kState, vars);
    if (state_before == kLoading && state_after == kPlaying) {
        // The stream began in this call, which reset the frame state before decoding.
        start_stream(static_cast<uint16_t>(MEM_HU(0, kseg0(kCurrentStream))));
        buffer_before = 0;
        length_before = 0;
        read_before = 0;
    } else if (state_before != kPlaying && !(state_before == kUnpausing && state_after == kPlaying)) {
        return;  // the function queued no stream samples
    }

    // Follow the decoded-frame count exactly as mp3_make_samples does.
    const uint32_t buffer_after = static_cast<uint32_t>(MEM_W(kFrameBuffer, vars));
    const bool decode = count + read_before > length_before;
    const bool decoded = decode && MEM_W(kFrameLength, vars) == kSamplesPerFrame;
    const int32_t frame_before = g_frames - 1;  // index of the frame that was being read
    if (decoded) {
        g_frames++;
    }

    if (dumping() && decoded && g_frames % 32 == 0) {
        write_dump();
    }
    const bool watch = conker::uncensored::fills(g_stream) != nullptr || dumping();
    if (!watch || MEM_BU(kDualChannel, vars) != 0) {
        return;
    }
    const uint32_t list_end = static_cast<uint32_t>(MEM_W(0, list_pointer));
    const uint32_t tail_source = buffer_before != 0 ? ((buffer_before + read_before * 2) & 0x1FFFFFFF) : 0xFFFFFFFF;
    const uint32_t head_source = decoded ? (buffer_after & 0x1FFFFFFF) : 0xFFFFFFFF;
    for (uint32_t command = list_start; command < list_end; command += 8) {
        const uint32_t w0 = static_cast<uint32_t>(MEM_W(0, kseg0(command)));
        if ((w0 >> 24) != kOpLoadBuffer) {
            continue;
        }
        const uint32_t source = static_cast<uint32_t>(MEM_W(4, kseg0(command)));
        int32_t position;
        if ((source & ~7u) == (tail_source & ~7u) && frame_before >= 0) {
            position = frame_before * kSamplesPerFrame + read_before;
        } else if ((source & ~7u) == (head_source & ~7u)) {
            position = (g_frames - 1) * kSamplesPerFrame;
        } else {
            continue;  // not a stream sample load
        }
        const uint32_t bytes = (w0 >> 12) & 0xFFF;
        std::lock_guard lock(g_expected_mutex);
        if (g_expected.size() >= 64) {
            g_expected.erase(g_expected.begin());  // loads the RSP never ran
        }
        g_expecting.store(true, std::memory_order_release);
        g_expected.push_back({source & 0xFFFFF8u, position - static_cast<int32_t>((source & 7) / 2), (source & 7) / 2,
                              bytes / 2, g_stream});
    }
}

// After each RSP DMA read (rsp_dma_hook.hpp, on the audio thread): a load mp3_make_samples queued
// for the playing stream gets the UNCENSORED words laid over the samples it brought into DMEM.
void conker_rsp_dma_read(uint32_t dmem_addr, uint32_t dram_addr, uint32_t length) {
    if (!g_expecting.load(std::memory_order_acquire)) {
        return;
    }
    ExpectedLoad load;
    {
        std::lock_guard lock(g_expected_mutex);
        if (g_expected.empty()) {
            g_expecting.store(false, std::memory_order_release);
            return;
        }
        const uint32_t address = dram_addr & 0xFFFFF8u;
        // The load's own DMA: its address, and its bytes rounded up to the DMA's 8. The MP3 decoder
        // also reads the frame buffers (before it has decoded into them), with other lengths.
        auto it = g_expected.begin();
        while (it != g_expected.end() &&
               !(it->address == address && length >= (it->skip + it->count) * 2 &&
                 length <= (it->skip + it->count) * 2 + 8)) {
            ++it;
        }
        if (it == g_expected.end()) {
            return;
        }
        load = *it;
        g_expected.erase(g_expected.begin(), it + 1);
    }
    // Only the load's own samples: the DMA reads from the address rounded down and a little past
    // the end, and the mixer uses neither.
    if (length / 2 <= load.skip) {
        return;
    }
    const uint32_t from = dmem_addr + load.skip * 2;
    const int32_t position = load.first + static_cast<int32_t>(load.skip);
    const uint32_t count = std::min(load.count, length / 2 - load.skip);
    static std::vector<int16_t> samples;
    samples.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        samples[i] = static_cast<int16_t>((RSP_MEM_BU(i * 2, from) << 8) | RSP_MEM_BU(i * 2 + 1, from));
    }
    if (dumping() && position >= 0) {
        std::lock_guard lock(g_expected_mutex);
        if (load.stream == g_stream) {
            if (g_dump.size() < static_cast<size_t>(position) + count) {
                g_dump.resize(static_cast<size_t>(position) + count);
            }
            std::copy(samples.begin(), samples.end(), g_dump.begin() + position);
        }
    }
    const std::vector<conker::uncensored::Fill>* fills = conker::uncensored::fills(load.stream);
    if (fills == nullptr || !conker::uncensored::overlaps(*fills, position, count)) {
        return;
    }
    conker::uncensored::overlay(*fills, position, samples.data(), count);
    if (dumping() && position >= 0) {
        std::lock_guard lock(g_expected_mutex);
        if (load.stream == g_stream && g_dump.size() >= static_cast<size_t>(position) + count) {
            std::copy(samples.begin(), samples.end(), g_dump.begin() + position);  // as it plays
        }
    }
    for (uint32_t i = 0; i < count; i++) {
        RSP_MEM_BU(i * 2, from) = static_cast<uint8_t>(static_cast<uint16_t>(samples[i]) >> 8);
        RSP_MEM_BU(i * 2 + 1, from) = static_cast<uint8_t>(samples[i]);
    }
}
