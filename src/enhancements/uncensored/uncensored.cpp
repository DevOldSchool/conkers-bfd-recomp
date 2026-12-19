// UNCENSORED: see uncensored.hpp. Its words are read from files beside the game (assets() below).
#include "enhancements/uncensored/uncensored.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <utility>

#include "enhancements/status.hpp"
#include "recomp.h"
#include "librecomp/game.hpp"
#include "runtime/game.hpp"
#include "runtime/snapshot.hpp"
#include "enhancements/switches.hpp"
#include "net/net_play.hpp"
#include "platform/process.hpp"


namespace {

std::atomic<bool> g_enabled{[] {
    const char* value = std::getenv("CONKER_UNCENSORED");
    return value != nullptr && value[0] == '1';
}()};  // the debug menu switches it

// The game's own decode against the offline one fills.cuf is timed by (FFmpeg): as the mixer loads
// it, a stream runs one MP3 frame (576 samples) behind and at 0.871 of the level (measured on the
// intro's streams and stream 395, 2026-12-14: 1-4 % apart after both). CONKER_UNCENSORED_OFFSET
// (samples) moves the fills further, for checking.
constexpr int32_t kGameOffset = -576;
constexpr float kGameLevel = 0.871f;
int32_t offset() {
    static const int32_t value = [] {
        const char* v = std::getenv("CONKER_UNCENSORED_OFFSET");
        return v != nullptr ? static_cast<int32_t>(std::strtol(v, nullptr, 10)) : 0;
    }();
    return value;
}

constexpr int32_t kFade = 88;  // 4 ms at 22050 Hz

// The generated words ship as files beside the game, not inside it: their AI models' licenses allow
// only non-commercial use (assets/uncensored/NOTICE.md), unlike the GPL-3.0 program. They are in an
// uncensored folder next to the executable, or in the app's Resources on macOS; the build and the
// packaging scripts put them there.
struct Assets {
    std::vector<unsigned char> fills;    // fills.cuf (tools/uncensored/build_fills.py)
    std::vector<unsigned char> samples;  // samples.cup (tools/uncensored/build_samples.py)
    bool present = false;
};

std::vector<unsigned char> read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return file ? std::vector<unsigned char>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>())
                : std::vector<unsigned char>();
}

const Assets& assets() {
    static const Assets loaded = [] {
        Assets a;
        const std::filesystem::path exe = conker::process::executable_path();
        if (exe.empty()) {
            std::printf("[conker] uncensored: the game's own folder is unknown, so UNCENSORED is unavailable\n");
            return a;
        }
        const std::filesystem::path dir = exe.parent_path();
        for (const std::filesystem::path& folder : {dir / "uncensored", dir / ".." / "Resources" / "uncensored"}) {
            std::error_code error;
            if (!std::filesystem::is_regular_file(folder / "fills.cuf", error)) {
                continue;
            }
            a.fills = read_file(folder / "fills.cuf");
            a.samples = read_file(folder / "samples.cup");
            a.present = !a.fills.empty() && !a.samples.empty();
            break;
        }
        if (!a.present) {
            std::printf("[conker] uncensored: no uncensored/fills.cuf and samples.cup beside the game, so "
                        "UNCENSORED is unavailable\n");
        }
        return a;
    }();
    return loaded;
}

