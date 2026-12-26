// With CONKER_FIXED_STEP=1, the audio frames are made by the game thread at the start of each game
// frame instead of by the audio thread on the real clock.
// Native helpers called from the [[patches.hook]] snippets for func_80009400 and func_800095A0 in
// config/us.toml, and from the frame input hook.
//
// The audio thread (func_80009400) makes an audio frame (func_800095A0) on every second retrace
// message from the scheduler, then waits for the previous frame's RSP task. Making a frame steps
// the sound players: sounds end, and the game frees what they held, and the audio thread frees
// game heap memory itself. When that happens relative to the game thread's frames depended on
// the real clock, and so did the frame's length, chosen from how much audio was still queued
// (AI_LEN). Two runs of the same input then put the same allocations at different addresses from
// the first sound that ended a frame apart, and differed everywhere after.
//
// Here the audio thread ignores its retrace messages, and the game thread makes the audio frame
// itself, the same way, at the start of every game frame (every second one at 60 fps), so it
// lands at the same point of the game's frames in every run. The queued audio it chooses the
// length by is a model instead of the real queue: what the frames made, less 1/30 s at the
// output rate a frame. It averages out to the real rate, as Rare's choice does.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>

#include <cstring>
#include <vector>

#include "recomp.h"
#include "enhancements/frame_rate/frame_rate.hpp"
#include "runtime/frame_input.hpp"
#include "runtime/game.hpp"
#include "runtime/snapshot.hpp"

extern "C" void func_800095A0(uint8_t* rdram, recomp_context* ctx);
extern "C" void osRecvMesg_recomp(uint8_t* rdram, recomp_context* ctx);
extern "C" int32_t osSendMesg(uint8_t* rdram, int32_t mq, int32_t msg, int32_t flags);  // ultramodern
extern uint8_t dmem[];  // librecomp rsp.cpp

