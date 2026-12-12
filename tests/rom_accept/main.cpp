// Checks which ROMs the game accepts (src/runtime/rom_accept.cpp): the US ROM, a ROM that changes only
// assets, and nothing else. The ROMs are made in memory, so no ROM is needed. If CONKER_TEST_US_ROM and
// CONKER_TEST_HACK_ROM name files (your own ROMs, in any byte order), the real ones are checked too.
// Exits nonzero if any check fails.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#define XXH_INLINE_ALL
#include "xxHash/xxhash.h"

#include "runtime/rom_accept.hpp"

namespace {

int checks = 0;
int failures = 0;

void check(bool ok, const char* what) {
    checks++;
    if (!ok) {
        failures++;
        std::printf("FAIL: %s\n", what);
    }
}

const char* kind_name(conker::RomKind kind) {
    return kind == conker::RomKind::Original ? "Original" : kind == conker::RomKind::AssetsOnly ? "AssetsOnly" : "Rejected";
}

void expect(const std::vector<uint8_t>& rom, uint64_t rom_hash, uint64_t code_hash, conker::RomKind want,
            const char* what) {
    const conker::RomCheck got = conker::check_rom(rom, rom_hash, code_hash);
    checks++;
    if (got.kind != want) {
        failures++;
        std::printf("FAIL: %s: got %s (%s), wanted %s\n", what, kind_name(got.kind), got.reason, kind_name(want));
    }
}

// A made-up 64 MiB big-endian ROM: the header's magic and country code, then pseudo-random bytes.
std::vector<uint8_t> make_rom() {
    std::vector<uint8_t> rom(conker::kUsRomSize);
    uint32_t state = 12345;
    for (uint8_t& byte : rom) {
        state = state * 1664525u + 1013904223u;
        byte = uint8_t(state >> 24);
    }
    rom[0] = 0x80; rom[1] = 0x37; rom[2] = 0x12; rom[3] = 0x40;
    rom[0x3E] = 'E';
    return rom;
}

uint64_t whole_hash(const std::vector<uint8_t>& rom) { return XXH3_64bits(rom.data(), rom.size()); }
uint64_t code_hash(const std::vector<uint8_t>& rom) {
    return XXH3_64bits(rom.data() + conker::kRomCodeStart, conker::kRomCodeEnd - conker::kRomCodeStart);
}

void synthetic_cases() {
    using conker::RomKind;
    const std::vector<uint8_t> us = make_rom();
    const uint64_t us_whole = whole_hash(us);
    const uint64_t us_code = code_hash(us);

    expect(us, us_whole, us_code, RomKind::Original, "the US ROM is accepted as the original");

    // Assets only: bytes changed from the first compressed asset on, in two places like the real hack's banks.
    std::vector<uint8_t> hack = us;
    hack[conker::kRomCodeEnd] ^= 0xFF;
    hack[0x1184096] ^= 0x55;
    hack[0x294887E] ^= 0xAA;
    hack[conker::kUsRomSize - 1] ^= 0x01;
    expect(hack, us_whole, us_code, RomKind::AssetsOnly, "changed assets are accepted as an asset-only ROM");

    // A hack may rename the header (ROM 0x20 to 0x3D) and change its checksum words (0x10 to 0x17).
    std::vector<uint8_t> renamed = us;
    std::memcpy(&renamed[0x20], "CONKER HACK         ", 20);
    renamed[0x10] ^= 0x01;
    expect(renamed, us_whole, us_code, RomKind::AssetsOnly, "a renamed header is accepted");

    // The code region's edges: its first and last bytes refuse, the byte after it plays.
    for (const size_t offset : {conker::kRomCodeStart, size_t{0x1000}, size_t{0x42450}, size_t{0x19EA88},
                                conker::kRomCodeEnd - 1}) {
        std::vector<uint8_t> patched = us;
        patched[offset] ^= 0x01;
        char what[96];
        std::snprintf(what, sizeof(what), "a changed code byte at 0x%zX is refused", offset);
        expect(patched, us_whole, us_code, RomKind::Rejected, what);
    }

    // Region and byte order: the header's country code and the magic word.
    for (const char region : {'P', 'J', 'D', 'U', 'e', '\0'}) {
        std::vector<uint8_t> other = us;
        other[0x3E] = uint8_t(region);
        expect(other, us_whole, us_code, RomKind::Rejected, "another region is refused");
    }
    for (const auto& magic : {std::array<uint8_t, 4>{0x37, 0x80, 0x40, 0x12}, std::array<uint8_t, 4>{0x40, 0x12, 0x37, 0x80},
                              std::array<uint8_t, 4>{0, 0, 0, 0}}) {
        std::vector<uint8_t> swapped = us;
        std::memcpy(swapped.data(), magic.data(), 4);
        expect(swapped, us_whole, us_code, RomKind::Rejected, "a ROM not in .z64 order is refused");
    }

    // Size: truncated, padded, empty and tiny.
    for (const size_t size : {size_t{0}, size_t{3}, size_t{0x40}, conker::kRomCodeEnd, conker::kUsRomSize - 4,
                              conker::kUsRomSize + 4, conker::kUsRomSize * 2}) {
        std::vector<uint8_t> sized = us;
        sized.resize(size, 0);
        char what[96];
        std::snprintf(what, sizeof(what), "a ROM of %zu bytes is refused", size);
        expect(sized, us_whole, us_code, RomKind::Rejected, what);
    }

    // A different game with the US size, header and region: nothing in common with the code.
    std::vector<uint8_t> other_game = make_rom();
    for (size_t i = conker::kRomCodeStart; i < conker::kRomCodeEnd; i += 4096) {
        other_game[i] ^= 0x80;
    }
    expect(other_game, us_whole, us_code, RomKind::Rejected, "another game's ROM is refused");

    // The result carries the hashes the log prints.
    const conker::RomCheck got = conker::check_rom(hack, us_whole, us_code);
    check(got.hash == whole_hash(hack) && got.code_hash == us_code, "the hashes are reported");
}

std::vector<uint8_t> read_rom(const char* path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    // The runtime's order: .z64. .v64 is swapped in pairs, .n64 in fours (librecomp's check_rom_start).
    if (data.size() >= 4) {
        const size_t xor_index = data[0] == 0x80 ? 0 : data[0] == 0x37 ? 1 : data[0] == 0x40 ? 3 : 0;
        for (size_t i = 0; xor_index != 0 && i + 3 < data.size(); i += 4) {
            uint8_t t[4];
            std::memcpy(t, &data[i], 4);
            for (size_t k = 0; k < 4; k++) {
                data[i + (k ^ xor_index)] = t[k];
            }
        }
    }
    return data;
}

// The hashes in rom_accept.hpp, repeated here so a change to either fails the build (CI builds this
// test without a ROM, so the real-ROM cases below cannot catch a wrong constant there).
constexpr uint64_t kPinnedUsRomHash = 0x23FBBA2DBCF2FD8EULL;
constexpr uint64_t kPinnedUsCodeHash = 0x3C7B12470FFFD01DULL;
static_assert(conker::kUsRomHash == kPinnedUsRomHash, "kUsRomHash is not the US ROM's hash");
static_assert(conker::kUsCodeHash == kPinnedUsCodeHash, "kUsCodeHash is not the US ROM's code hash");

void real_cases() {
    using conker::RomKind;
    const char* us_path = std::getenv("CONKER_TEST_US_ROM");
    const char* hack_path = std::getenv("CONKER_TEST_HACK_ROM");
    if (us_path == nullptr || hack_path == nullptr) {
        std::printf("real ROMs: skipped (CONKER_TEST_US_ROM and CONKER_TEST_HACK_ROM not set)\n");
        return;
    }
    const std::vector<uint8_t> us = read_rom(us_path);
    const std::vector<uint8_t> hack = read_rom(hack_path);
    expect(us, kPinnedUsRomHash, kPinnedUsCodeHash, RomKind::Original, "real: the US ROM is the original");
    expect(hack, kPinnedUsRomHash, kPinnedUsCodeHash, RomKind::AssetsOnly, "real: the hack is an asset-only ROM");
    check(code_hash(hack) == kPinnedUsCodeHash, "real: the hack's code hash is the US ROM's");

    // A disposable copy of the real hack with one instruction changed in each code segment.
    for (const size_t offset : {size_t{0x2000}, size_t{0x50000}, size_t{0x1A0000}}) {
        std::vector<uint8_t> patched = hack;
        patched[offset] ^= 0x01;
        expect(patched, kPinnedUsRomHash, kPinnedUsCodeHash, RomKind::Rejected, "real: a code change in the hack is refused");
    }
    std::vector<uint8_t> truncated(hack.begin(), hack.begin() + 0x2000000);
    expect(truncated, kPinnedUsRomHash, kPinnedUsCodeHash, RomKind::Rejected, "real: a truncated hack is refused");
}

} // namespace

int main() {
    synthetic_cases();
    real_cases();
    std::printf("%d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