uint32_t le32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint16_t le16(const unsigned char* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

// stream -> fills, parsed once. The samples are copied out of the file, which is little-endian bytes.
struct Table {
    std::map<uint32_t, std::vector<conker::uncensored::Fill>> streams;
    std::vector<std::vector<int16_t>> storage;
};

const Table& table() {
    static const Table parsed = [] {
        Table t;
        const std::vector<unsigned char>& file = assets().fills;
        const unsigned char* p = file.data();
        const unsigned char* end = p + file.size();
        if (end - p < 12 || std::memcmp(p, "CUF1", 4) != 0 || le32(p + 8) != 22050) {
            std::printf("[conker] uncensored: fills.cuf is not usable\n");
            return t;
        }
        const uint32_t count = le32(p + 4);
        p += 12;
        t.storage.reserve(count);
        for (uint32_t i = 0; i < count; i++) {
            if (end - p < 12) {
                break;
            }
            const uint32_t stream = le16(p);
            const int32_t start = static_cast<int32_t>(le32(p + 4));
            const uint32_t length = le32(p + 8);
            p += 12;
            if (static_cast<size_t>(end - p) < static_cast<size_t>(length) * 2) {
                break;
            }
            std::vector<int16_t> samples(length);
            for (uint32_t s = 0; s < length; s++) {
                samples[s] = static_cast<int16_t>(le16(p + s * 2));
            }
            p += static_cast<size_t>(length) * 2;
            t.storage.push_back(std::move(samples));
            t.streams[stream].push_back({start + offset(), static_cast<int32_t>(length), t.storage.back().data()});
        }
        return t;
    }();
    return parsed;
}

// The subtitles: for each censored US text, the words for its censor runs (subtitle_words.inc).
struct CensoredText {
    int32_t scene;
    uint8_t script;
    int16_t text;
    const char* words[5];
};
constexpr CensoredText kCensored[] = {
#include "enhancements/uncensored/subtitle_words.inc"
};

inline gpr kseg0(uint32_t address) { return static_cast<gpr>(static_cast<int32_t>(address)); }

constexpr uint32_t kScene = 0x800BE9F0;        // D_800BE9F0: the scene the texts are loaded for
constexpr uint32_t kSlotScripts = 0x800C35E8;  // D_800C35E8[slot]: the script loaded in each slot
// Our subtitles, each copied fresh when a bubble opens (the bubble writes into its text: it turns
// page separators into ends while it counts pages), in a ring so a bubble still showing keeps its
// own. Above the game's 4 MiB, clear of the port's other scratch areas.
constexpr uint32_t kTextRing = 0x80560000;
constexpr uint32_t kTextSize = 0x400;
constexpr uint32_t kTextCount = 16;
uint32_t g_next_text = 0;

bool log_texts() {
    static const bool on = [] {
        const char* v = std::getenv("CONKER_UNCENSORED_LOG");
        return v != nullptr && v[0] == '1';
    }();
    return on;
}

}  // namespace

void conker::uncensored::register_snapshot_fields(uint8_t* rdram) {
    // Snapshots only copy the first 4 MiB. Keep both the current bubbles (including any
    // page breaks the game has already changed) and the destination of the next one.
    snapshot::add("uncensored.text", rdram + (kTextRing & 0x1FFFFFFF), kTextCount * kTextSize);
    snapshot::add("uncensored.next_text", &g_next_text, sizeof(g_next_text));
}

