// xlat12_ib_draw_ex.inc — part of xlat12_ib.c: extended draw translation and RECTLIST handling
/* build 0.0.536 (xlat12_ib.h XLAT12_EXTRA_RECT2D, switch 92) — ONE DRAW's VGT_GS_OUT_PRIM_TYPE, decided at the draw: RECT_2D
 * before a draw whose VGT_PRIMITIVE_TYPE in force (written in this translation) is RECTLIST, unless RECT_2D is already in force; the
 * profile's own value before any other draw that RECT_2D (this translation's own write) is in force for. A non-RECTLIST draw with
 * no VGT_GS_OUT_PRIM_TYPE of this translation in force is left alone, as today: in run11y and run11v every non-RECTLIST draw after
 * a RECTLIST draw follows an Apple 0x28a6c write in the same IB (translated to the profile's value), and the 60 IBs whose first
 * draw has no 0x28a6c before it all open with a RECTLIST draw. One 3-dword SET_UCONFIG_REG packet at the region's end (the caller
 * calls this last in the region, before the pad). No room: XLAT12_IB_ERR_TOO_LONG / XLAT12_R2D_NO_ROOM, and the public entry
 * falls back to today's output. */
static D_NOINLINE uint32_t d_r2d_draw(const xlat12_draw_profile *cp, DEmit *e, DPair *pr, xlat12_draw_stats *ds, uint32_t draw_at)
{
    const uint32_t rectNow = ((pr->r2d & XLAT12_R2D_PRIM_SEEN) && (pr->r2d & 0x3Fu) == XLAT12_R2D_PRIM_RECTLIST) ? 1u : 0u;
    const uint32_t rect = rectNow;   /* the draw at `draw_at` - never the previous one (XLAT12_R2D_LAST_RECT) */
    pr->r2d = (pr->r2d & ~XLAT12_R2D_LAST_RECT) | (rectNow ? XLAT12_R2D_LAST_RECT : 0u);
    const uint32_t want = rect ? XLAT12_R2D_OUTPRIM : cp->gs_out_prim_type;
    const uint32_t inForce = (pr->r2d & XLAT12_R2D_GSO_SEEN) ? ((pr->r2d >> 16) & 0xFFu) : 0xFFFFFFFFu;
    if (rect && ds->r2d_rect < 0xFFu) ds->r2d_rect++;
    if (rect ? inForce == XLAT12_R2D_OUTPRIM : inForce != XLAT12_R2D_OUTPRIM) return 0u;   /* nothing to change for THIS draw */
    d_close(e);
    const uint32_t s = d_add(e, 0x30998u, 0u, want);   /* VGT_GS_OUT_PRIM_TYPE (gfx12 uconfig): C0017900 00000266 value */
    d_close(e);
    if (s) {
        ds->r2d_noroom = 1u; ds->err_op = XLAT12_R2D_NO_ROOM; ds->err_reg = 0x30998u; ds->err_in_dword = draw_at;
        return s == XLAT12_ERR_CAPACITY ? XLAT12_IB_ERR_TOO_LONG : s;
    }
    pr->r2d = (pr->r2d & 0xFFFFu) | ((want & 0xFFu) << 16) | XLAT12_R2D_GSO_SEEN;
    if (rect) { if (ds->r2d_written < 0xFFu) ds->r2d_written++; }
    else if (ds->r2d_restored < 0xFFu) ds->r2d_restored++;
    return 0u;
}

/* build 0.0.548 item B: the same walk, also answering WHERE it refused (*at: the output dword of the refusing packet - an
 * unwalkable one, a bad VGT_GS_OUT_PRIM_TYPE write, or the draw under RECT_2D - or n for the end rule; 0 when accepted). */
uint32_t xlat12_ib_rect2d_check_at(const uint32_t *out, uint32_t n, uint32_t keep, uint32_t *at)
{
    uint32_t i = 0, prim = 0, primSeen = 0, gso = 0, gsoSeen = 0;
    if (at) *at = 0u;
    if (!out) return 1u;
    while (i < n) {
        const uint32_t h = out[i], l = plen_at(out, i, n);
        if (!l) { if (at) *at = i; return 1u; }
        if (h == XLAT12_IB_NOP || PT(h) == 2u || PO(h) == OP_NOP) { i += l; continue; }
        const uint32_t op = PO(h);
        if ((op == OP_SET_UCONFIG_REG || op == OP_SET_UCONFIG_REG_INDEX) && l >= 3u) {
            const uint32_t off = out[i + 1u] & 0xFFFFu;
            for (uint32_t k = 0; k + 2u < l; k++) {
                const uint32_t a = (0xc000u + off + k) << 2, v = out[i + 2u + k];
                if (a == 0x30908u) { prim = v & 0x3Fu; primSeen = 1u; }
                if (a == 0x30998u) {
                    if (v != keep && v != XLAT12_R2D_OUTPRIM) { if (at) *at = i; return 1u; }
                    gso = v; gsoSeen = 1u;
                }
            }
        } else if (is_draw(op) && gsoSeen && gso == XLAT12_R2D_OUTPRIM && !(primSeen && prim == XLAT12_R2D_PRIM_RECTLIST)) {
            if (at) *at = i;
            return 1u;   /* RECT_2D in force at a draw that is not a RECTLIST this output wrote */
        }
        i += l;
    }
    /* fix round item 2: RECT_2D still in force at the END of the output would reach whatever the GPU runs next (another
     * segment, IB or frame this translation never saw): refused, so no output can leak it by construction. */
    if (gsoSeen && gso == XLAT12_R2D_OUTPRIM) { if (at) *at = n; return 1u; }
    return 0u;
}

uint32_t xlat12_ib_rect2d_check(const uint32_t *out, uint32_t n, uint32_t keep)
{
    return xlat12_ib_rect2d_check_at(out, n, keep, 0);
}

/* build 0.0.547 item 3 (xlat12_ib.h): the draws of out[0..n) that execute with a RECTLIST VGT_PRIMITIVE_TYPE in force, by the
 * backstop's own walk and reading of 0x30908. Read-only. */
uint32_t xlat12_ib_rectlist_draws(const uint32_t *out, uint32_t n, uint32_t *last_is_rect)
{
    uint32_t i = 0, prim = 0, primSeen = 0, cnt = 0, last = 0;
    if (last_is_rect) *last_is_rect = 0u;
    if (!out) return XLAT12_RL_UNWALKED;
    while (i < n) {
        const uint32_t h = out[i], l = plen_at(out, i, n);
        if (!l) return XLAT12_RL_UNWALKED;
        if (h == XLAT12_IB_NOP || PT(h) == 2u || PO(h) == OP_NOP) { i += l; continue; }
        const uint32_t op = PO(h);
        if ((op == OP_SET_UCONFIG_REG || op == OP_SET_UCONFIG_REG_INDEX) && l >= 3u) {
            const uint32_t off = out[i + 1u] & 0xFFFFu;
            for (uint32_t k = 0; k + 2u < l; k++)
                if (((0xc000u + off + k) << 2) == 0x30908u) { prim = out[i + 2u + k] & 0x3Fu; primSeen = 1u; }
        } else if (is_draw(op)) {
            last = (primSeen && prim == XLAT12_R2D_PRIM_RECTLIST) ? 1u : 0u;
            if (last) cnt++;
        }
        i += l;
    }
    if (last_is_rect) *last_is_rect = last;
    return cnt;
}

