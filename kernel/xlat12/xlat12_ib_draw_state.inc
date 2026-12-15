// xlat12_ib_draw_state.inc — part of xlat12_ib.c: bound program pair, user data and resource reads
/* 0.0.307: the bound program pair as the stream writes it, and the profile derived from it. `cur` is used
 * only when the caller supplied a resolver; otherwise `base` is used throughout and the output is 0.0.306's byte for
 * byte. `res_*` is the pair `cur` was derived from, so the resolver is called once per CHANGE, not once per write. */
typedef struct {
    uint32_t vs_lo, vs_hi, ps_lo, ps_hi;
    uint64_t res_vs, res_ps;
    xlat12_draw_profile cur;
    int have;
    /* 0.0.313: the last SPI_PS_IN_CONTROL written BEFORE the draw being built, and whether one was written
     * at all. Recorded unconditionally - before the resolver gate below - because the guard that reads it must work even
     * for a caller that supplies no resolver, and because "never seen" has to be distinguishable from "seen as zero". */
    uint32_t ps_in_ctl, ps_in_seen;
    /* (XLAT12_EXTRA_INLINE_DESC): for fragment user-data slots 0..15, the OUTPUT dword holding the value THIS translation
     * last wrote there (ud_seen bit k = written), and which of those positions already hold a gfx12 record (ud_done), so a
     * record two draws share is translated once and a re-written slot starts gfx10 again. Recorded whatever the flag, read
     * only under it. */
    uint32_t ud_pos[16], ud_seen, ud_done;
    /* build 0.0.453 item 1 (Fix E, inv-f84/REPORT.txt): the USER_SGPR count of SPI_SHADER_PGM_RSRC2_PS as
     * WRITTEN BY THIS TRANSLATION (the same field d_reg derives into ds->ps_user_sgpr from the raw gfx10 register
     * value, kept here per-translation instead of on the shared xlat12_draw_stats so the REDIRECTED rung below can
     * read it). `ps_usg_seen` distinguishes "RSRC2_PS was never written in this translation" (keep refusing - a
     * program whose own USER_SGPR count is unknown might still read the slot) from "seen, and it is 0" (ds->ps_user_sgpr
     * alone cannot make that distinction). Recorded unconditionally at both SET_SH_REG and SET_SH_REG_INDEX writes of
     * gfx10 SPI_SHADER_PGM_RSRC2_PS (0xb02c), whether or not the register emits (d_reg always emits it). */
    uint32_t ps_usg, ps_usg_seen;
    /*: the OUTPUT dword holding the last value this translation wrote to each of the four gfx12 ring-offsets
     * destinations the stream itself can name - PS lo 0xb030, PS hi 0xb034, HS lo 0xb410, HS hi 0xb414 - and a bit per
     * position saying it is valid. Recorded unconditionally, read only by d_rings when there is a ring base. */
    uint32_t ptr_pos[4], ptr_seen;
    /* 0.0.391: the same record for the VERTEX stage's thirty-two user-data slots - the OUTPUT
     * dword this translation last wrote each of SPI_SHADER_USER_DATA_VS_0..31 to, and a bit per slot saying it was
     * written at all. Kept separately from `ud_pos` because the two stages have separate user-data spaces and because
     * d_ud_note is keyed on "the gfx12 address equals the gfx10 one", which is true of PS and false of VS (the VS slots
     * are re-homed onto USER_DATA_GS_n, +0x100). Recorded unconditionally, read only by the table step's export. */
    uint32_t vsud_pos[32], vsud_seen;
    /* D4-PRIME-FIXES.md item 4 (D4-4),  — THE INDEX BUFFER IN FORCE, reset per SEGMENT (this struct is
     * zeroed once per xlat12_ib_translate_draw_ex call, the same scope R1-MEMDST.md Q6's INDEX_BASE tracking used).
     * `ib_base` is INDEX_BASE's client VA (lo & ~1 | (hi & 0xFFFF) << 32); `ib_size` is INDEX_BUFFER_SIZE's body (an
     * index COUNT, not bytes); `ib_type` is the INDEX_TYPE value (& 3) from either the dedicated INDEX_TYPE packet or
     * a SET_UCONFIG_REG/_INDEX write to dword offset 0x243 (F48 uses the latter: 0x20000243), with `ib_type_seen`
     * distinguishing "never written" (decline) from a legitimately-zero value - DPair's own zero-init cannot do that
     * for `ib_type` alone, since 0 is DX_INDEX_16 in-range, not "unset". */
    uint64_t ib_base;
    uint32_t ib_size, ib_type, ib_type_seen;
    /* build 0.0.487 (XLAT12_EXTRA_CS_ELIDE, COMPUTE-N.md Q6 P2) — THE COMPUTE STATE THIS TRANSLATION WROTE, compared
     * on the fly: `cs_ok` bit b (d_cs_bit) = compute register b was last written IN THIS TRANSLATION with N's exact value
     * (a later different value clears it); `cs_lo`/`cs_hi` the last PGM_LO/HI, `cs_ud0` the last USER_DATA_0 (the V#
     * base). Zeroed with the rest of DPair once per translation, so nothing is ever inherited from outside it. Written
     * and read ONLY under the flag. */
    uint32_t cs_ok, cs_lo, cs_hi, cs_ud0;
    /* build 0.0.502 (xlat12_ib.h XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION): 0 while region 0 is open and
     * DB_SPI_VRS_CENTER_LOCATION has not been written; XLAT12_VRS_PREFOLLOW once it was written in front of the stream's own
     * gfx12 DB_SHADER_CONTROL (d_vrs_prefollow); XLAT12_VRS_CLOSED once region 0 is over (set by the caller after d_rings,
     * whose fallback packet covers a region 0 that wrote no DB_SHADER_CONTROL). Zeroed with the rest of DPair. */
    uint32_t vrs_state;
    /* build 0.0.535 (XLAT12_EXTRA_NCLEAR, switch 91): the OUTPUT dword where the current run of compute-register-only
     * SET_SH_REG / SET_SH_REG_INDEX packets began (`nc_run_out`), valid while `nc_run_ok` - any other packet ends the run (a
     * DISPATCH_DIRECT leaves it for the elision to read). Written and read ONLY under the flag; zeroed with the rest. */
    uint32_t nc_run_out, nc_run_ok, nc_run_in;   /* 0.0.535 fix round (a): nc_run_in = the run's first INPUT dword */
    /* build 0.0.536 (XLAT12_EXTRA_RECT2D, switch 92): THE PRIMITIVE STATE THIS TRANSLATION WROTE, packed: [5:0] the last
     * VGT_PRIMITIVE_TYPE PRIM_TYPE (0x30908, plain or _INDEX SET_UCONFIG_REG), XLAT12_R2D_PRIM_SEEN once one was written; [23:16]
     * the last VGT_GS_OUT_PRIM_TYPE value this translation emitted (d_reg's override of Apple's 0x28a6c, or d_r2d_draw's own
     * write), XLAT12_R2D_GSO_SEEN once one was. Recorded whatever the flag (it changes no output), read only under it. */
    uint32_t r2d;
    /* build 0.0.537 (XLAT12_EXTRA_PWS, switch 93): bit 1 the flag is set (the barriers are counted), bit 0 THIS pass converts
     * them (the flag is set and the pass is not the fallback); 0 OFF. Set right after the zeroing, read only by d_region's
     * pass-through branch and d_pws. */
    uint32_t pws;
    /* build 0.0.539 (xlat12_ib.h XLAT12_PWS_SLOT_*): the INPUT dword of the Apple top-of-pipe wait slot d_region marked after
     * d_pws converted the barrier 10 dwords before it; 0 none. Set only in a converting pass, dropped by the NOP branch when it meets
     * exactly that dword, cleared at the end of every region. */
    uint32_t pws_slot;
} DPair;
#define XLAT12_R2D_PRIM_SEEN 0x100u
#define XLAT12_R2D_LAST_RECT 0x200u      /* the last draw d_r2d_draw decided was a RECTLIST (bookkeeping; decides nothing) */
#define XLAT12_R2D_GSO_SEEN  0x1000000u
#define XLAT12_VRS_PREFOLLOW 1u
#define XLAT12_VRS_CLOSED    2u
#define D_VS_UD0   0xb130u   /* gfx10.3 SPI_SHADER_USER_DATA_VS_0 byte address; _31 is 0xb1ac (d_reg re-homes the range) */
#define D_VS_UDN   32u
#define D_PS_UD0   0xb030u   /* gfx10.3 SPI_SHADER_USER_DATA_PS_0 byte address (the draw policy passes it through unchanged).
                              * - IS THE PASS-THROUGH A SECOND DEFECT? Partly. In arm5's committed frame the only PS
                              * user-data pair Apple wrote was 0xffffffff / 0xffffffff, and we copied it. There are two
                              * mechanisms, not one: (a) we never emitted a ring-offsets pointer to PS at all, and (b) Apple's
                              * own value reaches 0xb030/0xb034 unchanged. In the FIRST region they collapse into one defect,
                              * because d_rings() is emitted LAST in region 0 (xlat12_ib.c: the `dk == 0u` extra-block call,
                              * after d_region), so the write lands AFTER the pass-through and wins. For draws in regions
                              * 1..N-1 the pass-through is a SEPARATE, STILL-OPEN defect: Apple can rewrite the pair after our
                              * only emission and we would copy it again. NOT fixed here - suppressing or re-writing a register
                              * Apple names is a behaviour change with its own blast radius, and arm5's frame is 1 segment.
                              * Note too that 0xffffffff_ffffffff does not explain the observed fault VA 0xa70059a80000, so the
                              * all-ones value is evidence of a missing pointer, NOT of the faulting address. */