namespace {

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kAudioStarted = 0x8002AE40;     // D_8002AE40 (u8): the audio thread is running
constexpr uint32_t kShuttingDown = 0x8002AC5C;     // D_8002AC5C (u8)
constexpr uint32_t kAudioFrameCount = 0x8002AE44;  // D_8002AE44: audio frames made
constexpr uint32_t kTaskRecords = 0x8003E390;      // D_8003E390: three AudioTaskRecord pointers
constexpr uint32_t kCompletionQueue = 0x8003E608;  // D_8003E608: the RSP's "audio task done" messages
constexpr uint32_t kAudioQueue = 0x8003E5D0;       // D_8003E5D0: the audio thread's own (the scheduler's messages)
constexpr uint32_t kRecordMessage = 0x6C;          // AudioTaskRecord: scheduler.completionMessage
constexpr uint32_t kShortFrame = 0x80040F88;      // D_80040F88: samples in a short audio frame
constexpr uint32_t kLongFrame = 0x80040F8C;        // D_80040F8C: in a long one
constexpr uint32_t kShortCooldown = 0x80040F84;    // D_80040F84: frames before another short one
constexpr int32_t kRetraceMessage = 1;
constexpr uint32_t kFullAt = 0xF9;                 // func_800095A0: samples queued that make a short frame
constexpr uint32_t kSamplesPerFrame = 22020 / 30;  // the game's output rate over 30 audio frames a second

uint32_t g_previous = 0;    // the AudioTaskRecord of the frame before, as the audio thread keeps it
bool g_first = true;
uint32_t g_in_flight = 0;          // audio tasks made whose "done" has not been taken yet
std::deque<uint32_t> g_finished;   // AudioTaskRecords of finished tasks, not yet handed out
constexpr uint32_t kGameQueueCount = 0x800BEA18;  // the game thread's queue (D_800BEA10): messages
constexpr uint32_t kGameQueueSize = 0x800BEA20;   // and slots
uint32_t g_calls = 0;
int64_t g_queued = 0;       // samples the model has queued
bool in_rdram(uint32_t address) { return address >= 0x80000000u && address < 0x80800000u; }
// Native state the game's memory depends on, carried by a snapshot (runtime/snapshot.hpp).
const bool g_snapshot_fields = [] {
    // Checked on load, as another machine's word: the records are RDRAM addresses the game
    // reads through, and a task count other than 0 made the game thread wait for tasks never sent.
    conker::snapshot::add("frame_audio.previous", &g_previous, sizeof(g_previous), [](const uint8_t* bytes) {
        uint32_t value;
        std::memcpy(&value, bytes, sizeof(value));
        return value == 0 || in_rdram(value);
    });
    conker::snapshot::add_bools("frame_audio.first", &g_first, 1);
    conker::snapshot::add("frame_audio.in_flight", &g_in_flight, sizeof(g_in_flight), [](const uint8_t* bytes) {
        uint32_t value;
        std::memcpy(&value, bytes, sizeof(value));
        return value == 0;  // a snapshot is taken only with no task out (the check below)
    });
    conker::snapshot::add("frame_audio.calls", &g_calls, sizeof(g_calls));
    conker::snapshot::add("frame_audio.queued", &g_queued, sizeof(g_queued), [](const uint8_t* bytes) {
        int64_t value;
        std::memcpy(&value, bytes, sizeof(value));
        return value >= 0 && value <= 0x100000;
    });
    conker::snapshot::add_check([] { return g_in_flight != 0 ? "an audio task is still out" : nullptr; });
    // The RSP's data memory, which keeps what the audio microcode leaves there from one task to the next.
    conker::snapshot::add("rsp.dmem", dmem, 0x1000);
    conker::snapshot::add(
        "frame_audio.finished",
        [] {
            std::vector<uint8_t> out(g_finished.size() * 4);
            for (size_t i = 0; i < g_finished.size(); i++) std::memcpy(&out[i * 4], &g_finished[i], 4);
            return out;
        },
        [](const std::vector<uint8_t>& in) {
            // Three task records at most (the audio thread keeps three), each in RDRAM.
            if (in.size() % 4 != 0 || in.size() > 3 * 4) return false;
            for (size_t i = 0; i < in.size(); i += 4) {
                uint32_t v;
                std::memcpy(&v, &in[i], 4);
                if (!in_rdram(v)) return false;
            }
            return true;
        },
        [](const std::vector<uint8_t>& in) {
            g_finished.clear();
            for (size_t i = 0; i < in.size(); i += 4) {
                uint32_t v;
                std::memcpy(&v, &in[i], 4);
                g_finished.push_back(v);
            }
            return true;
        });
    return true;
}();

// Waits for the oldest audio task's "done" and keeps its AudioTaskRecord.
void receive_done(uint8_t* rdram, recomp_context& ctx, const recomp_context* hook_ctx, gpr message) {
    ctx.r29 = hook_ctx->r29 - 0x80;
    ctx.r4 = kseg0(kCompletionQueue);
    ctx.r5 = message;
    ctx.r6 = 1;  // OS_MESG_BLOCK
    osRecvMesg_recomp(rdram, &ctx);
    const uint32_t completion = static_cast<uint32_t>(MEM_W(0, message));
    g_finished.push_back(static_cast<uint32_t>(MEM_W(4, kseg0(completion))));
    g_in_flight--;
}

}  // namespace

// Online sessions the lobby starts turn the fixed step on while the game runs (frame_input.hpp's
// enter_fixed_step). The audio thread then has a frame's task out whose "done" it would take after
// making the next frame (unless it has made none yet), and keeps the frame before's record in $s5
// ($s4 is still 1 before its first frame): the model carries on from there, as the thread would.
// Only with the thread waiting at the top of its loop (on D_8003E5D0): waiting for a "done" itself, it
// would take the one the model waits for.
bool conker::frame_input::take_audio_frames(uint8_t* rdram) {
    g_in_flight = 0;
    g_finished.clear();
    g_calls = 0;
    if (MEM_BU(0, kseg0(kAudioStarted)) == 0) {
        g_previous = 0;
        g_first = true;
        return true;
    }
    static int refusals = 0;
    const auto refuse = [&] {
        if (++refusals % 150 == 0) {
            std::printf("[conker] fixed step: the audio thread is not at the top of its loop (%d frames):%s\n", refusals,
                        conker::snapshot::describe_threads(rdram).c_str());
        }
        return false;
    };
    if (conker::snapshot::thread_waiting_on(rdram, kCompletionQueue) != nullptr) {
        return refuse();
    }
    const recomp_context* audio = conker::snapshot::thread_waiting_on(rdram, kAudioQueue);
    if (audio == nullptr) {
        return refuse();
    }
    refusals = 0;
    g_first = audio->r20 != 0;
    const uint32_t previous = static_cast<uint32_t>(audio->r21);
    g_previous = g_first || !in_rdram(previous) ? 0 : previous;
    g_in_flight = g_first ? 0 : 1;
    return true;
}

