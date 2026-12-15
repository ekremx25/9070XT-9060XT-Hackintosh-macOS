// xlat12_ib_draw_selftest.inc — part of xlat12_ib.c: captured draw self-test and public-tree fallback
#ifdef XLAT12_APPLE_FIXTURES
uint32_t xlat12_ib_draw_selftest(void)
{
    static uint32_t o[1022], mod[1022];
    const uint32_t n = 1022u;
    const xlat12_draw_profile *pf = xlat12_ib_m2tri_profile();
    xlat12_draw_stats ds;
    uint32_t bits = 0, len = 0, v = 0;
    if (xlat12_ib_translate_draw(pf, kR44DrawInjIb, n, o, &len, &ds) == 0u && len == n) {
        bits |= 1u;
        int same = ds.draw_in_at == 0x3dfu;
        for (uint32_t k = ds.draw_in_at; same && k < n; k++) if (o[k] != kR44DrawInjIb[k]) same = 0;
        if (same) bits |= 2u;
        uint32_t ba = 0, bo = 0;
        if (xlat12_ib_draw_verify(o, n, &ba, &bo) == 0u) bits |= 4u;
        int rh = xlat12_ib_find_set(o, n, 0xb224u, &v) && v == 0x04000289u;
        rh = rh && xlat12_ib_find_set(o, n, 0xb240u, &v) && v == 0x00003000u;
        rh = rh && xlat12_ib_find_set(o, n, 0xb244u, &v) && v == 0x00000004u;
        rh = rh && xlat12_ib_find_set(o, n, 0x28a98u, &v) && v == pf->vs_stages_en;
        rh = rh && xlat12_ib_find_set(o, n, 0x3096cu, &v) && v == pf->ge_cntl;
        rh = rh && xlat12_ib_find_set(o, n, 0x28c44u, &v) && v == pf->binner_cntl0;
        rh = rh && xlat12_ib_find_set(o, n, 0x28b4cu, &v) && v == pf->ngg_subgrp_cntl;
        rh = rh && xlat12_ib_find_set(o, n, 0x28b38u, &v) && v == pf->gs_max_vert_out;
        rh = rh && xlat12_ib_find_set(o, n, 0x30998u, &v) && v == pf->gs_out_prim_type;   /* 0.0.215 */
        rh = rh && xlat12_ib_find_set(o, n, 0x28648u, &v) && v == pf->spi_shader_idx_format;   /* 0.0.216 */
        rh = rh && !xlat12_ib_find_set(o, n, 0xb120u, &v) && !xlat12_ib_find_set(o, n, 0x28b54u, &v);
        if (rh) bits |= 8u;
        xlat12_ib_census c; xlat12_ib_census_run(o, n, &c);
        if (c.dma_data == 0u && c.ctxctl_other == 0u && ds.prefetch_nopped == 2u && ds.ctxctl_dropped == 1u &&
            c.draws == 1u && c.reg_cls[XLAT12_CLS_UNKNOWN] >= 0u) bits |= 16u;
    }
    {   /* refusal controls: a non-zero write to a listed unnamed address, and a second draw */
        uint32_t ok = 0;
        for (uint32_t k = 0; k < n; k++) mod[k] = kR44DrawInjIb[k];
        for (uint32_t k = 0; k + 2u < n; k++)            /* [029b] SET_CONTEXT_REG 0x286dc = 0 -> 1 */
            if (mod[k] == 0xC0016900u && mod[k + 1] == ((0x286dcu - 0x28000u) >> 2)) { mod[k + 2] = 1u; break; }
        if (xlat12_ib_translate_draw(pf, mod, n, o, &len, &ds) == XLAT12_ERR_UNKNOWN_REG && ds.err_reg == 0x286dcu) ok++;
        /* 0.0.307, a DELIBERATE CHANGE: a second draw used to REFUSE with DRAW_SHAPE. It is now translated -
         * a real client frame has 9 draws in one of Apple's encoder segments - and what must hold is that BOTH draws stay
         * at their own dword index, which is the in-place contract the whole layout rests on. The refusal control moves to
         * a stream with NO draw, which still refuses. */
        for (uint32_t k = 0; k < n; k++) mod[k] = kR44DrawInjIb[k];
        mod[0x3ec] = 0xC0012D00u; mod[0x3ed] = 3u; mod[0x3ee] = 2u;   /* a second DRAW_INDEX_AUTO in the tail NOP */
        mod[0x3ef] = 0xC0041000u;                                       /* the rest of that NOP stays a NOP */
        if (xlat12_ib_translate_draw(pf, mod, n, o, &len, &ds) == 0u && ds.draws == 2u && len == n &&
            o[0x3df] == mod[0x3df] && o[0x3e0] == mod[0x3e0] && o[0x3e1] == mod[0x3e1] &&
            o[0x3ec] == mod[0x3ec] && o[0x3ed] == mod[0x3ed] && o[0x3ee] == mod[0x3ee]) ok++;
        for (uint32_t k = 0; k < n; k++) mod[k] = kR44DrawInjIb[k];
        mod[0x3df] = 0xC0011000u; mod[0x3e0] = 0u; mod[0x3e1] = 0u;   /* the only draw becomes a 3-dword NOP: no draw at all */
        if (xlat12_ib_translate_draw(pf, mod, n, o, &len, &ds) == XLAT12_IB_ERR_DRAW_SHAPE && ds.err_op == 0u) ok++;
        if (ok == 3u) bits |= 32u;
    }
    {   /* 0.0.217: the ring/CU block's exact dwords for base 0x4005A0000, last before the pad; the draw keeps its offset.
         * 0.0.219: + SPI_SHADER_PGM_LO/HI_GS = 0 (the merged GS stage's s0:s1) */
        static const xlat12_draw_extra ex = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, 0u, 0u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const xlat12_draw_extra bad = { 0x4005A1000ull, XLAT12_RSRC3_GS_CU_EN, 0u, 0u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const uint32_t want[19] = { 0xC0047900u, 0x00000444u, 0x12355123u, 0x0001544Du, 0x0004005Au, 0x00020015u,
                                           0xC0047900u, 0x00000268u, 0x000400B2u, 0x00002000u, 0x000400F2u, 0x0C6E07FEu,
                                           0xC0017600u, 0x00000087u, 0xFFFFFDFDu,
                                           0xC0027600u, 0x00000084u, 0x00000000u, 0x00000000u };
        /* 0.0.502: r44's region 0 writes DB_SHADER_CONTROL, so DB_SPI_VRS_CENTER_LOCATION = 0 (mesa
         * ac_cmdbuf.c:702) is merged in front of it (d_vrs_prefollow) and the block itself is unchanged: checked by value */
        uint32_t ok = 0;
        if (xlat12_ib_translate_draw_ex(pf, &ex, kR44DrawInjIb, n, o, &len, &ds) == 0u && len == n && ds.ring_dwords == 19u &&
            ds.gs_sgpr0_dwords == XLAT12_GS_SGPR0_DWORDS && (ds.ring_ptr_stages & 6u) == 6u &&   /*: GS appended, HS in place */
            ds.draw_in_at == 0x3dfu && ds.draw_out_len >= 19u && xlat12_ib_draw_verify(o, n, 0, 0) == 0u &&
            xlat12_ib_find_set(o, n, XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION, &v) && v == 0u) {
            int same = 1;
            for (uint32_t k = 0; k < 19u; k++) if (o[ds.draw_out_len - 19u + k] != want[k]) same = 0;
            for (uint32_t k = ds.draw_in_at; same && k < n; k++) if (o[k] != kR44DrawInjIb[k]) same = 0;
            if (same) ok++;
        }
        if (xlat12_ib_translate_draw_ex(pf, &bad, kR44DrawInjIb, n, o, &len, &ds) == XLAT12_IB_ERR_RING) ok++;
        if (ok == 2u) bits |= 64u;
    }
    {   /* 0.0.218: the preamble delta on top of the ring/CU block. 0.0.219: RSRC2_GS keeps Apple's USER_SGPR 8
         * (0x10), PGM_LO/HI_GS are written, and the retired flag 0x2 is refused */
        static const xlat12_draw_extra ex2 = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, XLAT12_EXTRA_PREAMBLE, 0u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const xlat12_draw_extra ex3 = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, XLAT12_EXTRA_PREAMBLE | 0x2u, 0u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const struct { uint32_t a, v; } chk[] = {
            { 0xb22cu, 0x00000010u }, { 0xb210u, 0u }, { 0xb214u, 0u }, { 0xb0c0u, 0x7u }, { 0xb2c8u, 0u }, { 0xb2d4u, 0u }, { 0xb0d4u, 0u }, { 0xb4c8u, 0u },
            { 0x2882cu, 0u }, { 0x28a80u, 0u }, { 0x28c4cu, 0x00800000u }, { 0x30950u, 0x7F9A80E1u }, { 0x30980u, 0u },
            { 0x31128u, 0x00008A4Du }, { 0x3112cu, 0x00401123u }, { 0xb21cu, XLAT12_RSRC3_GS_CU_EN }, { 0x309acu, 0x0C6E07FEu },
            { XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION, 0u } /* 0.0.502 */ };
        int ok = xlat12_ib_translate_draw_ex(pf, &ex2, kR44DrawInjIb, n, o, &len, &ds) == 0u && len == n &&
                 ds.ring_dwords == 19u + XLAT12_PREAMBLE_DWORDS && ds.preamble_dwords == XLAT12_PREAMBLE_DWORDS &&
                 ds.vs_user_sgpr == 8u && ds.draw_in_at == 0x3dfu &&
                 o[0x3df] == kR44DrawInjIb[0x3df] && xlat12_ib_draw_verify(o, n, 0, 0) == 0u;
        for (uint32_t k = 0; ok && k < sizeof chk / sizeof chk[0]; k++)
            ok = xlat12_ib_find_set(o, n, chk[k].a, &v) && v == chk[k].v;
        ok = ok && xlat12_ib_translate_draw_ex(pf, &ex3, kR44DrawInjIb, n, o, &len, &ds) == XLAT12_ERR_ARG;
        if (ok) bits |= 128u;
    }
    {   /* 0.0.220: the raster/CB delta on top of the ring/CU block.
         * 0.0.389 (notes 881): WITHOUT the preamble delta, where this block used PREAMBLE|RASTER through 0.0.388.
         * Change A spends 7 of this stream's pad dwords (the reused PA_SC_HIZ_INFO/HIS_INFO pair, 4, plus the
         * synthesized PA_SC_HISZ_CONTROL packet, 3) and had measured preamble+raster+rings as leaving exactly
         * ONE spare dword here, so the two blocks together no longer fit r44. That is checked POSITIVELY below
         * rather than dropped. Raster alone is what the armed path sets and what measured REQUIRED. */
        static const xlat12_draw_extra ex4 = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, XLAT12_EXTRA_RASTER, 0u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const xlat12_draw_extra ex4b = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, XLAT12_EXTRA_PREAMBLE | XLAT12_EXTRA_RASTER, 0u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const struct { uint32_t a, v; } chk4[] = {
            { 0x28c68u, 0u }, { 0x28c70u, XLAT12_CB0_FDCC_CONTROL }, { 0x283d0u, 0u }, { 0x283e0u, 0u }, { 0x28bc0u, 0u },
            { 0x28f00u, XLAT12_CB_MEM0_INFO }, { 0x28c64u, 0u }, { 0x28c6cu, 0u }, { 0xb210u, 0u }, { 0xb22cu, 0x10u },
            { XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION, 0u } /* 0.0.502 */ };
        int ok = xlat12_ib_translate_draw_ex(pf, &ex4, kR44DrawInjIb, n, o, &len, &ds) == 0u && len == n &&
                 ds.ring_dwords == 19u + XLAT12_RASTER_DWORDS && ds.raster_dwords == XLAT12_RASTER_DWORDS &&
                 ds.raster_follow == 2u && ds.draw_in_at == 0x3dfu && o[0x3df] == kR44DrawInjIb[0x3df] &&
                 xlat12_ib_draw_verify(o, n, 0, 0) == 0u;
        for (uint32_t k = 0; ok && k < sizeof chk4 / sizeof chk4[0]; k++)
            ok = xlat12_ib_find_set(o, n, chk4[k].a, &v) && v == chk4[k].v;
        /* 0.0.389: the reused pair IS emitted (Apple writes it in this stream) and PA_SC_HISZ_CONTROL sits beside it */
        ok = ok && ds.reused_regs == 2u && ds.reused_nonzero == 0u && ds.hisz_control == 1u &&
             xlat12_ib_find_set(o, n, 0x28b94u, &v) && v == 0u &&
             xlat12_ib_find_set(o, n, 0x28b98u, &v) && v == 0u &&
             xlat12_ib_find_set(o, n, XLAT12_G12_PA_SC_HISZ_CONTROL, &v) && v == XLAT12_PA_SC_HISZ_CONTROL;
        /* 0.0.389: and preamble+raster together no longer fit this stream - stated, not silently lost */
        ok = ok && xlat12_ib_translate_draw_ex(pf, &ex4b, kR44DrawInjIb, n, o, &len, &ds) == XLAT12_IB_ERR_TOO_LONG;
        if (ok) bits |= 256u;
    }
    {   /* 0.0.224: two r44 segments end to end split into two with one draw each, and both translate in place; a stream
         * that begins at a trailer-shaped or state packet is not a segment start */
        static uint32_t two[2048], so[1022];
        static const xlat12_draw_extra ex5 = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, XLAT12_EXTRA_RASTER, 0u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};   /* 0.0.389: raster only, see bit 256 */
        for (uint32_t s2 = 0; s2 < 2u; s2++) {
            two[1024u * s2] = XLAT12_SEG_HEAD0; two[1024u * s2 + 1u] = XLAT12_SEG_HEAD1;
            for (uint32_t k = 0; k < n; k++) two[1024u * s2 + 2u + k] = kR44DrawInjIb[k];
        }
        xlat12_ib_segment sg[4];
        uint32_t tot = 0;
        const uint32_t ns = xlat12_ib_segments(two, 2048u, sg, 4u, &tot);
        int ok = ns == 2u && tot == 2u && sg[0].head == 0u && sg[0].start == 2u && sg[0].end == 1024u && sg[1].head == 1024u &&
                 sg[1].start == 1026u && sg[1].end == 2048u && sg[0].draws == 1u && sg[1].draws == 1u && sg[1].draw_at == 1026u + 0x3dfu;
        for (uint32_t s2 = 0; ok && s2 < 2u; s2++)
            ok = xlat12_ib_translate_draw_ex(pf, &ex5, &two[sg[s2].start], sg[s2].end - sg[s2].start, so, &len, &ds) == 0u &&
                 len == 1022u && so[0x3df] == kR44DrawInjIb[0x3df];
        ok = ok && xlat12_ib_segments(&two[2], 2046u, sg, 4u, &tot) == 0u && tot == 0u;
        ok = ok && xlat12_ib_segments(two, 2048u, sg, 1u, &tot) == 1u && tot == 2u;   /* more starts than slots: counted, not filled */
        if (ok) bits |= 512u;
    }
    {   /* 0.0.224: the ablation flags emit Apple's own SPI_SHADER_IDX_FORMAT / VGT_GS_OUT_PRIM_TYPE values (r44: both 0) */
        static const xlat12_draw_extra ex6 = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, XLAT12_EXTRA_APPLE_IDXFMT | XLAT12_EXTRA_APPLE_OUTPRIM, 0u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        int ok = xlat12_ib_translate_draw_ex(pf, &ex6, kR44DrawInjIb, n, o, &len, &ds) == 0u && len == n &&
                 xlat12_ib_find_set(o, n, 0x30998u, &v) && v == 0u && xlat12_ib_find_set(o, n, 0x28648u, &v) && v == 0u &&
                 xlat12_ib_draw_verify(o, n, 0, 0) == 0u;
        ok = ok && xlat12_ib_translate_draw_ex(pf, 0, kR44DrawInjIb, n, o, &len, &ds) == 0u &&
             xlat12_ib_find_set(o, n, 0x30998u, &v) && v == pf->gs_out_prim_type && xlat12_ib_find_set(o, n, 0x28648u, &v) &&
             v == pf->spi_shader_idx_format;
        if (ok) bits |= 1024u;
    }
    {   /* 0.0.226: PGM_LO/HI_GS carry the ring-offsets table VA when given (low / high 32 bits), a misaligned table VA or one
         * without a ring base is refused, the attribute-ring descriptor matches Mesa's layout for the 0x400800000 rings, and
         * GS_OUT_CONFIG_PS is 0x400 for a pair without parameters and 0x800 for one parameter and one interpolant */
        static const xlat12_draw_extra ex7 = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, 0u, 0x4005A0000ull + XLAT12_GE_RING_DESC_OFF, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const xlat12_draw_extra ex8 = { 0x4005A0000ull, XLAT12_RSRC3_GS_CU_EN, 0u, 0x4005A0000ull + XLAT12_GE_RING_DESC_OFF + 4u, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const xlat12_draw_extra ex9 = { 0u, XLAT12_RSRC3_GS_CU_EN, 0u, 0x401020000ull, 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        uint32_t d[4];
        int ok = xlat12_ib_translate_draw_ex(pf, &ex7, kR44DrawInjIb, n, o, &len, &ds) == 0u && len == n &&
                 xlat12_ib_find_set(o, n, 0xb210u, &v) && v == 0x01020000u && xlat12_ib_find_set(o, n, 0xb214u, &v) && v == 4u &&
                 xlat12_ib_draw_verify(o, n, 0, 0) == 0u;
        ok = ok && xlat12_ib_translate_draw_ex(pf, &ex8, kR44DrawInjIb, n, o, &len, &ds) == XLAT12_IB_ERR_RING &&
             xlat12_ib_translate_draw_ex(pf, &ex9, kR44DrawInjIb, n, o, &len, &ds) == XLAT12_IB_ERR_RING;
        xlat12_attr_ring_descriptor(0x400800000ull, XLAT12_GE_RING_TOTAL, d);
        ok = ok && d[0] == 0x00800000u && d[1] == 0xC0000004u && d[2] == 0x00A80000u && d[3] == 0x0043FFACu;
        int v0 = -1, v1 = -1, f0 = -1, f1 = -1;
        for (uint32_t k = 0; k < XLAT12_SHADER_ID_COUNT; k++) {
            const xlat12_shader_id *sid = &kXlat12ShaderIds[k];
            if (sid->stage == 1u && sid->io == 0u && v0 < 0) v0 = (int)k;
            if (sid->stage == 1u && sid->io == 1u && v1 < 0) v1 = (int)k;
            if (sid->stage == 0u && sid->io == 0u && f0 < 0) f0 = (int)k;
            if (sid->stage == 0u && sid->io == 1u && f1 < 0) f1 = (int)k;
        }
        xlat12_draw_profile pp;
        ok = ok && v0 >= 0 && v1 >= 0 && f0 >= 0 && f1 >= 0 && xlat12_ib_profile_for(v0, f0, &pp) == 0u && pp.gs_out_config_ps == 0x400u &&
             xlat12_ib_profile_for(v1, f1, &pp) == 0u && pp.gs_out_config_ps == 0x800u;
        if (ok) bits |= 2048u;
    }
    {   /* 0.0.265: a RELOCATED vertex program. SPI_SHADER_PGM_LO/HI_ES name our own arena VA rather than
         * re-homing Apple's value, the gfx10 slot is gone, the output still verifies, and a relocation that is not
         * 256-byte aligned (PGM_LO is VA >> 8) or sits at or above 2^48 is REFUSED rather than silently truncated. */
        const uint64_t rva = 0x23F0000000ull + XLAT12_RELOC_ARENA_OFF;      /* our ring VA + the arena offset */
        /* positional static const, as the ex7..ex9 block above: this file compiles as C11 AND as C++17
         * under -Werror (make kextcheck), where a compound literal is a clang extension. */
        static const xlat12_draw_extra exr    = { 0u, 0u, 0u, 0u, 0x23F0000000ull + XLAT12_RELOC_ARENA_OFF, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const xlat12_draw_extra exbad1 = { 0u, 0u, 0u, 0u, 0x23F0000000ull + XLAT12_RELOC_ARENA_OFF + 0x80u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        static const xlat12_draw_extra exbad2 = { 0u, 0u, 0u, 0u, 1ull << 48, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        uint32_t lo = 0, hi = 0;
        int ok = xlat12_ib_translate_draw_ex(pf, &exr, kR44DrawInjIb, n, o, &len, &ds) == 0u && len == n &&
                 xlat12_ib_find_set(o, n, 0xb224u, &lo) && lo == (uint32_t)(rva >> 8) &&
                 xlat12_ib_find_set(o, n, 0xb218u, &hi) && hi == (uint32_t)(rva >> 40) &&
                 !xlat12_ib_find_set(o, n, 0xb120u, &v) && !xlat12_ib_find_set(o, n, 0xb124u, &v) &&
                 xlat12_ib_draw_verify(o, n, 0, 0) == 0u;
        /* the VA the kext reconstructs from the two halves is the one we asked for */
        ok = ok && ((((uint64_t)(hi & 0xFFu)) << 40) | ((uint64_t)lo << 8)) == rva;
        /* and without a relocation the slot is re-homed exactly as before */
        ok = ok && xlat12_ib_translate_draw_ex(pf, 0, kR44DrawInjIb, n, o, &len, &ds) == 0u &&
             xlat12_ib_find_set(o, n, 0xb224u, &v) && v == 0x04000289u;
        ok = ok && xlat12_ib_translate_draw_ex(pf, &exbad1, kR44DrawInjIb, n, o, &len, &ds) == XLAT12_IB_ERR_RING &&
             xlat12_ib_translate_draw_ex(pf, &exbad2, kR44DrawInjIb, n, o, &len, &ds) == XLAT12_IB_ERR_RING;
        if (ok) bits |= 4096u;
    }
    return bits;
}
#else  /* !XLAT12_APPLE_FIXTURES: no captured control stream in the public tree - the self-test cannot pass, so callers REFUSE */
uint32_t xlat12_ib_draw_selftest(void) { return 0u; }
#endif