#define D_PS_UDN   16u

/*: the in-place position of a value just written to one of the four ring-offsets destinations (last dword emitted).
 * Keyed on the GFX12 address, not the gfx10 one, because the HS pair is a MOVED entry (g12 != g10) while the PS pair is
 * identical - see d_rings for what is done with these. */
static void d_ptr_note(DPair *p, uint32_t g12, uint32_t pos)
{
    if (!p) return;
    uint32_t k;
    if (g12 == 0xb030u) k = 0u; else if (g12 == 0xb034u) k = 1u;
    else if (g12 == 0xb410u) k = 2u; else if (g12 == 0xb414u) k = 3u; else return;
    p->ptr_pos[k] = pos; p->ptr_seen |= 1u << k;
}

/*: the in-place position of a PS user-data value the emitter has just written (it is the last dword emitted). */
static void d_ud_note(DPair *p, uint32_t g10, uint32_t pos)
{
    if (!p || g10 < D_PS_UD0 || g10 >= D_PS_UD0 + 4u * D_PS_UDN) return;
    const uint32_t k = (g10 - D_PS_UD0) >> 2;
    p->ud_pos[k] = pos; p->ud_seen |= 1u << k; p->ud_done &= ~(1u << k);
}

/* 0.0.391: the in-place position of a VERTEX user-data value just emitted. Keyed on the GFX10
 * address, because that is the one the ABI rows and the stream both speak; d_reg re-homes it to USER_DATA_GS_n. */