// Back from a session: the audio frames from the model to Rare's audio thread, which is waiting at
// the top of its loop (as when they were taken, and as the snapshot of this machine's own game puts
// it). Its registers are as they were when the model took over, but the model has made frames since
// and taken their tasks' "done" messages: the thread gets the model's previous record, and a "done"
// on its completion queue for each finished frame the model has not handed out yet (the one the
// thread would wait for after making its next frame). Without them it waited, frame after frame, for
// the "done" of the task it had just sent, one behind for good, and was never at the top of its loop
// when the next session started (it hung on STARTING THE SESSION).
void conker::frame_input::give_back_audio_frames(uint8_t* rdram) {
    const auto clear = [] {
        g_in_flight = 0;
        g_finished.clear();
        g_calls = 0;
        g_previous = 0;
        g_first = true;
    };
    if (MEM_BU(0, kseg0(kAudioStarted)) == 0) {
        clear();
        return;
    }
    recomp_context* audio = conker::snapshot::thread_waiting_on(rdram, kAudioQueue);
    if (audio == nullptr) {
        std::printf("[conker] fixed step: the audio thread is not at the top of its loop; its frames stay as they are\n");
        clear();
        return;
    }
    audio->r20 = g_first ? 1 : 0;
    audio->r21 = g_first ? 0 : kseg0(g_previous);
    if (!g_first) {
        for (const uint32_t record : g_finished) {
            // The message the scheduler sends for a record's task: its own AudioCompletionMessage.
            const uint32_t message = static_cast<uint32_t>(MEM_W(kRecordMessage, kseg0(record)));
            if (!in_rdram(message) || static_cast<uint32_t>(MEM_W(4, kseg0(message))) != record) {
                std::printf("[conker] fixed step: audio record %08x has no completion message\n", record);
                continue;
            }
            osSendMesg(rdram, static_cast<int32_t>(kCompletionQueue), static_cast<int32_t>(message), 0);  // OS_MESG_NOBLOCK
        }
    }
    clear();
}

// func_80009400, with the message type it just received in $v0: under the fixed step a retrace
// message does nothing, as the game thread makes the audio frames.
extern "C" void conker_audio_thread_message(uint8_t* /*rdram*/, recomp_context* ctx) {
    if (conker::frame_input::fixed_step() && static_cast<int16_t>(ctx->r2) == kRetraceMessage) {
        ctx->r2 = 0;
    }
}

uint32_t conker::frame_input::queued_samples() { return static_cast<uint32_t>(g_queued); }
void conker::frame_input::set_queued_samples(uint32_t samples) { g_queued = samples & 0xFFFFF; }

// func_800095A0, where it has read the audio still queued (bytes, in $v1): under the fixed step,
// the model's instead, and the model counts the frame this choice makes.
extern "C" void conker_audio_queued(uint8_t* rdram, recomp_context* ctx) {
    if (!conker::frame_input::fixed_step()) {
        return;
    }
    g_queued = g_queued > kSamplesPerFrame ? g_queued - kSamplesPerFrame : 0;
    const bool short_frame = g_queued >= kFullAt && MEM_W(0, kseg0(kShortCooldown)) == 0;
    ctx->r3 = static_cast<gpr>(static_cast<int32_t>(g_queued * 4));
    g_queued += MEM_W(0, kseg0(short_frame ? kShortFrame : kLongFrame));
}

