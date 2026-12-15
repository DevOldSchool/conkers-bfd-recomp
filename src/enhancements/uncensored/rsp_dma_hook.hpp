// Force-included into the recompiled audio microcode (build/us/rsp/aspMain.cpp, see CMakeLists.txt):
// after every RSP DMA read, conker_rsp_dma_read sees what was read. UNCENSORED lays its words over
// the MP3 stream samples there, once the RSP has decoded them (src/enhancements/mp3_streams).
#pragma once

#include "librecomp/rsp.hpp"

void conker_rsp_dma_read(uint32_t dmem_addr, uint32_t dram_addr, uint32_t length);

#undef DO_DMA_READ
#define DO_DMA_READ(rd_len)                                                              \
    (dma_rdram_to_dmem(rdram, dma_mem_address, dma_dram_address, (rd_len)),             \
     conker_rsp_dma_read(dma_mem_address, dma_dram_address, (rd_len) + 1))
