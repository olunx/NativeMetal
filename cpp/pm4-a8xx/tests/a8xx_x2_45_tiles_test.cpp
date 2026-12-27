// SPDX-License-Identifier: MIT
// Host test of the per-chip tile geometry in the A8XX planner for the Adreno X2-45 (0x44060020), the
// two-slice a8xx_gen2 chip: 64 x 32 tile alignment where the three-slice A830 / A840 have 96 x 32, and its
// own tile memory (0xa80000) below the GMEM-mode cache carve-out. The same pass is planned for the A840 to
// show that its plan is the one it had.
//
// usage: a8xx_x2_45_tiles_test

#include <cstdio>
#include <cstdlib>

#include "native_metal/command_batch.h"
#include "native_metal/resource_contract.h"
#include "pm4_a740/gmem_a740.h"
#include "pm4_a740/pm4_chip.hpp"

extern "C" NmEmitStatus nm_a8xx_plan_gmem_tiles_mrt_for_chip(uint32_t chip_id, const NmRenderPassBeginPayload *rp,
                                                           const NmRenderPassAttachmentDesc *resolve_colors,
                                                           uint32_t resolve_mask, NmA740GmemTilePlan *out_plan);

#define CHECK(c)                                                                                              \
    do {                                                                                                      \
        if (!(c)) {                                                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                 \
            std::exit(1);                                                                                     \
        }                                                                                                     \
    } while (0)

static NmRenderPassBeginPayload pass(uint32_t w, uint32_t h, bool depth) {
    NmRenderPassBeginPayload rp{};
    rp.color_count = 1;
    rp.sample_count = 1;
    rp.render_width = w;
    rp.render_height = h;
    // A linear target padded as the store needs it: rows of a 64-pixel multiple, height a multiple of 16.
    const uint32_t pw = (w + 63u) & ~63u, ph = (h + 15u) & ~15u;
    rp.colors[0].va = 0x000000010A000000ULL;
    rp.colors[0].size_bytes = pw * 4u * ph;
    rp.colors[0].width = w;
    rp.colors[0].height = h;
    rp.colors[0].stride_bytes = pw * 4u;
    rp.colors[0].pixel_format = NM_FMT_BGRA8_UNORM;
    rp.colors[0].layout = NM_LAYOUT_LINEAR;
    rp.colors[0].load_action = NM_LOAD_ACTION_CLEAR;
    rp.colors[0].store_action = NM_STORE_ACTION_STORE;
    if (depth) {
        rp.has_depth_stencil = 1;
        rp.depth_stencil.width = w;
        rp.depth_stencil.height = h;
        rp.depth_stencil.pixel_format = NM_FMT_DEPTH32_FLOAT;
        rp.depth_stencil.layout = NM_LAYOUT_TILED_6_3;
        rp.depth_stencil.load_action = NM_LOAD_ACTION_CLEAR;
        rp.depth_stencil.store_action = NM_STORE_ACTION_DONT_CARE;
    }
    return rp;
}

int main() {
    // The tablet's own screen, a 4K target, and a small one; colour alone and colour with depth.
    const uint32_t sizes[][2] = {{2196, 1464}, {3840, 2160}, {512, 512}};
    unsigned plans = 0;
    for (const auto &s : sizes) {
        for (int depth = 0; depth < 2; ++depth) {
            const NmRenderPassBeginPayload rp = pass(s[0], s[1], depth != 0);
            NmA740GmemTilePlan x{}, a{};
            CHECK(nm_a8xx_plan_gmem_tiles_mrt_for_chip(NM_ADRENO_X2_45_CHIP_ID, &rp, nullptr, 0, &x) == NM_EMIT_OK);
            CHECK(nm_a8xx_plan_gmem_tiles_mrt_for_chip(NM_ADRENO840_CHIP_ID, &rp, nullptr, 0, &a) == NM_EMIT_OK);
            CHECK(x.bin_w % NM_ADRENO_X2_45_TILE_ALIGN_W == 0 && x.bin_h % NM_ADRENO_X2_45_TILE_ALIGN_H == 0);
            CHECK(a.bin_w % NM_ADRENO840_TILE_ALIGN_W == 0 && a.bin_h % NM_ADRENO840_TILE_ALIGN_H == 0);
            CHECK(x.bin_w <= NM_ADRENO_X2_45_TILE_MAX_W && x.bin_h <= NM_ADRENO_X2_45_TILE_MAX_H);
            CHECK(x.gmem_bytes_used <= NM_ADRENO_X2_45_GMEM_USABLE_BYTES);
            CHECK(a.gmem_bytes_used <= NM_ADRENO840_GMEM_USABLE_BYTES);
            CHECK(x.tile_count_x * x.bin_w >= s[0] && x.tile_count_y * x.bin_h >= s[1]);
            CHECK(x.total_tiles == x.tile_count_x * x.tile_count_y && x.total_tiles >= a.total_tiles);
            std::printf("%ux%u%s: X2-45 %ux%u bins of %ux%u, %u bytes; A840 %ux%u bins of %ux%u\n", s[0], s[1],
                        depth ? " +depth" : "", x.tile_count_x, x.tile_count_y, x.bin_w, x.bin_h, x.gmem_bytes_used,
                        a.tile_count_x, a.tile_count_y, a.bin_w, a.bin_h);
            ++plans;
        }
    }
    CHECK(nm::a8xx_gen2_chip(NM_ADRENO_X2_45_CHIP_ID) && !nm::a8xx_gen1_chip(NM_ADRENO_X2_45_CHIP_ID));
    CHECK(nm::a8xx_num_slices(NM_ADRENO_X2_45_CHIP_ID) == 2u && nm::a8xx_num_ccu(NM_ADRENO_X2_45_CHIP_ID) == 4u);
    std::printf("PASS: %u passes planned for the X2-45 (64 x 32 alignment, 0x%x bytes) and the A840 (96 x 32)\n", plans,
                NM_ADRENO_X2_45_GMEM_USABLE_BYTES);
    return 0;
}