namespace {

// CONKER_AUDIO_COUNT_LOG=<file>: after each audio frame, the frame's number and how many of the
// synth's update params, free/allocated/stopping voices and the sound player's events are free or
// in use. Machines of a session may hear sounds at different volumes (the online "my view") but
// must agree on these counts on every frame: a list one machine ran out of drops work only there
// (an unfreed voice, a lost event), which changes when its sounds end (docs/diagnostics.md).
constexpr uint32_t kSynth = 0x8002BA44;        // n_syn
constexpr uint32_t kSoundPlayer = 0x8002BA2C;  // D_8002BA2C
void log_audio_counts(uint8_t* rdram) {
    static FILE* const out = [] {
        const char* path = std::getenv("CONKER_AUDIO_COUNT_LOG");
        return path != nullptr ? std::fopen(path, "w") : nullptr;
    }();
    if (out == nullptr) {
        return;
    }
    const uint32_t synth = static_cast<uint32_t>(MEM_W(0, kseg0(kSynth)));
    const uint32_t player = static_cast<uint32_t>(MEM_W(0, kseg0(kSoundPlayer)));
    if (!in_rdram(synth) || !in_rdram(player)) {
        return;
    }
    auto length = [&](uint32_t link) {  // of a list linked through its first word
        int count = 0;
        for (; in_rdram(link) && count < 10000; count++) {
            link = static_cast<uint32_t>(MEM_W(0, kseg0(link)));
        }
        return count;
    };
    auto list = [&](uint32_t base, uint32_t offset) { return length(static_cast<uint32_t>(MEM_W(offset, kseg0(base)))); };
    std::fprintf(out, "%u params %d free %d alloc %d lame %d events %d\n",
                 static_cast<unsigned>(MEM_W(0, kseg0(kAudioFrameCount))), list(synth, 0x40), list(synth, 0x4),
                 list(synth, 0xC), list(synth, 0x14), list(player, 0x14));
    std::fflush(out);
}

}  // namespace

// At the start of each game frame, on the game thread: the audio frame, as func_80009400 makes it.
void conker::frame_input::make_audio_frame(uint8_t* rdram, recomp_context* hook_ctx) {
    if (!fixed_step() || MEM_BU(0, kseg0(kAudioStarted)) == 0 || MEM_BU(0, kseg0(kShuttingDown)) != 0) {
        return;
    }
    // Two retraces an audio frame: every game frame, or every second one at 60 fps.
    if (frame_rate::sixty_fps() && (g_calls++ & 1) != 0) {
        return;
    }
    // A copy of the hook's registers, with a stack frame below the hook's for the calls.
    recomp_context ctx = *hook_ctx;
    ctx.f_odd = ctx.mips3_float_mode ? &ctx.f1.u32l : &ctx.f0.u32h;  // its own odd float registers, not the hook's
    ctx.r29 = hook_ctx->r29 - 0x80;
    const gpr message = ctx.r29 + 0x78;  // an OSMesg slot in the space below the hook's frame
    const uint32_t slot = static_cast<uint32_t>(MEM_W(0, kseg0(kAudioFrameCount))) % 3;
    ctx.r4 = kseg0(static_cast<uint32_t>(MEM_W(4 * slot, kseg0(kTaskRecords))));
    ctx.r5 = kseg0(g_previous);
    // The registers the recompiled code runs on are the copy's while it runs (the call tracer and
    // anything else that asks for the thread's context, runtime/game.hpp).
    recomp_context* const thread_ctx = conker::current_context();
    conker::set_current_context(&ctx);
    func_800095A0(rdram, &ctx);
    conker::set_current_context(thread_ctx);
    log_audio_counts(rdram);
    if (static_cast<int32_t>(ctx.r2) == 0) {
        return;
    }
    // The audio thread takes the oldest task's "done" after making the next frame, so the task
    // just made is still writing its samples into RDRAM while the game's frame runs. Here the
    // task is waited for at once, so its output is in place by the frame's state hash, and the
    // records are handed out a frame later, in the order the audio thread would take them.
    //
    // Rare's scheduler starts the task, and it blocks sending a "task done" to the game thread's
    // queue when that is full (of retrace messages, after a long wait for RT64); then the game must
    // not wait here, and the "done" is taken on a later frame.
    g_in_flight++;
    const bool room = MEM_W(0, kseg0(kGameQueueCount)) + 4 < MEM_W(0, kseg0(kGameQueueSize));
    if (!room && g_in_flight > 0) {
        static uint32_t full_logged = 0;
        if (full_logged++ < 20) {
            std::printf("[conker] audio frame: the game's queue is full (%d of %d); its task's \"done\" is taken later\n",
                        static_cast<int>(MEM_W(0, kseg0(kGameQueueCount))), static_cast<int>(MEM_W(0, kseg0(kGameQueueSize))));
        }
    }
    while (room && g_in_flight > 0) {
        receive_done(rdram, ctx, hook_ctx, message);
    }
    if (!g_first) {
        if (g_finished.empty()) {
            receive_done(rdram, ctx, hook_ctx, message);  // as the audio thread would: wait for the oldest
        }
        g_previous = g_finished.front();
        g_finished.pop_front();
    }
    g_first = false;
}