static void d_vsud_note(DPair *p, uint32_t g10, uint32_t pos)
{
    if (!p || g10 < D_VS_UD0 || g10 >= D_VS_UD0 + 4u * D_VS_UDN) return;
    const uint32_t k = (g10 - D_VS_UD0) >> 2;
    p->vsud_pos[k] = pos; p->vsud_seen |= 1u << k;
}

/* build 0.0.449 item 2 (F2, review of 0.0.448) — THE PS/VS USER-DATA DWORD RANGE, in the SAME dword-index
 * space `reg_identical`/operand_ok already key registers by (xlat12_lookup's own addressing: dword_index << 2 ==
 * the byte address xlat12_tables.h rows use). O(1) overlap test, so a long auto-increment WRITE_DATA needs NO
 * per-dword loop and therefore no cap (the review's own finding: 0.0.448's 64-dword cap missed a longer write
 * that ran into the range from below). `first`/`last` are INCLUSIVE dword indices. */
#define D_PS_DW0 (D_PS_UD0 >> 2)
#define D_VS_DW0 (D_VS_UD0 >> 2)
/* Exported (not `static`) so a test can drive the exact O(1) arithmetic directly, at any magnitude - the
 * "no cap" and "off-by-one" properties are properties of THIS function, and a test that could only reach it
 * through a real packet would need a genuinely 65+-register-long run of OTHER real, XLAT12_CLS_IDENTICAL
 * registers immediately below the PS or VS range to demonstrate the old cap's failure, which this ISA does not
 * offer (the SH_REG block's own room below PS is 12 dwords; the PS-to-VS gap is 48). Exposing the pure function
 * is exactly the established convention (xlat12_class11_row_ok, xlat12_table_img_desc). */
int xlat12_ud_range_hits(uint32_t first, uint32_t last)
{
    if (last < first) { const uint32_t t = first; first = last; last = t; }   /* defensive: never trust caller order */
    if (first <= D_PS_DW0 + D_PS_UDN - 1u && last >= D_PS_DW0) return 1;
    if (first <= D_VS_DW0 + D_VS_UDN - 1u && last >= D_VS_DW0) return 1;
    return 0;
}

/* build 0.0.453 item 5 (inv-f84/REPORT.txt, XLAT12_EXTRA_DESC_INV_APPLE_HEAD's own check) - see that
 * flag's own comment in xlat12_ib.h for the CONFIRMED evidence. `in[0]` is checked, never a draw-local offset: the
 * caller (xlat12_ib_translate_draw_ex) is always handed one SEGMENT's own dwords starting at index 0. */
int xlat12_ib_head_acquire_mem_covers(const uint32_t *in, uint32_t n, uint32_t needMask)
{
    if (!in || n < 8u) return 0;
    const uint32_t h = in[0];
    if (((h >> 8) & 0xFFu) != 0x58u) return 0;            /* PACKET3 opcode ACQUIRE_MEM */
    if (((h >> 16) & 0x3FFFu) != 6u) return 0;            /* the header's own count FIELD: PACKET3(ACQUIRE_MEM, 6) */
    const uint32_t gcr = in[7];                            /* header + 6 body dwords: ..., POLL_INTERVAL, GCR_CNTL */
    return (gcr & needMask) == needMask;
}

/* build 0.0.449 item 3 (F4, MIB-A1-PATH.md B2) — a non-proven CONTEXT_CONTROL clears the WHOLE carry: it
 * asks the CP to restore per-context state from Apple's gfx10 shadow, which this translator does not track, so
 * any PS/VS value it carried up to this point can no longer be trusted as "what Apple's stream last wrote" -
 * the shadow restore might have changed it by a path this library never saw. Takes the carry directly (may be
 * NULL - a no-op - matching every other carry access, which the caller already gates on the flag). */
static void d_ud_carry_clear(xlat12_ud_carry *carry)
{
    if (!carry) return;
    for (uint32_t z = 0; z < sizeof *carry / sizeof(uint32_t); z++) ((uint32_t *)carry)[z] = 0u;
}