/* build 0.0.536 fix round (review MUST-FIX, the stack): XLAT12_EXTRA_RECT2D's FALLBACK IS A SECOND PASS OF THIS ONE FUNCTION,
 * never a second frame. The body below is 0.0.535's, inside one block, with every `return v;` spelled D_R2D_RET(v): it stores v and
 * leaves the block for d_r2d_done. There, only when the pass was flagged (r2dCtl bit 0), refused, and had written a RECT_2D / TRISTRIP
 * packet or found no room for one, the unit's placements are undone and the block runs again from d_r2d_pass with bit 0 clear - today's
 * translation, byte for byte - and the stats keep the flagged pass's r2d_rect / r2d_noroom with r2d_fallback 1. Every piece of the
 * retry state is in two locals of THIS frame (no static: two translations on two threads never share it). OFF, bit 0 is clear from the
 * start, the block runs once, and D_R2D_RET returns exactly what `return` returned. */
#define D_R2D_RET(v) do { r2dSt = (v); goto d_r2d_done; } while (0)
uint32_t xlat12_ib_translate_draw_ex(const xlat12_draw_profile *pf, const xlat12_draw_extra *ex, const uint32_t *in,
                                     uint32_t n, uint32_t *out, uint32_t *out_len, xlat12_draw_stats *ds)
{
    /* r2dCtl: bit 0 this pass is flagged; after a fallback, bit 1 and the flagged pass's status [15:8], r2d_rect [23:16], r2d_noroom [31:24] */
    uint32_t r2dCtl = (ex && (ex->flags & XLAT12_EXTRA_RECT2D)) ? 1u : 0u, r2dSt = 0u;
    /* build 0.0.537 (XLAT12_EXTRA_PWS): pwsCtl bit 0 this pass converts; after its fallback, bit 1 and that pass's status [15:8] */
    uint32_t pwsCtl = (ex && (ex->flags & XLAT12_EXTRA_PWS)) ? 1u : 0u;
    /* build 0.0.547 item 3: the flagged pass's refusal (err_op [31:24] | err_reg [23:0], and err_in_dword), kept across the
     * fallback's zeroing of `ds` for r2d_on_op / r2d_on_reg / r2d_on_dw. Written only on the RECT_2D fallback branch below. */
    uint32_t r2dOnA = 0u, r2dOnB = 0u;
d_r2d_pass:
  {
    /* D6 (D4-PRIME-FIXES.md item 6,  (B)) — THE STACK. `xlat12_draw_stats` is large enough that the
     * fallback local this function carried through 0.0.440 (for a caller that passes ds == NULL) added its own
     * frame to EVERY caller's stack sum, whether or not any real caller ever used it - and a grep of every caller in
     * the kext, tools/ and the host tests (0.0.441) found NONE that pass NULL: every one already owns its own
     * xlat12_draw_stats and takes its address. Refusing instead is therefore free (no real caller regresses) and
     * removes the dead local from this function's own frame. */
    if (!ds) D_R2D_RET(XLAT12_ERR_ARG);
    for (uint32_t k = 0; k < sizeof *ds / sizeof(uint32_t); k++) ((uint32_t *)ds)[k] = 0;
    ds->err_op = 0xFFFFFFFFu;
    if (out_len) *out_len = 0;
    if (!pf || !in || !out || n == 0u) D_R2D_RET(XLAT12_ERR_ARG);
    if (ex && ex->ring_va && ((ex->ring_va & (XLAT12_GE_RING_ALIGN - 1u)) ||
                              ex->ring_va > (1ull << 48) - (uint64_t)XLAT12_GE_RING_TOTAL))
        D_R2D_RET(XLAT12_IB_ERR_RING);
    if (ex && ex->gs_sgpr0_va && (!ex->ring_va || (ex->gs_sgpr0_va & 0xFFFull) || ex->gs_sgpr0_va >= (1ull << 48)))
        D_R2D_RET(XLAT12_IB_ERR_RING);   /* 0.0.226: a page-aligned table VA below 2^48, only with a ring base */
    if (ex && ex->vs_pgm_va && ((ex->vs_pgm_va & (XLAT12_RELOC_ALIGN - 1u)) || ex->vs_pgm_va >= (1ull << 48)))
        D_R2D_RET(XLAT12_IB_ERR_RING);   /* 0.0.265: PGM_LO is VA >> 8, so 256-byte alignment is structural, not a preference */
    if (ex && (ex->flags & ~(XLAT12_EXTRA_PREAMBLE | XLAT12_EXTRA_RASTER | XLAT12_EXTRA_APPLE_IDXFMT | XLAT12_EXTRA_APPLE_OUTPRIM |
                             XLAT12_EXTRA_SYNTH_IDXPRIM | XLAT12_EXTRA_RASTER_PER_DRAW | XLAT12_EXTRA_INLINE_DESC |
                             XLAT12_EXTRA_TABLE_DESC | XLAT12_EXTRA_DESC_INV | XLAT12_EXTRA_FILL_COLOR |
                             XLAT12_EXTRA_PAIR_PRE | XLAT12_EXTRA_READSET | XLAT12_EXTRA_UD_REEMIT |
                             XLAT12_EXTRA_DESC_INV_APPLE_HEAD | XLAT12_EXTRA_TABLE_REUSE | XLAT12_EXTRA_VS_KNOWN |
                             XLAT12_EXTRA_UNIT | XLAT12_EXTRA_CS_ELIDE | XLAT12_EXTRA_DCC_STRIP | XLAT12_EXTRA_DRAW_ELIDE |
                             XLAT12_EXTRA_NCLEAR | XLAT12_EXTRA_RECT2D | XLAT12_EXTRA_PWS |
                             XLAT12_EXTRA_TBLCACHE)))   /* build 0.0.540 item 5 */
        D_R2D_RET(XLAT12_ERR_ARG);   /* 0.0.219: 0x2 retired; 0.0.224: 0x8 / 0x10 ablation;: 0x20;: 0x40;: 0x80;: 0x400;: 0x800; D4-PRIME.md item 3: 0x1000; build 0.0.448 item 1: 0x2000; build 0.0.453 item 5: 0x4000; build 0.0.454 item 1: 0x8000; build 0.0.455 item 1: 0x10000; build 0.0.480: 0x20000; build 0.0.487: 0x40000; build 0.0.488: 0x80000 (merge 0.0.489: both kept); build 0.0.500: 0x100000 */
    /* build 0.0.500: the draw elide acts only at the table step's refusal, and only for an enabled row class. */
    if (ex && (ex->flags & XLAT12_EXTRA_DRAW_ELIDE) &&
        (!(ex->flags & XLAT12_EXTRA_TABLE_DESC) || !ex->draw_elide_rows ||
         (ex->draw_elide_rows & ~(uint32_t)(XLAT12_DE_CLASS_UY | XLAT12_DE_CLASS_AO | XLAT12_DE_CLASS_GLASS |
                                            XLAT12_DE_CLASS_AN | XLAT12_DE_CLASS_AN_SHADOW)) ||   /* build 0.0.552 */
         ((ex->draw_elide_rows & XLAT12_DE_CLASS_AN) && (ex->draw_elide_rows & XLAT12_DE_CLASS_AN_SHADOW))))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.488: the DCC strip acts only inside the table step; without the step it would strip nothing. */
    if (ex && (ex->flags & XLAT12_EXTRA_DCC_STRIP) && !(ex->flags & XLAT12_EXTRA_TABLE_DESC))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.487 (P1): the elision has nothing to prove the program with without the caller's answer - refused rather
     * than silently eliding nothing (the same "requires its own mechanism" rule as the checks below). */
    if (ex && (ex->flags & XLAT12_EXTRA_CS_ELIDE) && !ex->cs_is_n) D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.536 (XLAT12_EXTRA_RECT2D): one register, one policy - never with the two that write 0x30998 otherwise. */
    if (ex && (ex->flags & XLAT12_EXTRA_RECT2D) && (ex->flags & (XLAT12_EXTRA_APPLE_OUTPRIM | XLAT12_EXTRA_SYNTH_IDXPRIM)))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.535: the fill replaces only an elision; without 57's flag it would replace nothing. */
    if (ex && (ex->flags & XLAT12_EXTRA_NCLEAR) && !(ex->flags & XLAT12_EXTRA_CS_ELIDE)) D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.535 item 4: the observer's state starts empty with every translation (nothing inherited). */
    if (ex && ex->tex_state) {
        xlat12_tex_state *const ts = ex->tex_state;
        ts->seen = 0u; ts->cb0 = ts->cb0_ext = ts->win_tl = ts->win_br = ts->gen_tl = ts->gen_br = ts->vp_tl = ts->vp_br = 0u;
    }
    /* build 0.0.480: the unit path keeps ALL its state in the caller's `ex->unit`; without it, or with a constituent
     * table this stream cannot hold, it is refused rather than run on nothing. */
    if (ex && (ex->flags & XLAT12_EXTRA_UNIT) && !d_unit_args_ok(ex->unit, n)) D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.454 item 1: shadow reuse and the 16-byte placement are refinements of the table step itself. */
    if (ex && (ex->flags & XLAT12_EXTRA_TABLE_REUSE) && !(ex->flags & XLAT12_EXTRA_TABLE_DESC))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.453 item 5: the head-ACQUIRE_MEM check is a refinement of XLAT12_EXTRA_DESC_INV itself - it
     * would guard nothing without the invalidate it might skip. */
    if (ex && (ex->flags & XLAT12_EXTRA_DESC_INV_APPLE_HEAD) && !(ex->flags & XLAT12_EXTRA_DESC_INV))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* 0.0.398: the fill-colour retarget writes the pair EXACTLY as the pair is written (a plain 64-bit VA
     * whose low dword is PS_2 and high dword PS_3); a VA that cannot be one - zero, unaligned to the float4, or at or
     * above 2^48 - is a caller error and refuses before anything is translated, like every other handed-in address. */
    if (ex && (ex->flags & XLAT12_EXTRA_FILL_COLOR) &&
        (!ex->fill_color_va || (ex->fill_color_va & 0xFull) || ex->fill_color_va >= (1ull << 48)))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* M4-DESC-KEXT-PORT: the invalidate exists for the table step's records; without the step it would guard nothing */
    if (ex && (ex->flags & XLAT12_EXTRA_DESC_INV) && !(ex->flags & XLAT12_EXTRA_TABLE_DESC))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.448 item 1: the re-emission has nothing to re-emit INTO without the table step. */
    if (ex && (ex->flags & XLAT12_EXTRA_UD_REEMIT) && !(ex->flags & XLAT12_EXTRA_TABLE_DESC))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.449 item 1 (F1): the carry is CALLER-OWNED now (xlat12_ud_carry's own comment) - the
     * translator keeps no state of its own to fall back on, so a caller that sets the flag but hands in no
     * storage is refused rather than silently doing nothing (the flag would then be a no-op the caller could
     * mistake for "re-emission is running"). */
    if (ex && (ex->flags & XLAT12_EXTRA_UD_REEMIT) && !ex->ud_carry)
        D_R2D_RET(XLAT12_ERR_ARG);
    /* build 0.0.455 item 1: the known-slot rule has nothing to consult without the carry XLAT12_EXTRA_UD_REEMIT
     * populates - refused rather than silently doing nothing, the same "requires its own mechanism" rule above. */
    if (ex && (ex->flags & XLAT12_EXTRA_VS_KNOWN) && !(ex->flags & XLAT12_EXTRA_UD_REEMIT))
        D_R2D_RET(XLAT12_ERR_ARG);
    /* M4-DESC-TABLE-IMPL: the table step places records at ib_va-relative addresses and snapshots through desc_read */
    if (ex && (ex->flags & XLAT12_EXTRA_TABLE_DESC) && (!ex->desc_read || !ex->ib_va || (ex->ib_va & 3ull) || ex->ib_va >= (1ull << 48)))
        D_R2D_RET(XLAT12_ERR_ARG);
    /*: the per-draw follow-on rule is a rule ABOUT the raster delta; without the delta it would check nothing */
    if (ex && (ex->flags & XLAT12_EXTRA_RASTER_PER_DRAW) && !(ex->flags & XLAT12_EXTRA_RASTER))
        D_R2D_RET(XLAT12_ERR_ARG);
    /*: the synthesis writes the profile's words where Apple wrote nothing; the ablation keeps Apple's words where it did.
     * Together they would give one stream two policies for the same register, so the combination is refused, not resolved. */
    if (ex && (ex->flags & XLAT12_EXTRA_SYNTH_IDXPRIM) && (ex->flags & (XLAT12_EXTRA_APPLE_IDXFMT | XLAT12_EXTRA_APPLE_OUTPRIM)))
        D_R2D_RET(XLAT12_ERR_ARG);

    /* 0.0.307: ONE OR MORE draws. Until now this was "exactly one", which is the shape of the tri suite's
     * frame and of nothing a real client submits: framecheck over a captured SecurityAgent IB reports 11 draws in two of
     * Apple's encoder segments, 9 in the first. Each draw keeps its original dword index; the packets BETWEEN two draws are
     * translated as a region and NOP-padded back out to the next draw's index, exactly as the packets before the first draw
     * always were. With one draw the output is byte-identical to 0.0.306's (the golden r44 vectors prove it). */
    uint32_t i = 0, draws = 0;
    uint32_t da[XLAT12_MAX_DRAWS];
    while (i < n) {
        const uint32_t l = plen_at(in, i, n);
        if (!l) { ds->err_in_dword = i; ds->err_op = in[i]; D_R2D_RET(PT(in[i]) == 3u ? XLAT12_ERR_TRUNCATED : XLAT12_ERR_BAD_PACKET); }
        if (in[i] != XLAT12_IB_NOP && PT(in[i]) == 3u && is_draw(PO(in[i]))) {
            if (draws < XLAT12_MAX_DRAWS) da[draws] = i;
            draws++;
        }
        i += l;
    }
    if (draws == 0u || draws > XLAT12_MAX_DRAWS) { ds->err_op = draws; D_R2D_RET(XLAT12_IB_ERR_DRAW_SHAPE); }
    ds->draws = draws;
    ds->draw_in_at = da[0];

    uint32_t cursor = 0;
    xlat12_unit *const U = d_unit_of(ex);   /* build 0.0.480: NULL unless XLAT12_EXTRA_UNIT (all its state is the caller's) */
    if (U) d_unit_reset(U);
    DPair pair;                       /* one per translation, carried across the regions */
    for (uint32_t z = 0; z < sizeof pair / sizeof(uint32_t); z++) ((uint32_t *)&pair)[z] = 0u;
    pair.pws = (pwsCtl & 1u) | (pwsCtl ? 2u : 0u);   /* build 0.0.537 (XLAT12_EXTRA_PWS): 0 OFF; 2 the fallback pass; 3 converting */
    /* build 0.0.449 item 1 (F1): `*ex->ud_carry` is CALLER-OWNED memory (never a file-scope static - the
     * reentrancy race the review found), so it does not get zeroed by DPair's own bulk zero above - zeroed here
     * instead, unconditionally when in use, on the SAME "once per translation" scope DPair's ud_seen/ud_pos
     * already are. This is what STILL makes "no cross-call carry" hold with caller-owned storage: whatever the
     * caller's struct held before this call is gone before any packet is read, so two SEQUENTIAL calls sharing
     * the SAME `ex->ud_carry` (e.g. the kext's one static, reused call after call under its own lock) never see
     * a stale value either - only two callers with SEPARATE storage can now run concurrently without racing. */
    if (ex && (ex->flags & XLAT12_EXTRA_UD_REEMIT))
        for (uint32_t z = 0; z < sizeof *ex->ud_carry / sizeof(uint32_t); z++) ((uint32_t *)ex->ud_carry)[z] = 0u;
    DTable tbl;                       /* M4-DESC-TABLE-IMPL: read and written only under XLAT12_EXTRA_TABLE_DESC */
    for (uint32_t z = 0; z < sizeof tbl / sizeof(uint32_t); z++) ((uint32_t *)&tbl)[z] = 0u;
    /* build 0.0.453 item 5: computed ONCE per translation, over `in`/`n` exactly as this call received them -
     * `in[0]` is this SEGMENT's own first dword (the caller always calls this function once per segment), never a
     * draw-local offset. Computed unconditionally (cheap: reads at most 8 dwords) so a caller that turns the flag
     * on LATER in the SAME boot never has to wonder whether it was evaluated; read only under the flag. */
    if (ex && (ex->flags & XLAT12_EXTRA_DESC_INV_APPLE_HEAD))
        tbl.head_inv_ok = (uint32_t)xlat12_ib_head_acquire_mem_covers(in, n, XLAT12_DESC_INV_GCR);
    const int tdesc = ex && (ex->flags & XLAT12_EXTRA_TABLE_DESC);
    for (uint32_t dk = 0; dk < draws; dk++) {
        DEmit e;
        e.out = out; e.cap = da[dk]; e.n = cursor; e.open = 0; e.op = 0; e.flags = 0; e.hdr = 0; e.next_off = 0; e.count = 0;
        /* build 0.0.480 (P2 COMPACTION): a unit's region is emitted from the OUTPUT cursor, and may use every dword up
         * to the unit's end; `oreg` is where this region starts IN THE OUTPUT - every "written in this region" test
         * below compares output positions against it. In place (no unit) it is `cursor`, exactly as before. */
        if (U) { e.cap = n; e.n = U->ocur; }
        const uint32_t oreg = U ? U->ocur : cursor;
        /* 0.0.409: with the flag, resolve THIS region's program pair before d_region() reaches the
         * VGT_SHADER_STAGES_EN whose d_synth() is the pair-dependent state. OFF, this line does not run. */
        if (ex && (ex->flags & XLAT12_EXTRA_PAIR_PRE)) d_pair_pre(pf, ex, ds, in, n, cursor, da[dk], &pair);
        const uint32_t rs = d_region(pf, ex, ds, in, n, out, cursor, da[dk], &e, &pair, &tbl);
        if (rs != 0u) D_R2D_RET(rs);
        d_close(&e);
        /* the extra block goes in the FIRST region only, last before its pad, exactly as it always did */
        if (dk == 0u && ex && (ex->ring_va || ex->rsrc3_gs || ex->flags)) {   /* 0.0.217-220 */
            if (U) U->blk_from = e.n;   /* build 0.0.480: the block's output range, for the block guard */
            uint32_t s = d_rings(ex, &e, ds, pair.ptr_pos, pair.ptr_seen, pair.vrs_state == XLAT12_VRS_PREFOLLOW ? 1u : 0u);
            if (s != 0u) { ds->err_op = 0xFFu; D_R2D_RET(s == XLAT12_ERR_CAPACITY ? XLAT12_IB_ERR_TOO_LONG : s); }
            if (U) { U->blk_to = e.n; U->rings_done = 1u; }
        }
        if (dk == 0u) pair.vrs_state = XLAT12_VRS_CLOSED;   /* build 0.0.502: region 0 is over; no later region writes 0x28068 */
        /* build 0.0.448 item 1, build 0.0.449 item 3 (F4: the FULL B3 set) (MIB-A1-PATH.md Q1 B2/B3,
         * XLAT12_EXTRA_UD_REEMIT) — THE SLOT_SHARED RE-EMISSION, after d_rings and before the pad and the
         * REDIRECTED rung (the design doc's own placement), so the re-emitted dwords land in real output space,
         * not the NOP pad the table step reuses below. For a table-bound draw (`rcp->ps_table_abi1 != 0`), walk
         * B3's FULL set: d_table_desc's own `sl[]` (table pointer pair, texture index(es), the direct sampler
         * index or the class-11 pointer pair), PLUS this program's declared PS ABI pointer pairs
         * (xlat12_abi_ptrs.h, the SAME row d_table_desc's own ABI-pointer loop uses) and its VS ABI pointer
         * pairs. A slot appearing in more than one list (e.g. AI's class-11 pointer at s4 is also its own row's
         * declared pointer 0) is simply re-emitted once and found already `>= cursor` the second time - harmless.
         * For any slot this translation SAW (`ud_seen`/`vsud_seen`) but at a position an EARLIER region wrote
         * (`ud_pos`/`vsud_pos < cursor`, today's XLAT12_TDESC_SLOT_SHARED or an inherited ABI pointer) AND for
         * which a carried input value exists (`ex->ud_carry`), re-emit it here through d_reg/d_add exactly as a
         * live SET_SH_REG would be (VS re-homes exactly as Apple's own write would, through the SAME d_reg path),
         * then d_ud_note/d_vsud_note it so this region owns its own write. A slot this region ALREADY wrote is
         * untouched (it is never `< cursor`) - it always wins. A slot with NO carry (never written anywhere in
         * this translation) is left for the SLOT_UNSEEN rung / `in_ptr_inherit` below to refuse, unchanged: this
         * is not a cross-segment carry. */
        if (ex && (ex->flags & XLAT12_EXTRA_UD_REEMIT) && tdesc) {
            const xlat12_draw_profile *rcp = d_pf(pf, &pair);
            xlat12_ud_carry *carry = ex->ud_carry;
            if (rcp->ps_table_abi1 && rcp->ps_table_abi1 <= D_TBL_ABIS) {
                const DTableAbi *a = &kDTableAbi[rcp->ps_table_abi1 - 1u];
                const int class11 = d_tbl_c11(a);
                /* build 0.0.470 (the stack): sl[] holds ONLY the row's own slots (at most 6); the ABI-pointer pairs
                 * are walked straight out of their xlat12_abi_ptrs.h row below as list positions nsl.., in the SAME order
                 * the old sl[] tail held them - so the list and every `si` index are what 0.0.455 built, without the
                 * 2 * XLAT12_ABI_PTR_MAX-dword tail (which grew with the cap) on translate_draw_ex's frame. */
                uint32_t sl[6u], nsl = 0;
                sl[nsl++] = a->table; sl[nsl++] = a->table + 1u;
                /* build 0.0.470: d_table_desc's OWN slot list per shape - a class-10 row's textbl pair in place of
                 * texture slots (its tex[] is 0xff), and NO sampler slot for a no-sampler row (the design's "skip the
                 * sampler slot at re-emission"; through 0.0.455 a 0xff would only have been skipped by the range check). */
                if (d_tbl_c10(a)) { sl[nsl++] = a->textbl1 - 1u; sl[nsl++] = a->textbl1; }
                else for (uint32_t ti = 0; ti < a->ntex && ti < 2u; ti++) sl[nsl++] = a->tex[ti];
                if (class11) { sl[nsl++] = a->samptbl; sl[nsl++] = a->samptbl + 1u; }
                else if (!d_tbl_nosamp(a)) { sl[nsl++] = a->samp; }
                /* item 3 (F4): this program's declared PS ABI pointer pairs (d_table_desc's own lookup, reused).
                 * build 0.0.470: its count through xlat12_abi_ptr_n (a longer row is refused by d_table_desc's own
                 * in_over; here it only bounds the walk, which sl[]'s 2 * XLAT12_ABI_PTR_MAX tail always holds). */
                const xlat12_abi_ptrs *ap = xlat12_abi_ptr_row(a->ndw, a->fnv);
                uint32_t apOver = 0u;
                const uint32_t nall = nsl + 2u * xlat12_abi_ptr_n(ap, &apOver);
                /* build 0.0.454 item 1 (switch 48): a draw that will keep the translation's reusable shadow
                 * does not re-emit a slot the shadow still holds for its own row (re-emitting Apple's value there
                 * would discard the shadow), nor a declared ABI-pointer slot an earlier region of this translation
                 * wrote, that holds no redirect of ours and that the carry still holds unchanged (the SGPR already
                 * carries it; d_table_desc exports it as known). 0 without the flag: nothing below changes. The
                 * decision is taken HERE, before any re-emission, and d_table_desc/the REDIRECTED rung reach the
                 * same answer after it: re-emission only ever writes slots this test left SLOT_SHARED, which
                 * d_sh_reuse_ok never counts on. */
                const int sreuse = d_sh_reuse_ok(ex, a, &pair, &tbl, oreg);
                const uint32_t nrow = 3u + (a->ntex < 2u ? a->ntex : 2u);   /* table x2, tex x ntex, samp (direct rows only reuse) */
                for (uint32_t si = 0; si < nall; si++) {
                    const uint32_t slot = si < nsl ? sl[si] : (uint32_t)ap->slot[(si - nsl) / 2u] + ((si - nsl) & 1u);
                    if (slot >= D_PS_UDN) continue;
                    if (sreuse && d_sh_row_holds(a, &tbl, &pair, slot)) continue;
                    if (sreuse && si >= nrow && d_sh_abi_known(ex, &tbl, &pair, out, slot)) continue;
                    if (!((pair.ud_seen >> slot) & 1u) || pair.ud_pos[slot] >= oreg) continue;   /* not SLOT_SHARED */
                    if (!((carry->ps_ok >> slot) & 1u)) continue;                                   /* no carry: SLOT_UNSEEN stays SLOT_UNSEEN */
                    const uint32_t g10 = D_PS_UD0 + 4u * slot;
                    uint32_t g12 = 0, v12 = 0; int emit = 0, st = 0; uint32_t rst;
                    if ((rst = d_reg(rcp, ex, ds, g10, carry->ps_val[slot], &g12, &v12, &emit, &st)) != 0u) D_R2D_RET(rst);
                    if (emit) {
                        if ((rst = d_add(&e, g12, 0u, v12)) != 0u) {
                            /* build 0.0.453 item 4 (inv-f84/REPORT.txt): name THIS draw, not d_region's last
                             * packet (err_op/err_in_dword are otherwise whatever d_region's own walk left behind). */
                            if (rst == XLAT12_ERR_CAPACITY) { ds->err_op = XLAT12_REEMIT_NO_ROOM; ds->err_in_dword = da[dk]; D_R2D_RET(XLAT12_IB_ERR_TOO_LONG); }
                            D_R2D_RET(rst);
                        }
                        ds->ud_reemit_n++;
                        if (g12 == g10) d_ud_note(&pair, g10, e.n - 1u);
                    }
                }
                /* item 3 (F4): this program's declared VS ABI pointer pairs (d_table_desc's own lookup, reused;
                 * `vp->stage == 1u` the same guard d_table_desc uses). VS re-homes onto USER_DATA_GS_n exactly as
                 * a live Apple write would - the SAME d_reg/d_add path, keyed by the gfx10 address (D_VS_UD0-
                 * relative), so `g12` differs from `g10` here and d_vsud_note (not d_ud_note) records the
                 * OUTPUT position, matching d_region's own SET_SH_REG handling for the VS stage. */
                { const xlat12_abi_ptrs *vp = rcp->vs_abi_ptr1 && rcp->vs_abi_ptr1 <= XLAT12_ABI_PTR_ROWS
                                              ? &kXlat12AbiPtrs[rcp->vs_abi_ptr1 - 1u] : 0;
                  if (vp && vp->stage == 1u) {
                      /* build 0.0.470: the count through xlat12_abi_ptr_n, and (the stack) the pairs walked straight
                       * out of the row - position si is slot[si / 2] + (si & 1), exactly the old vsl[] order. */
                      uint32_t vpOver = 0u;
                      const uint32_t nvsl = 2u * xlat12_abi_ptr_n(vp, &vpOver);
                      for (uint32_t si = 0; si < nvsl; si++) {
                          const uint32_t slot = (uint32_t)vp->slot[si / 2u] + (si & 1u);
                          if (slot >= D_VS_UDN) continue;
                          if (!((pair.vsud_seen >> slot) & 1u) || pair.vsud_pos[slot] >= oreg) continue;
                          if (!((carry->vs_ok >> slot) & 1u)) continue;
                          const uint32_t g10 = D_VS_UD0 + 4u * slot;
                          uint32_t g12 = 0, v12 = 0; int emit = 0, st = 0; uint32_t rst;
                          if ((rst = d_reg(rcp, ex, ds, g10, carry->vs_val[slot], &g12, &v12, &emit, &st)) != 0u) D_R2D_RET(rst);
                          if (emit) {
                              if ((rst = d_add(&e, g12, 0u, v12)) != 0u) {
                                  /* build 0.0.453 item 4: the SAME fix as the PS loop above. */
                                  if (rst == XLAT12_ERR_CAPACITY) { ds->err_op = XLAT12_REEMIT_NO_ROOM; ds->err_in_dword = da[dk]; D_R2D_RET(XLAT12_IB_ERR_TOO_LONG); }
                                  D_R2D_RET(rst);
                              }
                              ds->ud_reemit_n++;
                              d_vsud_note(&pair, g10, e.n - 1u);
                          }
                      }
                  } }
                d_close(&e);
            }
        }
        /* build 0.0.480 (P4 UN-REDIRECT, units only): a slot an earlier draw's table step redirected, that THIS draw's
         * program can read, gets Apple's carried value re-emitted here - so the REDIRECTED rung below finds it rewritten -
         * when the carry holds it; otherwise nothing is written and the rung refuses exactly as it always did. */
        if (U && (ex->flags & XLAT12_EXTRA_UD_REEMIT) && tdesc) {
            const uint32_t rs4 = d_unit_unredirect(pf, ex, ds, &e, &pair, &tbl, oreg, da[dk]);
            if (rs4) D_R2D_RET(rs4);
        }
        /* build 0.0.536 (XLAT12_EXTRA_RECT2D, switch 92): THIS draw's VGT_GS_OUT_PRIM_TYPE, decided HERE at the draw and
         * written LAST in its region - after the re-emission and the extra block, before the pad - so nothing of the region
         * comes between it and the draw. r2dCtl bit 0 clear (OFF, and the fallback pass): not called. */
        if (r2dCtl & 1u) { const uint32_t s2 = d_r2d_draw(d_pf(pf, &pair), &e, &pair, ds, da[dk]); if (s2) D_R2D_RET(s2); }
        if (dk == 0u) ds->draw_out_len = e.n;
        /* (xlat12_ib.h XLAT12_EXTRA_RASTER_PER_DRAW): THIS draw's colour-buffer words must already be established by this
         * translation - one VIEW2 and one FDCC_CONTROL follow-on made before it - or it would run with whatever an earlier
         * submission left in two registers the gfx10 stream cannot name. */
        if (ex && (ex->flags & XLAT12_EXTRA_RASTER_PER_DRAW) && (!ds->raster_follow_view || !ds->raster_follow_attrib)) {
            ds->err_op = 0xFDu;
            ds->err_reg = !ds->raster_follow_view ? 0x28c6cu : 0x28c74u;
            ds->err_in_dword = da[dk];
            D_R2D_RET(XLAT12_IB_ERR_DRAW_SHAPE);
        }
        if (!U) {   /* build 0.0.480: a unit has no per-draw pad - its draws follow its regions (P2) */
            ds->pad_dwords += da[dk] - e.n;
            for (uint32_t k = e.n; k < da[dk]; k++) out[k] = XLAT12_IB_NOP;
            if (tdesc && da[dk] > e.n && tbl.nrun < D_TBL_RUNS) { tbl.run_at[tbl.nrun] = e.n; tbl.run_len[tbl.nrun] = da[dk] - e.n; tbl.nrun++; }
        }
        /* 0.0.313: THE INTERPOLATION GUARD, applied to THIS draw with the state in force at THIS draw.
         * Refuses rather than renders: when the bound vertex program's image exports no parameters, the fragment stage
         * must consume none - NUM_INTERP [5:0] and PARAM_GEN [6] both zero - and the register must have been positively
         * written before the draw. A stream that never wrote it leaves a value inherited from some earlier submission
         * that we did not see, so "not established" is refused exactly as a non-zero value is. */
        if (d_pf(pf, &pair)->vs_drops_params) {
            if (!pair.ps_in_seen || (pair.ps_in_ctl & XLAT12_PS_IN_CONSUMES) != 0u) {
                ds->err_reg = XLAT12_REG_PS_IN_CONTROL;
                ds->err_op = pair.ps_in_seen ? pair.ps_in_ctl : 0xFFFFFFFFu;
                ds->err_in_dword = da[dk];
                D_R2D_RET(XLAT12_IB_ERR_INTERP);
            }
            ds->interp_checked++;
        }
        /* D4-PRIME-FIXES.md item 1 (D4-1),  — MIXED FRAMES, ONE UNION BUILT PER DRAW. Through 0.0.441
         * d_readset_accum ran for EVERY draw regardless of `ps_table_abi1`; now the two accumulation paths are
         * MUTUALLY EXCLUSIVE per draw: a draw with no bound table is accumulated here, BEFORE d_inline_desc converts
         * any inline record in place (d_readset_accum's own inline-image branch needs the raw gfx10 bytes); a draw
         * WITH a bound table is accumulated AFTER d_table_desc runs, below, from the table step's OWN export
         * (d_readset_from_table) - re-reading the raw slots here would both duplicate a stronger fact the table step
         * already proves and read the WRONG bytes once the table step rewrites them in place. If the table step
         * itself did not run for such a draw (XLAT12_EXTRA_TABLE_DESC off: the descriptor port), its export is
         * UNKNOWN, never "no pointers" - decline. region_from is `cursor`, the SAME bound the table step's
         * ABI-pointer loop uses for "inherited". Without the flag nothing here runs. */
        if (ex && (ex->flags & XLAT12_EXTRA_READSET)) {
            const xlat12_draw_profile *rcp = d_pf(pf, &pair);
            if (rcp->ps_table_abi1 == 0u) d_readset_accum(rcp, &pair, out, ds, oreg, ex);
            else if (!tdesc) ds->rs_declined = 1u;
        }
        /* D4-PRIME-FIXES.md item 4 (D4-4),  — THIS DRAW'S OWN INDEX RANGE. Read from the draw packet's
         * OWN dwords (`da[dk]` is this draw's header, still untouched here - the draw is copied verbatim below);
         * nothing here changes an output dword. `ib_type`/`ib_base`/`ib_size` are the per-segment DPair state
         * INDEX_BASE/INDEX_BUFFER_SIZE/INDEX_TYPE latched above. Size 0 -> 2 B (DX_INDEX_16), 1 -> 4 B
         * (DX_INDEX_32), 2 -> 1 B (DX_INDEX_8); 3 or never written declines (xlat12_ib.h's own convention: this is
         * not a value we may guess). */
        if (ex && (ex->flags & XLAT12_EXTRA_READSET)) {
            const uint32_t dop = PO(in[da[dk]]);
            const uint32_t dl = plen_at(in, da[dk], n);
            if (dop == OP_DRAW_INDEX_2 && dl >= 6u) {
                if (!pair.ib_type_seen || pair.ib_type >= 3u) { ds->rs_declined = 1u; }
                else {
                    const uint32_t sz = pair.ib_type == 0u ? 2u : pair.ib_type == 1u ? 4u : 1u;
                    const uint64_t addr = (uint64_t)in[da[dk] + 2u] | (((uint64_t)in[da[dk] + 3u] & 0xFFFFull) << 32);
                    const uint64_t count = (uint64_t)in[da[dk] + 4u];
                    d_rs_range(ds, addr, count * (uint64_t)sz);
                }
            } else if (dop == OP_DRAW_INDEX_OFFSET_2 && dl >= 4u) {
                if (!pair.ib_type_seen || pair.ib_type >= 3u || !pair.ib_base) { ds->rs_declined = 1u; }
                else {
                    const uint32_t sz = pair.ib_type == 0u ? 2u : pair.ib_type == 1u ? 4u : 1u;
                    const uint64_t offset = (uint64_t)in[da[dk] + 1u];
                    const uint64_t count = (uint64_t)in[da[dk] + 2u];
                    if (offset + count > (uint64_t)pair.ib_size) { ds->rs_declined = 1u; }
                    else d_rs_range(ds, pair.ib_base + offset * (uint64_t)sz, count * (uint64_t)sz);
                }
            }
        }
        /* (XLAT12_EXTRA_INLINE_DESC, default off): the fragment program in force at THIS draw samples through inline
         * records - convert them in place, or refuse. Without the flag nothing here runs and the output is unchanged. */
        if (ex && (ex->flags & XLAT12_EXTRA_INLINE_DESC)) {
            const xlat12_draw_profile *cp = d_pf(pf, &pair);
            if (cp->ps_inline_tex1 || cp->ps_inline_samp1) {
                const uint32_t si = d_inline_desc(cp, ex, &pair, out, ds, da[dk]);
                if (si) D_R2D_RET(si);
            }
        }
        /* M4-DESC-TABLE-IMPL (XLAT12_EXTRA_TABLE_DESC, default off): no draw may read a user-data write an earlier draw's table
         * step redirected; then, when the fragment program in force reads a class-19 table, gather, translate, place, redirect. */
        if (tdesc) {
            /* 0.0.390 ( part 5 (i)): CLEAR THE EXPORTED INPUT LIST FOR THIS DRAW BEFORE ANY RUNG OF THE TABLE
             * STEP, not only inside d_table_desc. The REDIRECTED rung below refuses WITHOUT entering that function, and
             * a caller that then read the list would read THE PREVIOUS DRAW'S INPUTS as this draw's - the exact shape of
             * the "stale reading" defects this project has already paid for. Nothing else in the translator reads them. */
            d_in_clear(ds);
            /* build 0.0.454 item 1 (switch 48): a draw that keeps the reusable shadow READS the shadow's
             * redirects of its OWN row's table / texture / sampler slots - that is the point - so exactly those
             * slots are exempt. Any other redirected slot the program can read still refuses. 0 without the flag. */
            const xlat12_draw_profile *rcp0 = d_pf(pf, &pair);
            const DTableAbi *ra = (rcp0->ps_table_abi1 && rcp0->ps_table_abi1 <= D_TBL_ABIS) ? &kDTableAbi[rcp0->ps_table_abi1 - 1u] : 0;
            const int rreuse = ra && d_sh_reuse_ok(ex, ra, &pair, &tbl, oreg);
            for (uint32_t k = 0; k < D_PS_UDN; k++) {
                if (rreuse && d_sh_row_holds(ra, &tbl, &pair, k)) continue;
                /* build 0.0.453 item 1 (Fix E, inv-f84/REPORT.txt): a redirected slot this draw's OWN program
                 * cannot read (k is at or past the RSRC2_PS USER_SGPR count IN FORCE, as this translation wrote it) is
                 * not a hazard - the program never loads it. Skip ONLY when RSRC2_PS was actually seen this translation;
                 * if it was never written, ps_usg/ps_usg_seen stay at their zero-init and the rung keeps refusing exactly
                 * as before (0.0.452's behaviour), because an unknown USER_SGPR count might still cover the slot. */
                if (pair.ps_usg_seen && k >= pair.ps_usg) continue;
                if (((tbl.patched >> k) & 1u) && ((pair.ud_seen >> k) & 1u) && pair.ud_pos[k] == tbl.ppos[k])
                    D_R2D_RET(d_tbl_fail(ds, da[dk], XLAT12_TDESC_REDIRECTED));
            }
            const xlat12_draw_profile *cp = d_pf(pf, &pair);
            if (cp->ps_table_abi1) {
                /* build 0.0.480 (C4): a unit's cache invalidate goes INLINE, before its first table draw */
                if (U) { const uint32_t si = d_unit_inv(ex, &e, &tbl, ds, da[dk]); if (si) D_R2D_RET(si); }
                if (ex->flags & XLAT12_EXTRA_DRAW_ELIDE) { ds->de_dcc0 = ds->dcc_unproven; ds->de_nl = 0u; }   /* 0.0.500; 0.0.512 */
                /* build 0.0.552 (XLAT12_DE_CLASS_AN, switch 110): AN's draw becomes a same-length NOP BEFORE its table step (the
                 * refusal-side elide's own state: nothing of its table exists). SHADOW and every other program: d_de_an answers 0. */
                if ((ex->flags & XLAT12_EXTRA_DRAW_ELIDE) && d_de_an(cp, ex, ds, in, n, da[dk])) {
                    const uint32_t la = plen_at(in, da[dk], n);
                    const uint32_t sa = d_draw_elide_emit(U, &e, out, da[dk], la, ds);
                    if (sa) D_R2D_RET(sa);
                    cursor = da[dk] + la;
                    continue;
                }
                const uint32_t st = d_table_desc(cp, ex, &pair, &tbl, out, ds, da[dk], oreg);
                if (st) {
                    /* build 0.0.500 (xlat12_ib.h XLAT12_EXTRA_DRAW_ELIDE): decided HERE, at the table step's return and
                     * nowhere else - a PROVENANCE refusal leaves this draw's table unplaced and unredirected. Admitted: the
                     * draw becomes a same-length NOP and the next region starts after it (no fill-colour step, no read-set
                     * export: the draw reads nothing). Otherwise the refusal stands, byte for byte. */
                    if (!((ex->flags & XLAT12_EXTRA_DRAW_ELIDE) && d_draw_elide(cp, ex, ds, in, n, da[dk], st))) D_R2D_RET(st);
                    const uint32_t le = plen_at(in, da[dk], n);
                    const uint32_t se = d_draw_elide_emit(U, &e, out, da[dk], le, ds);
                    if (se) D_R2D_RET(se);
                    cursor = da[dk] + le;
                    continue;
                }
                /* D4-PRIME-FIXES.md item 1 (D4-1) — this draw's table export is now ds->in_* (d_table_desc's own
                 * write); carry it into the accumulated read-set exactly as d_readset_accum does above. */
                if (ex && (ex->flags & XLAT12_EXTRA_READSET)) d_readset_from_table(ds);
            }
        }
        /* 0.0.398 (default off): retarget the fill's colour pointer, in place, at the ONE draw whose
         * in-force fragment identity is ws_B_ColorFill. Off, d_fill_color is not called and nothing here runs. */
        if (ex && (ex->flags & XLAT12_EXTRA_FILL_COLOR)) d_fill_color(d_pf(pf, &pair), ex, &pair, out, ds);
        {                               /* copy this draw at its own index and carry on with the next region */
            const uint32_t l = plen_at(in, da[dk], n);
            if (U) {                    /* build 0.0.480 (P2): a unit's draw follows its region */
                const uint32_t sd = d_unit_draw(U, &e, in, da[dk], l, ds);
                if (sd) D_R2D_RET(sd);
            } else for (uint32_t k = 0; k < l; k++) out[da[dk] + k] = in[da[dk] + k];
            cursor = da[dk] + l;
        }
    }
    if (ex && (ex->flags & XLAT12_EXTRA_RASTER) && !(ex->flags & XLAT12_EXTRA_RASTER_PER_DRAW) && ds->raster_follow != 2u) {
        ds->err_op = 0xFEu; D_R2D_RET(XLAT12_IB_ERR_DRAW_SHAPE);   /* the per-translation rule, unchanged without's flag */
    }
    /* 0.0.309: THE REGION AFTER THE LAST DRAW is translated like every other region, not copied verbatim
     * under a restricted op list. That list - NOP, draw, EVENT_WRITE, ACQUIRE_MEM, RELEASE_MEM, NUM_INSTANCES - was the
     * shape of the tri suite's tail; a real client segment carries REGISTER WRITES after its last draw and was refused
     * IB_ERR_DRAW_SHAPE for it (measured: segment 0 of a captured SecurityAgent frame, op 0x69 at dword 2607, six dwords
     * past the last draw). Translating it is byte-identical wherever the tail really is only those ops, because every one
     * of them is pass-through: r44's golden vectors are unchanged. */
    {
        DEmit e;
        e.out = out; e.cap = n; e.n = cursor; e.open = 0; e.op = 0; e.flags = 0; e.hdr = 0; e.next_off = 0; e.count = 0;
        /* build 0.0.480 (P2): a unit's tail region starts at its output cursor - or at its own INPUT dword when the
         * stream is not ahead of it, so the final trailer (and the fence828 packet in it) keeps its offset */
        if (U) e.n = d_unit_tail(U, out, cursor);
        const uint32_t rs = d_region(pf, ex, ds, in, n, out, cursor, n, &e, &pair, &tbl);
        if (rs != 0u) D_R2D_RET(rs);
        d_close(&e);
        ds->pad_dwords += n - e.n;
        ds->tail_pad_dwords = n - e.n;   /*: the tail run alone - the only pad an end-of-pipe packet may use */
        for (uint32_t k = e.n; k < n; k++) out[k] = XLAT12_IB_NOP;
        /* build 0.0.480 (P3 + the HS pairs + the constituent table): place every deferred record, patch the VAs */
        if (U) { const uint32_t sf = d_unit_finish(ex, U, out, n, e.n, cursor, ds); if (sf) D_R2D_RET(sf); }
    }
    i = n;
    ds->err_op = 0xFFFFFFFFu; ds->err_in_dword = 0;
    uint32_t badA = 0, badOp = 0;
    if (d_verify(out, n, (ex && (ex->flags & XLAT12_EXTRA_NCLEAR)) ? 1u : 0u, (ex && (ex->flags & XLAT12_EXTRA_TBLCACHE)) ? 1u : 0u,
                 &badA, &badOp) != 0u) {
        ds->err_reg = badA; ds->err_op = badOp;
        if (U && U->pool) (void)xlat12_pool_undo(U->pool);   /* build 0.0.480: a refused unit leaves no pool record behind */
        if (U && U->spill) (void)xlat12_pool_undo(U->spill);   /* build 0.0.522: nor a spill record */
        D_R2D_RET(XLAT12_IB_ERR_VERIFY);
    }
    /* build 0.0.500: the elide's backstop - the draws left in the output are exactly the draws not elided. */
    if (ex && (ex->flags & XLAT12_EXTRA_DRAW_ELIDE) && xlat12_ib_de_backstop(out, n, ds)) {
        if (U && U->pool) (void)xlat12_pool_undo(U->pool);
        if (U && U->spill) (void)xlat12_pool_undo(U->spill);   /* build 0.0.522 */
        D_R2D_RET(XLAT12_IB_ERR_VERIFY);
    }
    /* build 0.0.536 (XLAT12_EXTRA_RECT2D): the translation's own backstop over the whole output - RECT_2D only for RECTLIST. */
    uint32_t r2dAt = 0u;   /* build 0.0.548 item B: where the backstop refused (the OUTPUT dword; n = the end rule) */
    if ((r2dCtl & 1u) && xlat12_ib_rect2d_check_at(out, n, pf->gs_out_prim_type, &r2dAt)) {
        ds->err_op = XLAT12_R2D_BACKSTOP; ds->err_reg = 0x30998u; ds->err_in_dword = r2dAt;
        if (U && U->pool) (void)xlat12_pool_undo(U->pool);
        if (U && U->spill) (void)xlat12_pool_undo(U->spill);
        D_R2D_RET(XLAT12_IB_ERR_VERIFY);
    }
    if (out_len) *out_len = n;
    D_R2D_RET(0);
  }
d_r2d_done:
    /* build 0.0.537 (XLAT12_EXTRA_PWS): a flagged pass refused after it converted runs again without the conversion (the same
     * block, pwsCtl bit 0 clear): today's output where the barriers are concerned, every barrier counted no-room. First, so a
     * RECT_2D fallback below keeps its own rule. */
    if ((pwsCtl & 1u) && r2dSt && ds && ds->pws_conv) {
        xlat12_unit *const Up = d_unit_of(ex);
        if (Up && Up->pool) (void)xlat12_pool_undo(Up->pool);
        if (Up && Up->spill) (void)xlat12_pool_undo(Up->spill);
        pwsCtl = 2u | ((r2dSt < 0xFFu ? r2dSt : 0xFFu) << 8);
        goto d_r2d_pass;
    }
    if ((pwsCtl & 2u) && ds) { ds->pws_fallback = 1u; ds->pws_on_st = (uint8_t)(pwsCtl >> 8); }
    if ((r2dCtl & 1u) && r2dSt && ds && (ds->r2d_written | ds->r2d_restored | ds->r2d_noroom)) {
        xlat12_unit *const Uf = d_unit_of(ex);
        if (Uf && Uf->pool) (void)xlat12_pool_undo(Uf->pool);
        if (Uf && Uf->spill) (void)xlat12_pool_undo(Uf->spill);
        r2dCtl = 2u | ((r2dSt < 0xFFu ? r2dSt : 0xFFu) << 8) | ((uint32_t)ds->r2d_rect << 16) | ((uint32_t)ds->r2d_noroom << 24);
        r2dOnA = ((ds->err_op & 0xFFu) << 24) | (ds->err_reg & 0xFFFFFFu); r2dOnB = ds->err_in_dword;   /* build 0.0.547 */
        goto d_r2d_pass;   /* the fallback: the same block, bit 0 clear - today's translation (never a second frame) */
    }
    if ((r2dCtl & 2u) && ds) {
        ds->r2d_rect = (uint8_t)(r2dCtl >> 16); ds->r2d_noroom = (uint8_t)(r2dCtl >> 24); ds->r2d_fallback = 1u;
        ds->r2d_on_st = (uint8_t)(r2dCtl >> 8);
        ds->r2d_on_op = r2dOnA >> 24; ds->r2d_on_reg = r2dOnA & 0xFFFFFFu; ds->r2d_on_dw = r2dOnB;   /* build 0.0.547 */
    }
    return r2dSt;
}
#undef D_R2D_RET
