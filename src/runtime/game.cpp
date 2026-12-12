#include "runtime/game.hpp"

#include <atomic>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <cfenv>
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#include "funcs.h"
#include "librecomp/mods.hpp"

#include "ultramodern/ultramodern.hpp"
#include "runtime/memory.hpp"
#include "net/net_play.hpp"
#include "runtime/rom_accept.hpp"
#include "runtime/rzip.hpp"
#include "runtime/snapshot.hpp"

namespace conker {

namespace {

// The inflated game overlay, kept from on_init for the mod loader's virtual ROM.
rzip::GameArchive g_game_archive;

// librecomp hooks a function by recompiling its MIPS again, read from the ROM N64Recomp was given:
// the virtual ROM tools/gen_syms.py builds, which is the real ROM with the inflated game code
// appended at 64 MiB and the game data after it (16-byte aligned).
std::vector<uint8_t> build_virtual_rom(std::span<const uint8_t> rom) {
    constexpr size_t kGameCodeVrom = 0x4000000;
    const size_t data_vrom = (kGameCodeVrom + g_game_archive.code.size() + 15) & ~size_t{15};
    std::vector<uint8_t> vrom(data_vrom + g_game_archive.data.size(), 0);
    std::memcpy(vrom.data(), rom.data(), std::min(rom.size(), kGameCodeVrom));
    std::memcpy(vrom.data() + kGameCodeVrom, g_game_archive.code.data(), g_game_archive.code.size());
    std::memcpy(vrom.data() + data_vrom, g_game_archive.data.data(), g_game_archive.data.size());
    return vrom;
}

// GameEntry::accept_rom: the US ROM, or one with its game code and other assets (rom_accept.hpp), with a
// line in the log for the verdict. librecomp asks at the stored copy's check, at the ROM chosen and when
// the stored copy loads, so a rejected ROM is named each time.
std::atomic<uint64_t> g_accepted_rom_hash{kUsRomHash};

bool accept_us_rom(std::span<const uint8_t> rom) {
    const RomCheck check = check_rom(rom, kUsRomHash, kUsCodeHash);
    if (check.kind != RomKind::Rejected) {
        g_accepted_rom_hash.store(check.hash, std::memory_order_relaxed);
    }
    switch (check.kind) {
        case RomKind::Original:
            std::printf("[conker] ROM accepted: the US ROM (hash %016llX)\n", (unsigned long long)check.hash);
            return true;
        case RomKind::AssetsOnly:
            std::printf("[conker] ROM accepted: the US ROM's game code with other assets, a ROM hack "
                        "(hash %016llX, code hash %016llX)\n",
                        (unsigned long long)check.hash, (unsigned long long)check.code_hash);
            return true;
        case RomKind::Rejected:
            std::printf("[conker] ROM rejected: %s (%zu bytes, hash %016llX, code hash %016llX)\n", check.reason,
                        rom.size(), (unsigned long long)check.hash, (unsigned long long)check.code_hash);
            return false;
    }
    return false;
}

} // namespace

uint64_t accepted_rom_hash() {
    return g_accepted_rom_hash.load(std::memory_order_relaxed);
}

recomp::GameEntry make_game_entry() {
    recomp::GameEntry entry{};
    entry.rom_hash = kUsRomHash;
    // Any ROM whose game code is the US ROM's plays, an asset-only ROM hack included (rom_accept.cpp).
    entry.accept_rom = accept_us_rom;
    entry.internal_name = "CONKER BFD";
    entry.display_name = "Conker's Bad Fur Day (US)";
    entry.game_id = kGameId;
    entry.mod_game_id = "conker";
    // Online, every machine runs the same frames from the same inputs, so a mod on one machine and not
    // the others would split the game apart: a session loads no mods. They are still opened, or
    // librecomp would save mods.json without them and the player's choice would be lost. The ONLINE
    // page's RESTART WITHOUT MODS (--net-no-mods) does the same for one run, so a game with mods on can
    // play online.
    entry.skip_mod_loading = net::mods_skipped();
    entry.save_type = recomp::SaveType::Eep16k;  // NFUE uses a 16 kbit EEPROM
    entry.is_enabled = true;
    entry.has_compressed_code = true;  // the game overlay is RZIP-compressed in ROM
    entry.decompression_routine = build_virtual_rom;
    entry.entrypoint_address = static_cast<gpr>(static_cast<int32_t>(0x80001000));
    entry.entrypoint = entrypoint;
    entry.on_init_callback = on_init;
    entry.thread_create_callback = [](uint8_t*, recomp_context* ctx) {
        set_current_context(ctx);
        use_fr1_float_mode(ctx);
        use_ieee_float_environment();
        snapshot::note_thread(ctx);
    };
    return entry;
}

// IPL3 leaves CP0 Status at 0x34000000 (CU0 | CU1 | FR) and libultra keeps FR set, so the game
// runs with 32 independent single-precision FPU registers. Rare's handwritten geometry code
// relies on that: it does arithmetic on odd registers ($f21, $f23, ...) and saves $f20..$f31 as
// twelve separate singles. librecomp starts every thread in the FR=0 layout, where an odd
// register is the upper half of the even one, so the generated `ctx->f_odd[...]` loads and the
// `ctx->f23.fl` arithmetic would address different storage. Switch each N64 thread to FR=1
// before it runs any recompiled code.
void use_fr1_float_mode(recomp_context* ctx) {
    constexpr uint32_t kStatusFr = 0x04000000;
    ctx->status_reg |= kStatusFr;
    ctx->f_odd = &ctx->f1.u32l;
    ctx->mips3_float_mode = 1;
}

// Every game thread's float arithmetic as IEEE has it, the same on every machine (online play runs one
// game on Macs, Linux and Windows PCs together): rounding to nearest (the game sets its own mode
// through CTC1, set_cop1_cs) and denormals kept, not flushed to zero, whatever a library the process
// loaded left the thread with (x86-64's MXCSR FTZ/DAZ, arm64's FPCR FZ and default-NaN bits).
void use_ieee_float_environment() {
    std::fesetround(FE_TONEAREST);
#if defined(__x86_64__) || defined(_M_X64)
    constexpr unsigned kFlushToZero = 0x8000;
    constexpr unsigned kDenormalsAreZero = 0x0040;
    _mm_setcsr(_mm_getcsr() & ~(kFlushToZero | kDenormalsAreZero));
#elif defined(__aarch64__)
    constexpr uint64_t kFlushToZero16 = uint64_t{1} << 19;
    constexpr uint64_t kFlushToZero = uint64_t{1} << 24;
    constexpr uint64_t kDefaultNan = uint64_t{1} << 25;
    uint64_t fpcr;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fpcr &= ~(kFlushToZero16 | kFlushToZero | kDefaultNan);
    __asm__ volatile("msr fpcr, %0" : : "r"(fpcr));
#endif
}

static thread_local recomp_context* t_current_context = nullptr;

void set_current_context(recomp_context* ctx) { t_current_context = ctx; }
recomp_context* current_context() { return t_current_context; }

void entrypoint(uint8_t* rdram, recomp_context* ctx) {
    set_current_context(ctx);
    use_fr1_float_mode(ctx);
    use_ieee_float_environment();
    snapshot::note_thread(ctx);
    // ROM 0x1000: clear bss and set the stack pointer.
    std::memset(rdram + memory::rdram_offset(memory::kBssStart), 0, memory::kBssSize);
    ctx->r29 = static_cast<gpr>(static_cast<int32_t>(memory::kInitialSp));
    // Online, every peer boots on the host's save.
    net::use_session_save();

    // ROM 0x5AB0 installs the 0x10000000 TLB alias (done natively in on_init) and jumps to
    // 0x10001050, which is func_80001050 in the decomp.
    func_80001050(rdram, ctx);
}

void on_init(uint8_t* rdram, recomp_context* /*ctx*/) {
    if (!memory::install_rdram_alias(rdram)) {
        throw std::runtime_error("failed to install the 0x10000000 RDRAM alias");
    }

    std::span<const uint8_t> rom = recomp::get_rom();
    if (rom.size() < memory::kGameArchiveEnd) {
        throw std::runtime_error("ROM is too small to contain the game archive");
    }

    // The game overlay is demand-paged through the TLB on hardware. Here the whole image is
    // made resident up front; the paging routines in main are stubbed out.
    rzip::GameArchive archive = rzip::parse_game_archive(
        rom.subspan(memory::kGameArchiveRom, memory::kGameArchiveEnd - memory::kGameArchiveRom));
    std::printf("[conker] game archive: %zu code chunks, %zu code bytes, %zu data bytes\n",
                archive.code_chunk_count, archive.code.size(), archive.data.size());
    // Each mod, built in or installed, and whether it runs this time (the MODS page switches them).
    for (const recomp::mods::ModDetails& mod : recomp::mods::get_all_mod_details("conker")) {
        const bool on = recomp::mods::is_mod_enabled(mod.mod_id) || recomp::mods::is_mod_auto_enabled(mod.mod_id);
        std::printf("[conker] mod %s %s: %s\n", mod.mod_id.c_str(), mod.version.to_string().c_str(),
                    on && !net::mods_skipped() ? "on" : "off");
    }

    if (!memory::make_window_accessible(rdram, memory::kGameCodeVram, archive.code.size())) {
        throw std::runtime_error("failed to map the game code window");
    }
    memory::write_image(rdram, memory::kGameCodeVram, archive.code);
    g_game_archive = std::move(archive);

    // Main's startup inflates the game data itself (through recompiled code), so it is not
    // written here; doing so would be harmless but would hide a failure in that path.

    if (!memory::make_window_accessible(rdram, memory::kDebuggerVram, memory::kDebuggerSize)) {
        throw std::runtime_error("failed to map the debugger window");
    }
    memory::write_image(rdram, memory::kDebuggerVram, rom.subspan(memory::kDebuggerRom, memory::kDebuggerSize));

    // Uncached (KSEG1) windows outside the runtime's committed 512 MiB: RCP registers at
    // 0xA4000000 (reads return 0, writes are absorbed; register-driven DMA is replaced by
    // native routines, see ultra_extras.cpp), the cartridge ROM at
    // 0xB0000000, cart domain-2 registers at 0xBC000000 (func_800038E0 points there) and PIF RAM
    // at 0xBFC00000. The ROM copy lets direct ROM reads work; the others absorb hardware pokes.
    constexpr uint32_t kRomKseg1 = 0xB0000000, kCartDom2 = 0xBC000000, kPifRam = 0xBFC00000;
    constexpr uint32_t kRcpRegisters = 0xA4000000;  // SP, DP, MI, VI, AI, PI, RI, SI registers
    if (!memory::make_window_accessible(rdram, kRcpRegisters, 0x900000) ||
        !memory::make_window_accessible(rdram, kRomKseg1, rom.size()) ||
        !memory::make_window_accessible(rdram, kCartDom2, 0x1000) ||
        !memory::make_window_accessible(rdram, kPifRam, 0x1000)) {
        throw std::runtime_error("failed to map the KSEG1 windows");
    }
    memory::write_image(rdram, kRomKseg1, rom);

    // IPL3 variables librecomp's generic init leaves at zero. The idle thread only starts the
    // main thread when osCicId reports the CIC-6105 Conker shipped with (func_800010F8).
    const gpr os_cic_id = static_cast<gpr>(static_cast<int32_t>(0x80000310));  // MEM_* want sign-extended addresses
    MEM_W(0, os_cic_id) = 0x17D9;

    // Rare's code reads the current thread through libultra's `__osRunningThread` (0x8002BE00,
    // following __osActiveQueue at 0x8002BDFC) instead of the OS accessors.
    ultramodern::set_running_thread_address(static_cast<int32_t>(0x8002BE00));

    register_runtime_addresses();
}

} // namespace conker