/* build 0.0.448 item 1, build 0.0.449 item 1 (F1: moved off a file-scope static onto CALLER-OWNED
 * `ex->ud_carry` - see xlat12_ud_carry's own comment in xlat12_ib.h) — record Apple's RAW input value for a PS
 * or VS user-data slot, unconditionally (called for every SET_SH_REG / SET_SH_REG_INDEX write to either range,
 * regardless of whether d_reg goes on to emit it). Last write wins, exactly like d_ud_note/d_vsud_note's own
 * "in-place position" bookkeeping - both are updated from the SAME stream in the SAME order. The caller passes
 * NULL when the carry is not in use (the flag off, or - defensively - if ever asked without one); a NULL carry
 * is a no-op, never a crash. */
static void d_ud_carry_note(xlat12_ud_carry *carry, uint32_t g10, uint32_t val)
{
    if (!carry) return;
    if (g10 >= D_PS_UD0 && g10 < D_PS_UD0 + 4u * D_PS_UDN) {
        const uint32_t k = (g10 - D_PS_UD0) >> 2;
        carry->ps_val[k] = val; carry->ps_ok |= 1u << k;
    }
    if (g10 >= D_VS_UD0 && g10 < D_VS_UD0 + 4u * D_VS_UDN) {
        const uint32_t k = (g10 - D_VS_UD0) >> 2;
        carry->vs_val[k] = val; carry->vs_ok |= 1u << k;
    }
}

/* 0.0.398: the ONE identity the fill-colour retarget gates on, matched by NAME from the generated table
 * (xlat12_shader_ids.h) rather than by a hand-copied index - the table's order is generated, so an index here would be
 * a second copy of generated data that a regeneration could silently invalidate. Libc-free; the loop is over short
 * literals and runs only under XLAT12_EXTRA_FILL_COLOR. */
