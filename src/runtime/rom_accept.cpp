#include "runtime/rom_accept.hpp"

#define XXH_INLINE_ALL
#include "xxHash/xxhash.h"

namespace conker {

namespace {

constexpr uint32_t kRomMagic = 0x80371240;   // the first word of a big-endian ROM
constexpr size_t kCountryCode = 0x3E;        // 'E': the US region (NFUE)

uint32_t word_at(std::span<const uint8_t> rom, size_t offset) {
    return (uint32_t(rom[offset]) << 24) | (uint32_t(rom[offset + 1]) << 16) |
           (uint32_t(rom[offset + 2]) << 8) | uint32_t(rom[offset + 3]);
}

} // namespace

RomCheck check_rom(std::span<const uint8_t> rom, uint64_t us_rom_hash, uint64_t us_code_hash) {
    RomCheck result;
    if (rom.size() != kUsRomSize) {
        result.reason = "the size is not the US ROM's (64 MiB): a truncated or padded ROM";
        return result;
    }
    if (word_at(rom, 0) != kRomMagic) {
        result.reason = "not in big-endian (.z64) byte order";
        return result;
    }
    if (rom[kCountryCode] != 'E') {
        result.reason = "not the US region (the header's country code is not 'E')";
        return result;
    }
    result.hash = XXH3_64bits(rom.data(), rom.size());
    if (result.hash == us_rom_hash) {
        result.kind = RomKind::Original;
        return result;
    }
    // The code is the same ROM bytes the recompiler read, so a match here means every function the
    // game runs is the one this build was made from; what differs is only data the game reads on demand.
    result.code_hash = XXH3_64bits(rom.data() + kRomCodeStart, kRomCodeEnd - kRomCodeStart);
    if (result.code_hash != us_code_hash) {
        result.reason = "its game code (ROM 0x40 to 0x1A37E0) differs from the US ROM's: only ROMs that change "
                        "assets alone can play";
        return result;
    }
    result.kind = RomKind::AssetsOnly;
    return result;
}

} // namespace conker
