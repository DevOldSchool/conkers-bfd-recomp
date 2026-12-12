#pragma once

#include <cstdint>

#include "recomp.h"
#include "librecomp/game.hpp"

namespace conker {

// XXH3-64 of the US ROM (big-endian .z64, 64 MiB), as librecomp hashes it.
constexpr uint64_t kUsRomHash = 0x23FBBA2DBCF2FD8EULL;
constexpr char8_t kGameId[] = u8"conker_us";

recomp::GameEntry make_game_entry();

// XXH3-64 of the ROM the game last accepted (the US ROM or an asset-only hack, rom_accept.hpp), or
// kUsRomHash before any was. librecomp asks at the stored copy's check, at the ROM chosen and when the
// stored copy loads, so once the game runs this is the ROM it plays. Online play compares it.
uint64_t accepted_rom_hash();

// Native replacement for the ROM entry stub and TLB setup: clears bss, sets $sp, calls the first
// C function of the main executable.
void entrypoint(uint8_t* rdram, recomp_context* ctx);

// Runs after librecomp's generic init (ROM copied to RAM, IPL3 variables set) and before the
// entrypoint: installs the address-space windows, inflates the game overlay, registers functions.
void on_init(uint8_t* rdram, recomp_context* ctx);

// Puts a thread context into the FR=1 FPU register layout the game runs with (see game.cpp).
void use_fr1_float_mode(recomp_context* ctx);
// The thread's float environment as IEEE has it (rounding to nearest, no flush to zero).
void use_ieee_float_environment();

// The recomp context of the N64 thread running on this host thread (diagnostics).
void set_current_context(recomp_context* ctx);
recomp_context* current_context();

// Scripted buttons on controller 1 right now, N64 bit order (main.cpp), OR-ed with real input.
// Nothing is pressed unless CONKER_PRESS_START=<vi>[,<vi>...] (or CONKER_PRESS_A, the same for A)
// asks for the button to be held for 10 VIs from each listed VI.
uint16_t scripted_buttons();

// VIs since boot (main.cpp).
uint64_t current_vi();

// Implemented in overlays.cpp (which includes the generated recomp_overlays.inl).
void register_overlays();
void register_runtime_addresses();
// conker_mod_data_load and conker_mod_data_save for mods (src/runtime/mod_data.cpp).
void register_mod_data_exports();
// The mods built into the game (CONKER_EMBEDDED_MODS in CMakeLists.txt; generated embedded_mods.cpp).
void register_embedded_mods();

} // namespace conker