static int d_name_is(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static int d_is_fill_color_id(uint32_t id)
{
    return id < XLAT12_SHADER_ID_COUNT && d_name_is(kXlat12ShaderIds[id].name, "ws_B_ColorFill");
}

/* 0.0.398 ( DESIGN items 1-2): THE FILL-COLOUR RETARGET. `ws_B_ColorFill` does not clear with a constant -
 * it LOADS its colour from a 16-byte float4 at the VA its SPI_SHADER_USER_DATA_PS_2/_3 pair names (measured: the pair
 * 0x000c0110 / 0x00000004 = the plain 64-bit VA 0x4000c0110 in arm21's frame 1), and the draw policy passes that pair
 * through verbatim. At each draw whose in-force fragment identity is ws_B_ColorFill, replace the pair with
 * ex->fill_color_va - IN PLACE in the already-translated output, so every other dword of the segment is byte-identical.
 *
 * WHY THE DRAW AND NOT d_reg. The pair is two registers the emitter writes one dword at a time; the 64-bit value is
 * only known once BOTH are in the output, and the identity is only known once the fragment program address has been
 * resolved. d_ud_note records each PS user-data slot's output position as it is emitted, so at the draw both halves and
 * the in-force identity are in hand - which is what this needs and what d_reg cannot see. It is applied like
 * d_inline_desc / d_table_desc, the translator's two other in-place rewrites at a draw. NOTHING here runs with the flag
 * off, so the output is byte-identical by construction.
 *
 * THE PAIR IS A PLAIN 64-BIT POINTER, not a PGM_LO/HI-style VA>>8 pair: word 2 is bits[31:0] and word 3 is bits[63:32]
 * ('s own measurement, and measured the same shape for the plane frame's s2:s3).
 *
 * FAIL-CLOSED (item 2). Not one dword is written unless the flag is set (the caller's job), the in-force PS identity is
 * ws_B_ColorFill, and BOTH slots were written by THIS translation - an inherited pair is a value this translation never
 * saw. A pair that does not reconstruct to a 64-bit VA in WindowServer's range [0x4_00000000, 0x8_00000000) is left
 * alone too: that is the observed shape and anything else is not a colour buffer we understand. Every refusal counts
 * fill_color_refused and changes nothing; a success counts fill_color_retargeted and records the old and new VAs. */
/* build 0.0.536 fix round: noinline, pinning 0.0.535's code shape - the one-block retry in xlat12_ib_translate_draw_ex made the
 * compiler start inlining this into it (+0x150 on that frame); out of line it costs exactly what it cost at 0.0.535. */
static __attribute__((noinline)) void d_fill_color(const xlat12_draw_profile *cp, const xlat12_draw_extra *ex, const DPair *p, uint32_t *out,
                         xlat12_draw_stats *ds)
{
    if (!d_is_fill_color_id(cp->ps_id)) return;
    if (((p->ud_seen >> 2) & 1u) == 0u || ((p->ud_seen >> 3) & 1u) == 0u) { ds->fill_color_refused++; return; }
    const uint32_t lo = out[p->ud_pos[2]], hi = out[p->ud_pos[3]];
    const uint64_t old_va = ((uint64_t)hi << 32) | (uint64_t)lo;
    if (old_va < 0x400000000ull || old_va >= 0x800000000ull) { ds->fill_color_refused++; return; }
    out[p->ud_pos[2]] = (uint32_t)ex->fill_color_va;
    out[p->ud_pos[3]] = (uint32_t)(ex->fill_color_va >> 32);
    ds->fill_color_retargeted++;
    ds->fill_color_old = old_va;
    ds->fill_color_new = ex->fill_color_va;
}

/* D8 (D4-PRIME-FIXES.md item 8,  (B)) — CAP AFTER DEDUPE. Appends `ptrVa` to ds->rs_ptr[], deduping BY
 * PAGE first: a pointer whose page is already present is not appended again (the same physical page named twice is
 * not a different fact - the SAME direction gfx_cp_build.h's n48_cp_merge_dedup already dedupes the frame-level
 * union in). So N distinct pointer VALUES that all land on FEWER than XLAT12_RS_PTR_MAX distinct PAGES never
 * overflow this list, even when N itself is large; only a genuinely NEW page can ever set `rs_over`. Named
 * `d_rs_ptr_add` (D4-PRIME-FIXES.md item 8's own name) - it did not exist before 0.0.441: the two call sites below
 * each carried their own copy of the raw "append, or set rs_over past the cap" pair. */
static void d_rs_ptr_add(xlat12_draw_stats *ds, uint64_t ptrVa)
{
    const uint64_t page = ptrVa & ~(uint64_t)0xFFFull;
    for (uint32_t k = 0; k < ds->rs_nptr && k < XLAT12_RS_PTR_MAX; k++)
        if ((ds->rs_ptr[k] & ~(uint64_t)0xFFFull) == page) return;   /* this page is already named */
    if (ds->rs_nptr < XLAT12_RS_PTR_MAX) ds->rs_ptr[ds->rs_nptr++] = ptrVa;
    else ds->rs_over = 1u;
}

/* build 0.0.455 item 1: forward declaration - the definition (near d_sh_abi_known, xlat12_ib.h's own comment
 * on XLAT12_EXTRA_VS_KNOWN) sits beside d_table_desc's other carry helpers; d_readset_stage below needs it earlier
 * in the file. */
static int d_vs_slot_known(const xlat12_draw_extra *ex, uint32_t seen, const uint32_t *pos, const uint32_t *out, uint32_t k);

/* D4' (an internal design note item 3) — ONE STAGE'S CONTRIBUTION to the accumulated read-set, at ONE draw. `row1` is
 * the profile's ps_readset1 or vs_readset1 (0 = no row: UNKNOWN, declines). `seen`/`pos` are the stage's OWN user-data
 * record (p->ud_seen/ud_pos for PS, p->vsud_seen/vsud_pos for VS), `udn` its width (D_PS_UDN/D_VS_UDN). Declines the
 * WHOLE SEGMENT (ds->rs_declined) whenever the row is missing or its proof bits do not admit it - never a silent
 * zero. A declared slot this stream never wrote (or wrote only before `region_from`, the same "inherited" hazard the
 * ABI-pointer loop refuses) also declines: a page this rule cannot name is not a page it may assume absent.
 * build 0.0.455 item 1 (switch 52): `ex` and `isVs` let the VERTEX call (only) fall back to
 * d_vs_slot_known for a slot written earlier in this translation - the SAME known-slot rule d_table_desc's two
 * vertex branches use. `isVs` is 0 for the PS call (d_readset_accum passes it explicitly): PS has no such rule
 * here (d_sh_abi_known already covers the PS ABI-pointer case, inside d_table_desc, not this generic stage). */
static void d_readset_stage(uint32_t row1, uint32_t seen, const uint32_t *pos, uint32_t done, uint32_t udn,
                            uint32_t region_from, const uint32_t *out, xlat12_draw_stats *ds,
                            const xlat12_draw_extra *ex, int isVs)
{
    if (!row1 || row1 > XLAT12_READSET_COUNT) { ds->rs_declined = 1u; return; }
    const xlat12_readset_row *row = &kXlat12Readset[row1 - 1u];
    if (row->proof_depth1_data_only != 1u) { ds->rs_declined = 1u; return; }
    /* build 0.0.470: a row longer than the loop below walks is declined, never truncated (unreachable today: the
     * generator refuses such a row; this is the same no-silent-truncation rule as xlat12_abi_ptr_n). build 0.0.504:
     * the cap is 5 (ws_J_VfxXghb's five pointers walk in full). */
    if (row->nptr > XLAT12_READSET_PTR_MAX) { ds->rs_declined = 1u; return; }
    /* xlat12_readset.h's own convention (tools/gfx-readset.py, matching tools/gfx-shader-desc.py's classifier):
     * inl_tex/inl_samp are 0xFF = NO inline record, otherwise a DIRECT 0-based user-data slot (Tex_PS_gfx1201:
     * inl_tex 0x00 = s0, inl_samp 0x08 = s8) - NOT xlat12_draw_profile's "N+1, 0 = none" convention. */
    const uint32_t hasImage = (row->inl_tex != 0xffu || row->desc_table != 0u) ? 1u : 0u;
    if (hasImage && row->proof_images_inline != 1u) { ds->rs_declined = 1u; return; }
    for (uint32_t q = 0; q < row->nptr && q < XLAT12_READSET_PTR_MAX; q++) {
        const uint32_t s0 = row->slot[q];
        if ((uint32_t)s0 + 1u >= udn) { ds->rs_declined = 1u; continue; }
        const int k0 = ((seen >> s0) & 1u) &&
                       (pos[s0] >= region_from || (isVs && d_vs_slot_known(ex, seen, pos, out, s0)));
        const int k1 = ((seen >> (s0 + 1u)) & 1u) &&
                       (pos[s0 + 1u] >= region_from || (isVs && d_vs_slot_known(ex, seen, pos, out, s0 + 1u)));
        if (!k0 || !k1) { ds->rs_declined = 1u; continue; }
        if (pos[s0] < region_from || pos[s0 + 1u] < region_from) ds->vs_known_n++;
        d_rs_ptr_add(ds, (uint64_t)out[pos[s0]] | ((uint64_t)out[pos[s0 + 1u]] << 32));
    }
    /* Tex_PS_gfx1201's inline T# (s0): admitted as an IMAGE INPUT for R1-R4, read from the RAW gfx10 record - this
     * runs BEFORE d_inline_desc converts it in place, so out[] still holds Apple's original 8 dwords. */
    if (row->inl_tex != 0xffu) {
        const uint32_t base = row->inl_tex;
        if (base + 8u > udn) { ds->rs_declined = 1u; return; }
        uint32_t seenAll = 1u, anyDone = 0u;
        for (uint32_t k = 0; k < 8u; k++) { seenAll &= (seen >> (base + k)) & 1u; anyDone |= (done >> (base + k)) & 1u; }
        if (!seenAll) { ds->rs_declined = 1u; return; }
        /* D4-PRIME-FIXES.md item 3(c) — THE ALREADY-CONVERTED T# GUARD. A record two draws SHARE (neither rewrites
         * the slots) keeps whatever an EARLIER draw's d_inline_desc (XLAT12_EXTRA_INLINE_DESC) already wrote there -
         * gfx12 bytes - and `out[]` below would be read as a raw gfx10 record instead. `done` is 0 for the vertex
         * stage (only the fragment stage's inline records are ever converted), so this is inert there. */
        if (anyDone) { ds->rs_declined = 1u; ds->rs_decl_why |= XLAT12_RS_WHY_CONVERTED; return; }
        uint32_t rec[8], g[8], dropped = 0;
        for (uint32_t k = 0; k < 8u; k++) rec[k] = out[pos[base + k]];
        if (xlat12_table_img_desc(rec, g, &dropped)) { ds->rs_declined = 1u; return; }
        const uint32_t mode = (g[3] >> 20) & 0x1Fu;
        const uint64_t sva = ((uint64_t)(rec[1] & 0xFFu) << 40) | ((uint64_t)rec[0] << 8);
        if (ds->rs_n < XLAT12_RS_IN_MAX) {
            ds->rs_va[ds->rs_n] = sva; ds->rs_mode[ds->rs_n] = mode; ds->rs_proven[ds->rs_n] = 0u; ds->rs_n++;
        } else ds->rs_over = 1u;
    }
}

/* D4' (an internal design note item 3), NARROWED by D4-PRIME-FIXES.md item 1 (D4-1) — BOTH STAGES, at
 * ONE draw whose in-force fragment program binds NO class-19 table (`ps_table_abi1 == 0`). Through 0.0.441 this ran
 * for every draw regardless of `ps_table_abi1`; item 1 makes the two paths MUTUALLY EXCLUSIVE per draw - a
 * table-bound draw is accumulated by d_readset_from_table below, from the table step's OWN export, which proves a
 * STRONGER fact (the redirected heap pages) than re-reading the raw T#/S# slots here ever could, and re-reading them
 * here would in any case read the WRONG bytes once the table step (which runs afterward) rewrites them in place.
 * Called BEFORE d_inline_desc translates any inline record in place - the VS/PS-inline-image branch inside
 * d_readset_stage needs the raw gfx10 bytes. Runs on `out[]`, which already holds this draw's own user-data writes
 * (d_region copies SET_SH_REG packets through verbatim before a draw is reached), so the values read here are
 * exactly what the hardware would read at this draw. Nothing here changes an output dword, return code or existing
 * counter; OFF, this function is never called. */
/* build 0.0.536 fix round: noinline, pinning 0.0.535's code shape - the one-block retry in xlat12_ib_translate_draw_ex made the
 * compiler start inlining this into it (+0x150 on that frame); out of line it costs exactly what it cost at 0.0.535. */
static __attribute__((noinline)) void d_readset_accum(const xlat12_draw_profile *cp, const DPair *p, const uint32_t *out, xlat12_draw_stats *ds,
                            uint32_t region_from, const xlat12_draw_extra *ex)
{
    d_readset_stage(cp->ps_readset1, p->ud_seen, p->ud_pos, p->ud_done, D_PS_UDN, region_from, out, ds, ex, 0);
    d_readset_stage(cp->vs_readset1, p->vsud_seen, p->vsud_pos, 0u, D_VS_UDN, region_from, out, ds, ex, 1);
}

/* D4-PRIME-FIXES.md item 1 (D4-1),  — THE SIBLING OF d_readset_accum ABOVE, for a draw WHOSE IN-FORCE
 * FRAGMENT PROGRAM BINDS A CLASS-19 TABLE (`ps_table_abi1 != 0`). Called AFTER d_table_desc returns 0 for such a
 * draw, so `ds->in_*` is that draw's OWN table export (0.0.390,  part 5): every image input the table step
 * gathered, the two heap pages and the table pointer itself, and the fragment/vertex ABI pointer pages the ABI-row
 * loop resolved. Appends them into the SAME accumulated `rs_*` fields d_readset_stage feeds, so the D4' union covers
 * table-bound and non-table-bound draws of one segment alike (D4-PRIME.md Finding 4's own direction: an
 * unenumerated draw is UNKNOWN, never "reads nothing").
 *
 * DECLINES THE WHOLE SEGMENT on any of the table step's own fail-open signals: `in_over` (the image list did not
 * fit), `!in_ptr_known` / `!in_vptr_known` (the fragment or vertex program has no ABI row: UNKNOWN), or
 * `in_ptr_inherit > 0` (a declared pointer slot this stream never wrote - its value is not ours to name). Each is
 * already the table step's OWN refusal-worthy fact; this only makes the D4' union agree with it instead of trusting
 * a partial list the table step itself would not have trusted. */
static void d_readset_from_table(xlat12_draw_stats *ds)
{
    if (ds->in_over || !ds->in_ptr_known || !ds->in_vptr_known || ds->in_ptr_inherit > 0u) { ds->rs_declined = 1u; return; }
    for (uint32_t q = 0; q < ds->in_n && q < XLAT12_DRAW_IN_MAX; q++) {
        if (ds->rs_n < XLAT12_RS_IN_MAX) {
            ds->rs_va[ds->rs_n] = ds->in_va[q]; ds->rs_mode[ds->rs_n] = ds->in_mode[q]; ds->rs_proven[ds->rs_n] = ds->in_proven[q];
            ds->rs_n++;
        } else ds->rs_over = 1u;
    }
    const uint64_t fixed[3] = { ds->in_tbl_va, ds->in_img_va, ds->in_samp_va };
    for (uint32_t q = 0; q < 3u; q++) if (fixed[q]) d_rs_ptr_add(ds, fixed[q]);
    for (uint32_t q = 0; q < ds->in_nptr && q < XLAT12_ABI_PTR_MAX; q++) d_rs_ptr_add(ds, ds->in_ptr[q]);
    for (uint32_t q = 0; q < ds->in_nvptr && q < XLAT12_ABI_PTR_MAX; q++) d_rs_ptr_add(ds, ds->in_vptr[q]);
}

/* D4-PRIME-FIXES.md item 4 (D4-4),  — A BYTE RANGE AS PAGES, INTO THE ACCUMULATED READ-SET. Every
 * distinct page [va, va+bytes) touches is named (`d_rs_ptr_add` already dedupes by page and caps at
 * XLAT12_RS_PTR_MAX), so a caller need not compute page counts itself. A range spanning MORE THAN 16 PAGES is
 * DECLINED outright rather than silently truncated to its first 16: an index buffer this large is not a shape this
 * enumeration was built to name, and naming only part of it would under-report the rest as absent. `bytes == 0` is a
 * no-op (nothing to name, nothing to decline). */
static void d_rs_range(xlat12_draw_stats *ds, uint64_t va, uint64_t bytes)
{
    if (!bytes) return;
    const uint64_t first = va & ~(uint64_t)0xFFFull;
    const uint64_t last = (va + bytes - 1ull) & ~(uint64_t)0xFFFull;
    const uint64_t pages = ((last - first) >> 12) + 1ull;
    if (pages > 16ull) { ds->rs_declined = 1u; return; }
    for (uint64_t p = first; p <= last; p += 0x1000ull) d_rs_ptr_add(ds, p);
}

int xlat12_iterate256_droppable(const uint32_t rec[8])
{
    if (!rec) return 0;
    const uint32_t w6 = rec[6], type = rec[3] >> 28;
    if (!((w6 >> 10) & 1u)) return 0;                   /* nothing to drop */
    if (w6 & ((1u << 21) | (1u << 20) | (1u << 19))) return 0;   /* COMPRESSION_EN, WRITE_COMPRESS_ENABLE, META_PIPE_ALIGNED */
    if (w6 >> 24) return 0;                             /* META_DATA_ADDRESS_LO */
    if (rec[7]) return 0;                               /* META_DATA_ADDRESS (the rest of it) */
    if (type == 14u || type == 15u) return 0;           /* 2D_MSAA, 2D_MSAA_ARRAY */
    return 1;
}

/*: translate, IN PLACE in `out`, the inline records of the fragment program in force at THIS draw. 0 or XLAT12_IB_ERR_DESC.
 * M4-DESC-KEXT-PORT: a T# whose TRANSLATED gfx12 SW_MODE (w3 [24:20]) is non-zero now needs the same proof the table step
 * demands (ex->desc_tiled_ok(va, mode) == 1, va from the gfx10 record's BASE_ADDRESS w0 / w1 [7:0]); without it the draw refuses
 * err_op XLAT12_TDESC_PROVENANCE. Linear records are admitted as before. Every wsgc1 inline record is linear (gfx12 w3
 * 0x90000204, SW 0), so no captured frame's answer moves. */
/* build 0.0.536 fix round: noinline, pinning 0.0.535's code shape - the one-block retry in xlat12_ib_translate_draw_ex made the
 * compiler start inlining this into it (+0x150 on that frame); out of line it costs exactly what it cost at 0.0.535. */
static __attribute__((noinline)) uint32_t d_inline_desc(const xlat12_draw_profile *cp, const xlat12_draw_extra *ex, DPair *p, uint32_t *out,
                              xlat12_draw_stats *ds, uint32_t draw_at)
{
    const uint32_t spec[2][2] = { { cp->ps_inline_tex1, 8u }, { cp->ps_inline_samp1, 4u } };
    ds->inline_draws++;
    for (uint32_t r = 0; r < 2u; r++) {
        if (!spec[r][0]) continue;
        const uint32_t base = spec[r][0] - 1u, len = spec[r][1];
        uint32_t w[8], o[8], seen = 0, done = 0;
        ds->err_reg = D_PS_UD0 + 4u * base; ds->err_in_dword = draw_at;
        if (base + len > D_PS_UDN) { ds->err_op = 0xFFu; return XLAT12_IB_ERR_DESC; }
        for (uint32_t k = 0; k < len; k++) {
            seen += (p->ud_seen >> (base + k)) & 1u;
            done += (p->ud_done >> (base + k)) & 1u;
        }
        if (seen != len) { ds->err_op = 0xFEu; return XLAT12_IB_ERR_DESC; }   /* inherited from outside: unknown */
        if (done == len) continue;                                             /* this translation already converted it */
        if (done) { ds->err_op = 0xFDu; return XLAT12_IB_ERR_DESC; }           /* half gfx12, half gfx10: refuse */
        for (uint32_t k = 0; k < len; k++) w[k] = out[p->ud_pos[base + k]];
        uint32_t st, dropped = 0;
        if (len == 8u) {
            if (xlat12_iterate256_droppable(w)) { w[6] &= ~(1u << 10); dropped = 1; }
            st = xlat12_img_desc_g10_to_g12(w, o);
            if (!st && ((o[3] >> 20) & 0x1Fu)) {   /* M4-DESC-KEXT-PORT: a tiled surface needs a proven producer */
                const uint64_t sva = ((uint64_t)(w[1] & 0xFFu) << 40) | ((uint64_t)w[0] << 8);
                // build 0.0.451 item 2 (S4): this T#'s OWN element size, from ITS raw gfx10 FORMAT field (w[1]
                // [28:20], unchanged by xlat12_img_desc_g10_to_g12 which only ever writes `o`, not `w`).
                const uint32_t elemBytes = xlat12_format_elem_bytes((w[1] >> 20) & 0x1FFu);
                /* build 0.0.486 (switch 59): the T#-aware ask when the caller wired it; its clamp lands in `o`, OUR
                 * translated copy, before `o` is written to the output. NULL: exactly the ask below, as before. */
                uint32_t clamp = 0u;
                const int provenT = (ex && ex->desc_tiled_okt)
                    ? (ex->desc_tiled_okt(ex->desc_ctx, sva, (o[3] >> 20) & 0x1Fu, elemBytes, w, &clamp) == 1) : -1;
                if (provenT == 1 && clamp == 1u) xlat12_tdesc_clamp_mip0(o);
                if (provenT == 0 ||
                    (provenT < 0 && !(ex && ex->desc_tiled_ok && ex->desc_tiled_ok(ex->desc_ctx, sva, (o[3] >> 20) & 0x1Fu, elemBytes) == 1))) {
                    st = XLAT12_TDESC_PROVENANCE;
                    ds->prov_va = sva; ds->prov_mode = (o[3] >> 20) & 0x1Fu; ds->prov_path = 1u;   /*: name the surface */
                }
            }
        } else {
            st = xlat12_samp_desc_g10_to_g12(w, o);
        }
        if (st) { ds->err_op = st; return XLAT12_IB_ERR_DESC; }
        for (uint32_t k = 0; k < len; k++) { out[p->ud_pos[base + k]] = o[k]; p->ud_done |= 1u << (base + k); }
        if (len == 8u) { ds->inline_img++; ds->inline_iter256 += dropped; } else ds->inline_samp++;
    }
    ds->err_reg = 0; ds->err_in_dword = 0; ds->err_op = 0xFFFFFFFFu;
    return 0;
}
