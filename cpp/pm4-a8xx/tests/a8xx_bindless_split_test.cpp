// SPDX-License-Identifier: MIT
// Host test on the A8XX instance: a command stream split into a second IB segment sets the graphics descriptor bases
// again (upstream 6790a6d, for A7XX there), and the null texture descriptor of an unbound Tier-2 slot in the A8XX layout.
#include "pm4_a8xx/a8xx_instance.h"
#include "pm4_a740/ib_writer.hpp"
#include "pm4_a8xx/descriptors_a8xx.h"
#include "a8xx_enums.xml.h"
#include "a8xx_descriptors.xml.h"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>

int main() {
    uint32_t null_desc[16];
    for (uint32_t &w : null_desc) w = 0xAAAAAAAAu;
    assert(nm_a8xx_pack_null_texture_descriptor(nullptr) == NM_EMIT_ERR_INVALID_ARGUMENT);
    assert(nm_chip_pack_null_texture_descriptor(NM_ADRENO_X2_45_CHIP_ID, null_desc) == NM_EMIT_OK);
    assert(null_desc[0] == 0u && null_desc[2] == A8XX_TEX_MEMOBJ_2_SAMPLES(MSAA_ONE));
    assert(null_desc[1] == A8XX_TEX_MEMOBJ_1_TYPE(A6XX_TEX_BUFFER));
    assert(null_desc[3] == (A8XX_TEX_MEMOBJ_3_FMT(FMT6_8_8_8_8_UNORM) | A8XX_TEX_MEMOBJ_3_SWAP(WZYX) |
                            A8XX_TEX_MEMOBJ_3_SWIZ_X(A8XX_SWIZ_ZERO) | A8XX_TEX_MEMOBJ_3_SWIZ_Y(A8XX_SWIZ_ZERO) |
                            A8XX_TEX_MEMOBJ_3_SWIZ_Z(A8XX_SWIZ_ZERO) | A8XX_TEX_MEMOBJ_3_SWIZ_W(A8XX_SWIZ_ZERO)));
    assert(null_desc[4] == A8XX_TEX_MEMOBJ_4_TILE_MODE(TILE6_LINEAR));
    for (uint32_t k = 5u; k < 16u; ++k) assert(null_desc[k] == 0u);
    uint32_t a7[16];
    assert(nm_chip_pack_null_texture_descriptor(NM_ADRENO740_CHIP_ID, a7) == NM_EMIT_OK);
    assert(a7[2] == A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_BUFFER) && a7[4] == 0u);

    for (const bool known : {false, true}) {
        nm::pm4::IbLimits lim{};
        lim.max_dwords_per_ib = 768u;
        lim.max_bo_refs_per_ib = 32u;
        lim.max_relocs_per_ib = 64u;
        lim.max_segments = 4u;
        lim.chip_id = NM_ADRENO_X2_45_CHIP_ID;
        nm::pm4::IbWriter w(lim);
        assert(w.ensure_budget(64u, 2u, 0u, NM_IB_SEG_CONTAINS_RENDER_PASS) == NM_EMIT_OK);
        const uint64_t tex = 0x110004000ULL, smp = 0x110008000ULL;
        const NmResourceToken tok_tex{901u, 1u, NM_RES_DESCRIPTOR_POOL, 0u}, tok_smp{902u, 1u, NM_RES_DESCRIPTOR_POOL, 0u};
        assert(w.add_bo_ref(NmResourceToken{900u, 1u, NM_RES_DESCRIPTOR_POOL, 0u}) == NM_EMIT_OK);  // work before the split
        if (known) {
            w.set_graphics_bindless(2u, tex, tok_tex);
            w.set_graphics_bindless(3u, smp, tok_smp);
            w.set_graphics_bindless(8u, tex, tok_tex);  // no such slot: ignored
        }
        assert(w.prepare_segment_for_pass(760u, 2u, 0u, NM_IB_SEG_CONTAINS_RENDER_PASS) == NM_EMIT_OK);
        assert(w.segment_count() == 2u);
        nm::pm4::SegmentedBatch sb{};
        assert(w.finish(sb) == NM_EMIT_OK && sb.segments.size() == 2u);
        const auto &seg = sb.segments[1];
        assert(((seg.flags & NM_IB_SEG_REQUIRES_STATE_RESTORE) != 0u) == known);
        std::map<uint32_t, uint32_t> regs;
        for (size_t i = seg.word_offset, end = seg.word_offset + seg.word_count; i < end;) {
            const uint32_t hdr = sb.words[i];
            if (hdr >> 28u == 4u) {
                const uint32_t reg = (hdr >> 8u) & 0x3FFFFu, cnt = hdr & 0x7Fu;
                for (uint32_t k = 0; k < cnt; ++k) regs[reg + k] = sb.words[i + 1u + k];
                i += 1u + cnt;
            } else {
                assert(hdr >> 28u == 7u);
                i += 1u + (hdr & 0x7FFFu);
            }
        }
        for (const uint32_t slot : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u}) {
            const uint64_t va = slot == 2u ? tex : slot == 3u ? smp : 0ULL;
            const auto want = __SP_GFX_BINDLESS_BASE_DESCRIPTOR<A8XX>(slot, {.desc_size = BINDLESS_DESCRIPTOR_64B, .qword = va});
            assert(regs.count(want.reg) == (known && va ? 1u : 0u));
            if (known && va) assert((static_cast<uint64_t>(regs[want.reg]) | static_cast<uint64_t>(regs[want.reg + 1u]) << 32u) == want.value);
        }
        uint32_t refs = 0u;
        for (uint32_t i = 0; i < seg.bo_ref_count; ++i) {
            const auto id = sb.bo_refs[seg.bo_ref_start + i].id;
            refs += id == 901u || id == 902u;
        }
        assert(refs == (known ? 2u : 0u));
    }
    std::puts("PASS: A8XX: descriptor bases set again after a split, null texture descriptor");
}
