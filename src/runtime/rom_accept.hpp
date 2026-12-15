#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace conker {

// What a ROM is, as far as playing it goes. The recompiled game takes its code from the US ROM's
// code (ROM 0x40 to the end of .debugger) and reads everything else from the ROM as it runs, so a ROM
// that has the same code plays whatever its assets are (an uncensored ROM changes only text and audio).
enum class RomKind {
    Original,    // the US ROM, byte for byte
    AssetsOnly,  // the US ROM's code, other assets: a ROM hack that does not touch the code
    Rejected,    // anything else; RomCheck::reason says why
};

struct RomCheck {
    RomKind kind = RomKind::Rejected;
    const char* reason = "";     // for a rejected ROM; a literal
    uint64_t hash = 0;           // XXH3-64 of the whole ROM
    uint64_t code_hash = 0;      // XXH3-64 of ROM [kRomCodeStart, kRomCodeEnd); 0 when not reached
};

// XXH3-64 of the US ROM (big-endian .z64, 64 MiB), as librecomp hashes it.
constexpr uint64_t kUsRomHash = 0x23FBBA2DBCF2FD8EULL;
constexpr size_t kUsRomSize = 0x4000000;       // 64 MiB
constexpr size_t kRomCodeStart = 0x40;         // after the header, which a hack may rename
constexpr size_t kRomCodeEnd = 0x1A37E0;       // the end of .debugger: the compressed assets start here
// XXH3-64 of the US ROM from kRomCodeStart to kRomCodeEnd.
constexpr uint64_t kUsCodeHash = 0x3C7B12470FFFD01DULL;

// Decides what `rom` (big-endian, 4-byte aligned, as librecomp stores it) is. The first test that fails
// names the reason: size, byte order, the US region code, the whole-ROM hash, then the code's hash.
RomCheck check_rom(std::span<const uint8_t> rom, uint64_t us_rom_hash, uint64_t us_code_hash);

} // namespace conker