// Called at 0x150247A8 in func_1502460C, the script command that opens a speech bubble, with $a0 the
// text it is about to show (the loaded script's own copy), $a1 the script slot * 4 and $t5 the text
// index. A censored text is copied with each censor run written as its word, and $a0 points at the
// copy. A run is an optional 0xA6 (pulse), colour codes (0xA2-0xA4) and at least two grawlix icons
// (0xB2-0xB5), spaces between, and an optional 0xA1 (normal again) after its last icon; the word
// replaces all of it, so the text after it is drawn as normal.
extern "C" void conker_uncensored_text(uint8_t* rdram, recomp_context* ctx) {
    if (!conker::uncensored::enabled()) {
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(ctx->r5) >> 2;
    const int16_t text = static_cast<int16_t>(ctx->r13);
    const int32_t scene = MEM_W(0, kseg0(kScene));
    const uint8_t script = MEM_BU(0, kseg0(kSlotScripts + slot));
    const CensoredText* entry = nullptr;
    for (const CensoredText& c : kCensored) {
        if (c.scene == scene && c.script == script && c.text == text) {
            entry = &c;
            break;
        }
    }
    if (entry == nullptr) {
        return;
    }
    std::vector<uint8_t> in;
    for (gpr at = ctx->r4; in.size() < kTextSize; at++) {
        const uint8_t byte = MEM_BU(0, at);
        if (byte == 0) {
            break;
        }
        in.push_back(byte);
    }
    std::vector<uint8_t> out;
    size_t run = 0;
    for (size_t i = 0; i < in.size();) {
        // A run starts at 0xA6 or a colour code (0xA2-0xA4) or an icon, never at a space, and needs
        // two icons: a colour code alone colours ordinary text.
        size_t last = 0;
        int icons = 0;
        const uint8_t head = in[i];
        if (head == 0xA6 || (head >= 0xA2 && head <= 0xA4) || (head >= 0xB2 && head <= 0xB5)) {
            for (size_t j = i; j < in.size(); j++) {
                const uint8_t b = in[j];
                const bool icon = b >= 0xB2 && b <= 0xB5;
                const bool colour = b >= 0xA2 && b <= 0xA4;
                if (j > i && !icon && !colour && b != ' ') {
                    break;
                }
                if (j == i && b == 0xA6) {
                    continue;
                }
                if (!icon && !colour && b != ' ') {
                    break;
                }
                if (icon) {
                    icons++;
                    last = j;
                }
            }
        }
        if (icons < 2) {
            last = 0;
        }
        if (last == 0) {
            out.push_back(in[i++]);
            continue;
        }
        size_t end = last + 1;
        if (end < in.size() && in[end] == 0xA1) {
            end++;
        }
        const char* word = run < 5 ? entry->words[run] : nullptr;
        run++;
        if (word == nullptr) {
            out.insert(out.end(), in.begin() + static_cast<std::ptrdiff_t>(i), in.begin() + static_cast<std::ptrdiff_t>(end));
        } else {
            // A word starting with '+' joins the text before it, one ending with '+' the text after
            // (the US text keeps the spaces its symbols filled: "fan", "tastic", "head"). Otherwise a
            // run right against a word ("up the" then the run) keeps the words apart.
            const auto letter = [](uint8_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
            size_t length = std::strlen(word);
            const bool join_before = length > 0 && word[0] == '+';
            const bool join_after = length > 1 && word[length - 1] == '+';
            if (join_before) {
                word++;
                length--;
                while (!out.empty() && out.back() == ' ') {
                    out.pop_back();
                }
            } else if (!out.empty() && letter(out.back())) {
                out.push_back(' ');
            }
            if (join_after) {
                length--;
            }
            out.insert(out.end(), word, word + length);
            if (join_after) {
                while (end < in.size() && in[end] == ' ') {
                    end++;
                }
            } else if (end < in.size() && letter(in[end])) {
                out.push_back(' ');
            }
        }
        i = end;
    }
    if (out.size() >= kTextSize) {
        return;  // never: the words are shorter than the texts allow
    }
    const uint32_t address = kTextRing + (g_next_text++ % kTextCount) * kTextSize;
    for (size_t i = 0; i < out.size(); i++) {
        MEM_B(static_cast<int32_t>(i), kseg0(address)) = static_cast<int8_t>(out[i]);
    }
    MEM_B(static_cast<int32_t>(out.size()), kseg0(address)) = 0;
    ctx->r4 = kseg0(address);
    if (log_texts()) {
        std::printf("[conker] uncensored: subtitle %d/%u/%d, %zu runs\n", scene, script, text, run);
    }
}

// CONKER_UNCENSORED_PLAY=<from>:<to>: the game plays stream <to> where it would play <from>, to hear
// (or dump) a stream with words without reaching its scene. Called at the entry of __conker_audio_1263C (0x1001263C)
// (stream, volume, pan), which starts every dialogue stream.
extern "C" void conker_uncensored_swap_stream(uint8_t* /*rdram*/, recomp_context* ctx) {
    static const std::pair<int32_t, int32_t> swap = [] {
        int from = -1, to = -1;
        if (const char* v = std::getenv("CONKER_UNCENSORED_PLAY"); v != nullptr) {
            std::sscanf(v, "%d:%d", &from, &to);
        }
        return std::pair<int32_t, int32_t>{from, to};
    }();
    if (swap.first >= 0 && !conker::net::active() && static_cast<int32_t>(ctx->r4) == swap.first) {
        ctx->r4 = swap.second;
    }
}

// US sound numbers are one-based. In Barry + Co, 572 plays sample 534,
// the looping censor tone. Sound 4 is a separate short effect and must stay intact.
// Use only the bats' own one-shot calls. Never replay an arbitrary last sound.
namespace {
constexpr uint32_t kBatTone = 572;
constexpr uint32_t kBatScene = 1;
constexpr uint32_t kFirstBat = 116;
constexpr uint32_t kLastBat = 119;
constexpr uint64_t kBatInterval = 90;
std::atomic<uint64_t> g_batCall{0};
}  // namespace

extern "C" void conker_uncensored_sound(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t sound = static_cast<uint16_t>(ctx->r5);
    const bool bat = sound >= kFirstBat && sound <= kLastBat;
    if ((!bat && sound != kBatTone) || !conker::uncensored::enabled() ||
        MEM_W(0, kseg0(kScene)) != kBatScene) {
        return;
    }
    const uint64_t now = conker::current_vi();
    if (bat) {
        g_batCall.store((now << 8) | sound, std::memory_order_relaxed);
        return;
    }
    const uint64_t call = g_batCall.load(std::memory_order_relaxed);
    // The first call is also safe on a mid-cutscene restore without sound history.
    const uint32_t replacement = call && now - (call >> 8) <= kBatInterval
        ? static_cast<uint32_t>(call & 0xff) : kFirstBat;
    ctx->r5 = replacement;
    if (log_texts()) {
        std::printf("[conker] uncensored: bat tone 572 replaced with call %u\n", replacement);
    }
}

// Sound samples with the bleep inside them (the cog's "[bleep] off!", multiplayer taunts): their
// patched ADPCM bytes (assets/uncensored/samples.cup, tools/uncensored/build_samples.py) are laid
// over the sample as the game reads it from the ROM, through the runtime's ROM-read hook
// (tools/patches/n64modernruntime-rom-read-hook.patch). The ROM itself is unchanged.
namespace {
struct SamplePatch {
    uint32_t rom_offset;
    std::vector<uint8_t> bytes;
};

const std::vector<SamplePatch>& sample_patches() {
    static const std::vector<SamplePatch> patches = [] {
        std::vector<SamplePatch> out;
        const std::vector<unsigned char>& file = assets().samples;
        const unsigned char* p = file.data();
        const unsigned char* end = p + file.size();
        const auto be32 = [](const unsigned char* q) {
            return (static_cast<uint32_t>(q[0]) << 24) | (q[1] << 16) | (q[2] << 8) | q[3];
        };
        if (end - p < 8 || std::memcmp(p, "CUS1", 4) != 0) {
            return out;
        }
        const uint32_t count = be32(p + 4);
        p += 8;
        for (uint32_t i = 0; i < count && end - p >= 8; i++) {
            const uint32_t offset = be32(p), length = be32(p + 4);
            p += 8;
            if (static_cast<size_t>(end - p) < length) {
                break;
            }
            out.push_back({offset, std::vector<uint8_t>(p, p + length)});
            p += length;
        }
        return out;
    }();
    return patches;
}

void patch_rom_read(uint8_t* rdram, gpr ram_address, uint32_t physical_addr, size_t num_bytes) {
    if (!conker::uncensored::enabled()) {
        return;
    }
    const uint64_t from = physical_addr - 0x10000000u;
    const uint64_t to = from + num_bytes;
    for (const SamplePatch& patch : sample_patches()) {
        const uint64_t start = std::max<uint64_t>(from, patch.rom_offset);
        const uint64_t stop = std::min<uint64_t>(to, patch.rom_offset + patch.bytes.size());
        for (uint64_t at = start; at < stop; at++) {
            MEM_B(static_cast<int32_t>(at - from), ram_address) = static_cast<int8_t>(patch.bytes[at - patch.rom_offset]);
        }
    }
}

const bool g_rom_hook = [] {
    recomp::set_rom_read_hook(patch_rom_read);
    return true;
}();
}  // namespace

bool conker::uncensored::available() { return assets().present; }

bool conker::uncensored::enabled() { return g_enabled.load(std::memory_order_relaxed) && available(); }

const std::vector<conker::uncensored::Fill>* conker::uncensored::fills(uint32_t stream) {
    if (!enabled()) {
        return nullptr;
    }
    const Table& t = table();
    auto it = t.streams.find(stream);
    return it == t.streams.end() ? nullptr : &it->second;
}

bool conker::uncensored::overlaps(const std::vector<Fill>& fills, int32_t first, uint32_t count) {
    const int32_t last = first + static_cast<int32_t>(count);
    for (const Fill& fill : fills) {
        if (fill.start + kGameOffset < last && fill.start + kGameOffset + fill.length > first) {
            return true;
        }
    }
    return false;
}

void conker::uncensored::overlay(const std::vector<Fill>& fills, int32_t first, int16_t* samples, uint32_t count) {
    for (const Fill& fill : fills) {
        const int32_t start = fill.start + kGameOffset;
        const int32_t from = std::max(first, start);
        const int32_t to = std::min(first + static_cast<int32_t>(count), start + fill.length);
        for (int32_t p = from; p < to; p++) {
            const int32_t into = p - start;
            const int32_t edge = std::min(into, fill.length - 1 - into);
            const float own = samples[p - first];
            const float word = fill.samples[into] * kGameLevel;
            const float mix = edge >= kFade ? 1.0f : static_cast<float>(edge) / kFade;
            samples[p - first] = static_cast<int16_t>(word * mix + own * (1.0f - mix));
        }
    }
}

nlohmann::json conker::status::uncensored() {
    return enhancement("uncensored", "Uncensored", conker::uncensored::enabled(), "CONKER_UNCENSORED");
}

conker::switches::Switch conker::switches::uncensored() {
    // The host controls this switch because subtitles and sample patches change game memory.
    return {"UNCENSORED", conker::uncensored::enabled, [](bool on) { g_enabled.store(on); }};
}
