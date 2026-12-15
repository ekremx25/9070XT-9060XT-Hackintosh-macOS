// xlat12_ib_descriptor_bind.inc — part of xlat12_ib.c: descriptor binding, draw elision policy and program resolution
/* Gather, translate and place the class-19 records of the fragment program in force at THIS draw; redirect its user data. */
/* ---- build 0.0.500 (xlat12_ib.h XLAT12_EXTRA_DRAW_ELIDE, switch 66; an internal design note Q4) -------------------
 * THE POLICY TABLE. A row names a fragment program by its kDTableAbi identity (ndw, fnv), the class that enables it
 * (ex->draw_elide_rows), and whether its refused texture must be a stripped DCC record. Every row's program is store-free:
 * CONFIRMED on its gfx1201 object (re/pc-26.6.2/xlat/windowserver-r2/work/<P>/<name>.pal.o, `llvm-objdump -d --mcpu=gfx1201`,
 *: U TvcmXh_Isrc - image_load 1, image_sample 1, global_load_d16_b16 1, export mrt0 1; Y TkfhBvcmXh_Isrc -
 * image_load 1, image_sample 1, export mrt0 2; AO TmuaXh_IsrcCcl_Icir - image_sample 1, ds_param_load 8, export mrt0 1; not one
 * *_store*, *_atomic* or scratch store in any of the three. SUSPECTED only that the blob's substituted images equal those
 * objects byte for byte (DRAW-ELIDE.md "what I could not establish"). */
/* build 0.0.512: `nl_tex` - 0xFF = the LAST-texture rule (every row before this build); otherwise the ONE texture index the
 * row's refusal may be on while later textures exist (the NOT-LAST case, XLAT12_DE_CLASS_GLASS): every later texture must then
 * be proven by the table step's own probe (d_de_probe_rest), and a refusal on any other texture - its last included - refuses.
 * Moved above d_table_desc (unchanged rows) so the table step can ask it; BD and BA added. */
typedef struct { uint32_t ndw, fnv, require_dcc, cls, row, nl_tex; } DDrawElideRow;
static const DDrawElideRow kDrawElideRows[] = {
    { 192u, 0x92c6ae13u, 1u, XLAT12_DE_CLASS_UY, XLAT12_DE_ROW_U,  0xFFu },   /* ws_U_TvcmXh_Isrc: the clock box over X */
    { 372u, 0x5276813bu, 1u, XLAT12_DE_CLASS_UY, XLAT12_DE_ROW_Y,  0xFFu },   /* ws_Y_TkfhBvcmXh_Isrc: the clock's second layer */
    { 168u, 0xb4fc3c24u, 0u, XLAT12_DE_CLASS_AO, XLAT12_DE_ROW_AO, 0xFFu },   /* ws_AO_TmuaXh_IsrcCcl_Icir: the login panel material */
    /* build 0.0.512 (xlat12_ib.h XLAT12_DE_CLASS_GLASS): the clock's glass passes, both store-free
     * (their gfx1201 objects, CONFIRMED: BD image_sample 2 / image_sample_l 5 / global_load_d16 9 / export mrt0 2;
     * BA image_sample 2 / export mrt0 1; no store, atomic or scratch op in either). BD's kDTableAbi row: textures s4 s6, no
     * sampler - its texture 1 (s6) is the frozen distance surface, the LAST texture; BA's: textures s10 (tex0, the distance
     * surface) and s12 (tex1, the colour ramp) - the refusal it may carry is on texture 0 only (nl_tex 0). */
    { 1271u, 0x3858ea3au, 1u, XLAT12_DE_CLASS_GLASS, XLAT12_DE_ROW_BD, 0xFFu },   /* ws_BD_glass_background_lph */
    { 120u, 0x8e1812e4u, 1u, XLAT12_DE_CLASS_GLASS, XLAT12_DE_ROW_BA, 0u },       /* ws_BA_TdfgXh_Isrc: NOT-LAST, texture 0 */
};
/* The enabled row for a kDTableAbi identity (the LAST match, as the loop always took), or 0. Pure. */
static const DDrawElideRow *d_de_row(const xlat12_draw_extra *ex, uint32_t ndw, uint32_t fnv)
{
    const DDrawElideRow *r = 0;
    for (uint32_t k = 0; k < sizeof kDrawElideRows / sizeof kDrawElideRows[0]; k++)
        if (kDrawElideRows[k].ndw == ndw && kDrawElideRows[k].fnv == fnv && (ex->draw_elide_rows & kDrawElideRows[k].cls))
            r = &kDrawElideRows[k];
    return r;
}

/* build 0.0.512 (XLAT12_DE_CLASS_GLASS, the NOT-LAST case) — THE PROBE. Asked by the table step ONLY at a PROVENANCE refusal on
 * texture `from - 1` of an enabled not-last row (d_de_row(..)->nl_tex == from - 1): every LATER texture of the row is read (the
 * same double read), translated (the same port, the same flags) and asked (the same ask, chosen exactly as the loop chooses it).
 * 1 only when every one of them is PROVEN (the ask answered 1 - a linear record admitted unproven is NOT proven). It writes no
 * byte of `out`, no export, no counter, no placement: its translations go to its own scratch and are thrown away. Noinline:
 * d_table_desc's frame does not carry its locals. */
static D_NOINLINE uint32_t d_de_probe_rest(const xlat12_draw_extra *ex, const DTableAbi *a, uint64_t ibase, const uint32_t *aidx,
                                           uint32_t from)
{
    uint32_t rec[8], g[8], code = 0u, dropped = 0u;
    if (from >= a->ntex) return 0u;
    for (uint32_t i = from; i < a->ntex && i < 3u; i++) {
        if (!d_tbl_read(ex, ibase + d_tbl_off(aidx[i], 5u), 8u, rec, &code)) return 0u;
        dropped = 0u;
        if (xlat12_table_img_desc_ex(rec, g, &dropped, ex->flags)) return 0u;
        const uint32_t dcc = (dropped >> 2) & 1u;
        const uint32_t mode = (g[3] >> 20) & 0x1Fu;
        const uint64_t sva = ((uint64_t)(rec[1] & 0xFFu) << 40) | ((uint64_t)rec[0] << 8);
        const uint32_t elemBytes = xlat12_format_elem_bytes((rec[1] >> 20) & 0x1FFu);
        uint32_t clamp = 0u;
        const int proven = dcc ? (ex->desc_dcc_ok ? (ex->desc_dcc_ok(ex->desc_ctx, sva, mode, elemBytes) == 1) : 0)
                         : ex->desc_tiled_okt ? (ex->desc_tiled_okt(ex->desc_ctx, sva, mode, elemBytes, rec, &clamp) == 1)
                         : ex->desc_tiled_ok ? (ex->desc_tiled_ok(ex->desc_ctx, sva, mode, elemBytes) == 1) : 0;
        if (!proven) return 0u;
    }
    return 1u;
}
/* The table step's side of the not-last case (called only at a PROVENANCE refusal on texture `i`, only under the flag): records in
 * ds->de_nl whether this refusal is an enabled not-last row's own texture and whether every later texture proved. Noinline. */
static D_NOINLINE void d_de_nl_note(const xlat12_draw_extra *ex, const DTableAbi *a, uint64_t ibase, const uint32_t *aidx,
                                    uint32_t i, xlat12_draw_stats *ds)
{
    if (!(ex->draw_elide_rows & XLAT12_DE_CLASS_GLASS) || i + 1u >= a->ntex || i >= 3u) return;
    const DDrawElideRow *r = d_de_row(ex, a->ndw, a->fnv);
    if (!r || r->nl_tex != i) return;
    ds->de_nl = (uint8_t)((i + 1u) | (d_de_probe_rest(ex, a, ibase, aidx, i + 1u) ? 0x10u : 0u));
}
/* build 0.0.554 (ADMIT-STALE-112.md section 3) - THE STALE-ADMIT ASK, out of line: d_table_desc's frame (its stack budget)
 * does not carry its locals, and six arguments keep every one in a register (the record's VA and element size are re-derived from `rec`
 * exactly as the caller derives them). Called ONLY from d_table_desc's image loop, only for a TILED record that is NOT DCC-stripped and that
 * every proof ask refused, and only with ex->desc_stale_ok non-NULL. Returns 0 (no), 1 (admitted) or 2 (admitted, and the callback asked
 * for the mip-0 clamp); only the callback's exact 1 admits (any other value, including a negative one, is a no). Counts the ask and the yes. */
static D_NOINLINE uint32_t d_stale_admit(const xlat12_draw_extra *ex, const DTableAbi *a, xlat12_draw_stats *ds, uint32_t at_i,
                                         const uint32_t *rec, uint32_t mode)
{
    uint32_t cl = 0u;
    const uint64_t sva = ((uint64_t)(rec[1] & 0xFFu) << 40) | ((uint64_t)rec[0] << 8);
    ds->stale_asked++;
    if (ex->desc_stale_ok(ex->desc_ctx, ((uint64_t)a->ndw << 32) | a->fnv, at_i, rec, sva, mode,
                          xlat12_format_elem_bytes((rec[1] >> 20) & 0x1FFu), &cl) != 1) return 0u;
    ds->stale_admitted++;
    return cl == 1u ? 2u : 1u;
}
/* build 0.0.536 fix round: noinline, pinning 0.0.535's code shape - the one-block retry in xlat12_ib_translate_draw_ex made the
 * compiler start inlining this into it (+0x150 on that frame); out of line it costs exactly what it cost at 0.0.535. */
static __attribute__((noinline)) uint32_t d_table_desc(const xlat12_draw_profile *cp, const xlat12_draw_extra *ex, const DPair *p, DTable *tb, uint32_t *out,
                             xlat12_draw_stats *ds, uint32_t draw_at, uint32_t region_from)
{
    /* 0.0.390 ( part 5 (i)): CLEAR the exported input list first, so a refusal here can never leave the previous
     * draw's list standing for the caller to read as this draw's. Nothing below reads any of these fields. The caller
     * clears it too, before the rung that refuses without entering this function at all. */
    d_in_clear(ds);
    if (cp->ps_table_abi1 > D_TBL_ABIS) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_TOO_MANY);
    const DTableAbi *a = &kDTableAbi[cp->ps_table_abi1 - 1u];
    ds->in_abi = cp->ps_table_abi1;
    /* build 0.0.447 (S5-COVERAGE-PART2.md Q1/Q4 step 5) — `class11` is 1 for a program whose sampler arrives
     * through a POINTER to a table of index entries (AI's shape; see the DTableAbi struct's own comment) instead
     * of a direct index SGPR (every row shipped so far). sl[] grows to 6 to hold BOTH slots of that pointer beside
     * table/tex, where the direct-SGPR shape only ever needed 5 (table x2, tex x2, samp x1). */
    const int class11 = d_tbl_c11(a);
    /* build 0.0.470 (NO-SAMPLER-CLASS10.md sections 1-2): the two new shapes, from the row's own fields. */
    const int class10 = d_tbl_c10(a), nosamp = d_tbl_nosamp(a);
    /* a malformed row (more entries than this file tracks, XLAT12_TDESC_TABLE_MAX_SAMP) is a build-time defect,
     * not a stream defect - refused the same way an out-of-range ABI-pointer slot already is (TOO_MANY), rather
     * than silently truncated. Unreachable today: every shipped row has class11 == 0. */
    if (class11 && a->nsamp > XLAT12_TDESC_TABLE_MAX_SAMP) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_TOO_MANY);
    /* build 0.0.448 (review addition item 8) — a class-11 row's OWN shape must be internally
     * consistent BEFORE any placement: `nsamp == 0` would place zero entries while the redirect below still
     * points the class-11 SGPR pair at a (degenerate) entries table, and `nsamp != ntex` would place a different
     * number of entries than there are images to pair them with (S5-COVERAGE-PART2.md Q1: "entry i sits at
     * samptbl_va + 8*i", one per texture, by construction) - either is a BUILD-TIME row defect, refused the same
     * way the entry-count-over-max row above is, never silently placed or truncated. AI's real row (ntex 2,
     * nsamp 2) is unaffected; unreachable for every shipped row today (samptbl == 0xff everywhere else). */
    if (class11 && !xlat12_class11_row_ok(a->ntex, a->nsamp)) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_TOO_MANY);
    /* build 0.0.470: the WHOLE row's shape (d_tbl_row_ok, which repeats the two class-11 rules above), and - for a
     * class-10 or class-11 row - the entry table's page must be declared by the program's ABI-pointer row, or nothing
     * names that page to the dependency rule (NO-SAMPLER-CLASS10.md section 2; AI's, BA's and BB's rows declare s4). */
    if (!d_tbl_row_ok(a)) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_TOO_MANY);
    if (class10 && !d_tbl_abi_declares(a, a->textbl1 - 1u)) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_TOO_MANY);
    if (class11 && !d_tbl_abi_declares(a, a->samptbl)) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_TOO_MANY);
    uint32_t sl[6], ns = 0, code = 0;
    /* build 0.0.454 item 1 (switch 48): does this draw keep the translation's reusable shadow? 0 without the
     * flag, so every line below is the fresh path's, byte for byte. A slot that still holds the shadow's redirect
     * is not a SLOT_SHARED write of Apple's: its APPLE value is the one the shadow recorded (tva / tidx / sidx). */
    const int reuse = d_sh_reuse_ok(ex, a, p, tb, region_from);
    /* build 0.0.470: the slot list per shape (at most 6: class 11 table 2 + tex 2 + samptbl 2; class 10 table 2 +
     * textbl 2 + samp 1; direct table 2 + tex 2 + samp 1; no-sampler table 2 + tex 2). A class-10 row's texture indices
     * live in Apple's entry table, not in user data, so its textbl pair takes their place; a no-sampler row names NO
     * sampler slot at all (the design's N2: a stream that writes none translates). */
    sl[ns++] = a->table; sl[ns++] = a->table + 1u;
    if (class10) { sl[ns++] = a->textbl1 - 1u; sl[ns++] = a->textbl1; }
    else for (uint32_t i = 0; i < a->ntex && i < 2u; i++) sl[ns++] = a->tex[i];
    if (class11) { sl[ns++] = a->samptbl; sl[ns++] = a->samptbl + 1u; } else if (!nosamp) { sl[ns++] = a->samp; }
    for (uint32_t i = 0; i < ns; i++) {
        if (reuse && d_sh_holds(tb, p, sl[i])) continue;
        if (sl[i] >= D_PS_UDN || !((p->ud_seen >> sl[i]) & 1u)) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_SLOT_UNSEEN);
        if (p->ud_pos[sl[i]] < region_from) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_SLOT_SHARED);
    }
    /* build 0.0.508 (item 8) - THE INDEX-POINTER RUNG, ungated (a refusal). A no-sampler row
     * with ONE texture at s6 (the `{6,0,0}` rows T, AP, AR, AV, AW, AX) reads s6 as an image-heap index. When THIS
     * translation wrote the index slot's high word (s7) NON-ZERO, s6:s7 is a 64-bit value and heap base + 32*s6 names no
     * record the program reads: refuse before anything is read or placed. s7 is never a redirected slot (only the table
     * pair and the index are), so its output dword is Apple's own. A slot 7 this translation did not write is unchanged
     * (the brief's rung is "non-zero", and the census over run10p/run10q found s7 written 0 at every such draw). */
    if (nosamp && a->ntex == 1u && a->tex[0] == 6u && ((p->ud_seen >> 7u) & 1u) && out[p->ud_pos[7u]] != 0u)
        return d_tbl_fail(ds, draw_at, XLAT12_TDESC_IDX_PTR);
    /* the DIRECT-SGPR shape's own index, refused here exactly as before; the class-11 shape's per-texture indices
     * are read a few lines below instead (`sIdx[]`), each refused the SAME way (bit 31 = override). */
    uint32_t sv = 0;
    /* build 0.0.470: a no-sampler row reads no sampler slot (it has none); sv stays 0 and is used nowhere. */
    if (!class11 && !nosamp) {
        if (reuse && d_sh_holds(tb, p, a->samp)) {
            const uint32_t q = out[p->ud_pos[a->samp]];              /* the shadow's S# position it redirected to */
            if (q >= tb->sh.sn) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_UNSTABLE);
            sv = tb->sh.sidx[q];                                      /* Apple's index, checked for bit 31 when placed */
        } else {
            sv = out[p->ud_pos[a->samp]];
            if (sv >> 31) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_SAMP_OVERRIDE);
        }
    }
    const uint64_t tva = reuse ? tb->sh.tva
                               : ((uint64_t)out[p->ud_pos[a->table]] | ((uint64_t)out[p->ud_pos[a->table + 1u]] << 32));
    /* 0.0.390 ( part 5 (ii)): THE RAW-POINTER PAGES THIS PROGRAM'S ABI DECLARES, read from the stream's own
     * user-data writes at the slots xlat12_abi_ptrs.h transcribes from the ABI JSON roles. A program with no row, or a
     * declared slot the stream never wrote, leaves `in_ptr_known` 0 / counts an INHERITED slot - both of which the kext's
     * rule refuses on. Read-only: nothing below consults these and no output dword changes.
     *
     * 0.0.391 ( conditions 2 and 4). TWO CHANGES, both of them the review's:
     *   (2) a declared slot this stream did not write is no longer folded into `in_over`. It is INHERITED - the value
     *       lives in an SGPR some earlier submission left - and that is a different fact from "the list did not fit",
     *       which is what `in_over` means. Both still refuse; they refuse under different names now. A slot INDEX out of
     *       range is a malformed ABI row, i.e. a list problem, and stays `in_over`.
     *   (4) the VERTEX stage's declared pointers are gathered too, from its own user-data record. Through 0.0.390 the
     *       three vertex rows of xlat12_abi_ptrs.h were reachable by no call site at all. */
    {
        const xlat12_abi_ptrs *ap = xlat12_abi_ptr_row(a->ndw, a->fnv);
        if (ap) {
            ds->in_ptr_known = 1u;
            /* build 0.0.470 (NO-SAMPLER-CLASS10.md section 2): the count through xlat12_abi_ptr_n - a row declaring
             * more pointers than in_ptr[] holds sets in_over (refused), never silently loses its tail. */
            const uint32_t np = xlat12_abi_ptr_n(ap, &ds->in_over);
            for (uint32_t q = 0; q < np; q++) {
                const uint32_t s0 = ap->slot[q];
                if (s0 + 1u >= D_PS_UDN) { ds->in_over = 1u; continue; }
                /* build 0.0.454 item 1 (switch 48): a REUSING draw names what a fresh placement would - Apple's
                 * table VA for the table pair the shadow still holds (the pair's output dwords are OUR redirect), and
                 * an earlier region's un-redirected write the carry still holds (d_sh_abi_known: the SGPR already
                 * carries that value; the re-emission step skipped it for this draw). Anything else is unchanged. */
                if (reuse && s0 == a->table && d_sh_holds(tb, p, s0) && d_sh_holds(tb, p, s0 + 1u)) {
                    ds->in_ptr[ds->in_nptr++] = tb->sh.tva;
                    continue;
                }
                int known = ((p->ud_seen >> s0) & 1u) && ((p->ud_seen >> (s0 + 1u)) & 1u) &&
                            p->ud_pos[s0] >= region_from && p->ud_pos[s0 + 1u] >= region_from;
                if (!known && reuse)
                    known = ((((p->ud_seen >> s0) & 1u) && p->ud_pos[s0] >= region_from) || d_sh_abi_known(ex, tb, p, out, s0)) &&
                            ((((p->ud_seen >> (s0 + 1u)) & 1u) && p->ud_pos[s0 + 1u] >= region_from) ||
                             d_sh_abi_known(ex, tb, p, out, s0 + 1u));
                if (!known) { ds->in_ptr_inherit++; continue; }
                ds->in_ptr[ds->in_nptr++] = (uint64_t)out[p->ud_pos[s0]] | ((uint64_t)out[p->ud_pos[s0 + 1u]] << 32);
            }
        }
        const xlat12_abi_ptrs *vp = cp->vs_abi_ptr1 && cp->vs_abi_ptr1 <= XLAT12_ABI_PTR_ROWS
                                    ? &kXlat12AbiPtrs[cp->vs_abi_ptr1 - 1u] : 0;
        if (vp && vp->stage == 1u) {
            ds->in_vptr_known = 1u;
            const uint32_t nvp = xlat12_abi_ptr_n(vp, &ds->in_over);   /* build 0.0.470: as the fragment loop */
            for (uint32_t q = 0; q < nvp; q++) {
                const uint32_t s0 = vp->slot[q];
                if (s0 + 1u >= D_VS_UDN) { ds->in_over = 1u; continue; }
                /* build 0.0.455 item 1 (switch 52, 's known-slot rule): a slot written EARLIER in
                 * THIS translation is no longer unconditionally INHERITED - if the carry still holds exactly that
                 * write (d_vs_slot_known), the SGPR still carries Apple's value and the slot is known. OFF (or with
                 * no carry), d_vs_slot_known always answers 0 and this is 0.0.454's expression, character for
                 * character. */
                const int k0 = ((p->vsud_seen >> s0) & 1u) &&
                               (p->vsud_pos[s0] >= region_from || d_vs_slot_known(ex, p->vsud_seen, p->vsud_pos, out, s0));
                const int k1 = ((p->vsud_seen >> (s0 + 1u)) & 1u) &&
                               (p->vsud_pos[s0 + 1u] >= region_from || d_vs_slot_known(ex, p->vsud_seen, p->vsud_pos, out, s0 + 1u));
                if (!k0 || !k1) { ds->in_ptr_inherit++; continue; }
                if (p->vsud_pos[s0] < region_from || p->vsud_pos[s0 + 1u] < region_from) ds->vs_known_n++;
                ds->in_vptr[ds->in_nvptr++] = (uint64_t)out[p->vsud_pos[s0]] | ((uint64_t)out[p->vsud_pos[s0 + 1u]] << 32);
            }
        } else if ((ex->flags & XLAT12_EXTRA_READSET) && cp->vs_readset1 && cp->vs_readset1 <= XLAT12_READSET_COUNT) {
            /* 0.0.444 (an internal review note (B) item K(i), D1 hole) — NO xlat12_abi_ptrs.h ROW for this
             * VERTEX program (I, G, V and attr - a table-bound draw's own vertex programs - have none;'s own
             * finding). Through 0.0.443 this left `in_vptr_known` 0 unconditionally, which n48_cp_build_consumer
             * (gfx_cp_build.h) reads as `over` for the WHOLE segment - a table draw with one of these four vertex
             * programs could never be admitted, however clean the rest of the frame. Fall back to the SAME proven
             * read-set row (xlat12_readset.h) d_readset_stage already trusts for the non-table path, under the
             * IDENTICAL admission rule: `proof_depth1_data_only == 1` and, only if the row declares an inline
             * image, `proof_images_inline == 1` too. This is not a weaker proof than the ABI-row path above - it is
             * a DIFFERENT, independently-generated proof of the same fact (every load is a depth-1, data-only read
             * from a proven base; any image op is provably inline). `cp->vs_readset1` is set unconditionally at
             * profile time (xlat12_ib_profile_stage/_for, D4-PRIME.md item 2).
             * 0.0.446 ( fix (7)) — GATED BEHIND SWITCH 40. Through 0.0.445 this fallback ran whatever
             * switch 40 said, so it widened the dependency judgment for I/G/V/attr table draws with 40 OFF - a D4'
             * proof admitted on a boot that never turned D4' on. `ex->flags & XLAT12_EXTRA_READSET` is how this
             * library sees switch 40: the kext sets that flag exactly when its per-pass D4' latch is on
             * (gXpD4Frame.d4, switch 40 with 28), and never otherwise. 40 OFF is 0.0.443 again for these draws
             * (`in_vptr_known` stays 0, the consumer reads `over`, the draw is refused); 40 ON keeps 0.0.444's
             * fallback unchanged. `ex` is non-null here: this function runs only under XLAT12_EXTRA_TABLE_DESC. */
            const xlat12_readset_row *rrow = &kXlat12Readset[cp->vs_readset1 - 1u];
            const uint32_t rHasImage = (rrow->inl_tex != 0xffu || rrow->desc_table != 0u) ? 1u : 0u;
            if (rrow->proof_depth1_data_only == 1u && (!rHasImage || rrow->proof_images_inline == 1u)) {
                ds->in_vptr_known = 1u;
                /* build 0.0.470: the same no-silent-truncation rule for a read-set row (tools/gfx-readset.py
                 * already refuses to emit one over XLAT12_READSET_PTR_MAX; this makes the kext side agree). */
                if (rrow->nptr > XLAT12_READSET_PTR_MAX || rrow->nptr > XLAT12_ABI_PTR_MAX) ds->in_over = 1u;
                for (uint32_t q = 0; q < rrow->nptr && q < XLAT12_READSET_PTR_MAX && q < XLAT12_ABI_PTR_MAX; q++) {
                    const uint32_t s0 = rrow->slot[q];
                    if ((uint32_t)s0 + 1u >= D_VS_UDN) { ds->in_over = 1u; continue; }
                    /* build 0.0.455 item 1 (switch 52, 's known-slot rule): the SAME fallback as
                     * the ABI-pointer branch above - a slot written earlier in this translation is known when the
                     * carry still holds exactly that write. OFF (or with no carry), byte-identical to 0.0.454. */
                    const int k0 = ((p->vsud_seen >> s0) & 1u) &&
                                   (p->vsud_pos[s0] >= region_from || d_vs_slot_known(ex, p->vsud_seen, p->vsud_pos, out, s0));
                    const int k1 = ((p->vsud_seen >> (s0 + 1u)) & 1u) &&
                                   (p->vsud_pos[s0 + 1u] >= region_from || d_vs_slot_known(ex, p->vsud_seen, p->vsud_pos, out, s0 + 1u));
                    if (!k0 || !k1) { ds->in_ptr_inherit++; continue; }
                    if (p->vsud_pos[s0] < region_from || p->vsud_pos[s0 + 1u] < region_from) ds->vs_known_n++;
                    ds->in_vptr[ds->in_nvptr++] = (uint64_t)out[p->vsud_pos[s0]] | ((uint64_t)out[p->vsud_pos[s0 + 1u]] << 32);
                }
            }
            /* An unadmitted (or absent) read-set row leaves `in_vptr_known` 0, exactly 0.0.443's decline. */
        }
    }
    /* build 0.0.470: g[3][8] (a class-10 row places three T#). */
    uint32_t h0[2], h1[2], rec[8], g[3][8], sr[4], sg[2][4], lin = 0, dropped = 0, nllc = 0, nit = 0;
    uint32_t sIdx[2] = { 0u, 0u };   /* class-11 only: each entry's own (mask-checked) sampler index, read below */
    if (!d_tbl_read(ex, tva + XLAT12_DESC_TABLE_IMG_OFF, 2u, h0, &code) || !d_tbl_read(ex, tva + XLAT12_DESC_TABLE_SAMP_OFF, 2u, h1, &code))
        return d_tbl_fail(ds, draw_at, code);
    const uint64_t ibase = (uint64_t)h0[0] | ((uint64_t)h0[1] << 32), sbase = (uint64_t)h1[0] | ((uint64_t)h1[1] << 32);
    /* build 0.0.447 (S5-COVERAGE-PART2.md Q1) — the class-11 pointer's OWN entries, read here (beside the two
     * heap bases, BEFORE the image loop) for the SAME reason 0.0.394 moved the direct-SGPR sampler's address here:
     * a draw refused at XLAT12_TDESC_PROVENANCE inside the image loop below must still export in_samp_va, not leave
     * it stale at 0. Entry i (0-based) sits at samptbl_va + 8*i (S5-COVERAGE-PART2.md Q1: "+0x1c ... null" /
     * "+0x2c ... 0x8"), is READ TWICE like every other class-19 record (d_tbl_read), and is refused on bit 31 -
     * the SAME generic override rule the direct-SGPR path checks above, applied per entry instead of once. */
    uint64_t samptbl_va = 0ull;
    if (class11) {
        samptbl_va = (uint64_t)out[p->ud_pos[a->samptbl]] | ((uint64_t)out[p->ud_pos[a->samptbl + 1u]] << 32);
        for (uint32_t i = 0; i < a->nsamp && i < 2u; i++) {
            const uint32_t st = xlat12_class11_entry_read(ex, samptbl_va, i, &sIdx[i]);
            if (st) return d_tbl_fail(ds, draw_at, st);
        }
    }
    /* 0.0.390; 0.0.394: the S# is set HERE, beside the other two, not after the image loop.
     * measured the mask: a draw refused at XLAT12_TDESC_PROVENANCE returned from the loop below BEFORE the old assignment,
     * so in_samp_va stayed 0 and gfx_cp_build.h's `fixed[3]` read `over` from it - the rule answered `list-overflow` on
     * every provenance refusal instead of reaching `R1-tiled-unproven`. All three fixed heap pages are now named the moment
     * the table and both heaps are known, so the consumer enumerates with all three whatever rung refuses next. The build
     * of `sbase + d_tbl_off(sv, 4u)` is unchanged and is still what the S# read a few lines below uses.
     * build 0.0.447: for class-11, `in_samp_va` names entry 0's own resolved heap address, the same address
     * texture 0's S# resolves to below - a DIFFERENT (documented) choice from the direct-SGPR case for nsamp > 1,
     * since xlat12_draw_stats carries one in_samp_va field; unreached today (no shipped row sets samptbl). */
    ds->in_tbl_va = tva; ds->in_img_va = ibase;
    ds->in_samp_va = sbase + (uint64_t)d_tbl_off(class11 ? sIdx[0] : sv, 4u);
    /* build 0.0.470 (NO-SAMPLER-CLASS10.md section 1, risk R6 - the field is OVERLOADED for this shape): a no-sampler
     * program reads NO S#, so there is no sampler address to name; the TABLE's own VA stands in. It keeps gfx_cp_build.h's
     * `fixed[3]` from ever reading 0 (which is `over`), and names no page that is not already named (in_tbl_va's), which the
     * consumer's merge accepts. sbase (table+0x10, still read above: the same record, the same refusals) is not used. */
    if (nosamp) ds->in_samp_va = tva;
    if (a->ntex > XLAT12_DRAW_IN_MAX) ds->in_over = 1u;
    /* build 0.0.454 item 1 (switch 48): APPLE'S image index per texture. Fresh (and every draw without the
     * flag): the slot's own output dword, exactly the value read here before. A reusing draw whose texture slot still
     * holds the shadow's redirect reads the shadow record's own Apple index instead - the SAME record is then read,
     * translated, exported and sent through the provenance ask below as a fresh placement would. */
    uint32_t aidx[3] = { 0u, 0u, 0u };   /* build 0.0.470: 3 (class 10) */
    /* build 0.0.470 (NO-SAMPLER-CLASS10.md section 2): a CLASS-10 row's image indices are Apple's entry-table dwords,
     * one at textbl_va + tent[i] each, read TWICE (xlat12_class10_entry_read) - read here, AFTER the three fixed pages are
     * exported above, so a refused entry read still names them. Nothing of the table is written yet. */
    uint64_t textbl_va = 0ull;
    if (class10) {
        textbl_va = (uint64_t)out[p->ud_pos[a->textbl1 - 1u]] | ((uint64_t)out[p->ud_pos[a->textbl1]] << 32);
        for (uint32_t i = 0; i < a->ntex && i < 3u; i++) {
            const uint32_t st = xlat12_class10_entry_read(ex, textbl_va, a->tent[i], &aidx[i]);
            if (st) return d_tbl_fail(ds, draw_at, st);
        }
    }
    for (uint32_t i = 0; !class10 && i < a->ntex && i < 3u; i++) {
        const uint32_t k = a->tex[i];
        if (reuse && d_sh_holds(tb, p, k)) {
            const uint32_t r = out[p->ud_pos[k]];
            if (r >= tb->sh.tn) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_UNSTABLE);
            aidx[i] = tb->sh.tidx[r];
        } else aidx[i] = out[p->ud_pos[k]];
    }
    for (uint32_t i = 0; i < a->ntex; i++) {
        if (!d_tbl_read(ex, ibase + d_tbl_off(aidx[i], 5u), 8u, rec, &code)) return d_tbl_fail(ds, draw_at, code);
        /* build 0.0.512 Part B: the read-only T# observer (xlat12_ib.h tex_note); NULL is today's path */
        if (ex->tex_note) ex->tex_note(ex->desc_ctx, ((uint64_t)a->ndw << 32) | a->fnv, (draw_at & 0xFFFFFFu) | (i << 24), rec,
                                       ((uint64_t)(rec[1] & 0xFFu) << 40) | ((uint64_t)rec[0] << 8));
        /* build 0.0.531 item 4b: the same observer with Apple's heap index (xlat12_ib.h tex_note_ix); NULL is today's path */
        if (ex->tex_note_ix) ex->tex_note_ix(ex->desc_ctx, ((uint64_t)a->ndw << 32) | a->fnv, (draw_at & 0xFFFFFFu) | (i << 24),
                                             aidx[i], rec);
        // build 0.0.488 (switch 60): the T# step with the flags, so XLAT12_EXTRA_DCC_STRIP can strip a DCC record
        // (dropped bit 2). OFF, xlat12_table_img_desc_ex(.., flags) is xlat12_table_img_desc: the strip is not reached.
        const uint32_t st = xlat12_table_img_desc_ex(rec, g[i], &dropped, ex->flags);
        if (st) {
            if ((ex->flags & XLAT12_EXTRA_DCC_STRIP) && xlat12_desc_has_dcc(rec)) ds->dcc_refused++;
            return d_tbl_fail(ds, draw_at, st);
        }
        nllc += dropped & 1u; nit += (dropped >> 1) & 1u;
        const uint32_t dcc = (dropped >> 2) & 1u;         /* build 0.0.488: a stripped DCC record */
        const uint32_t mode = (g[i][3] >> 20) & 0x1Fu;   /* gfx12 SQ_IMG_RSRC_WORD3 SW_MODE [24:20] */
        const uint64_t sva = ((uint64_t)(rec[1] & 0xFFu) << 40) | ((uint64_t)rec[0] << 8);
        // build 0.0.451 item 2 (S4): this T#'s OWN element size, from ITS gfx10 FORMAT field (rec[1] [28:20],
        // the SAME bits xlat12_img_desc_g10_to_g12 reads), through the translator's format table.
        const uint32_t elemBytes = xlat12_format_elem_bytes((rec[1] >> 20) & 0x1FFu);
        /* build 0.0.486 (switch 59): the T#-aware ask when the caller wired it (else exactly the ask as before). A yes
         * with a clamp sets MAX_MIP / LAST_LEVEL to 0 in g[i] - OUR translated copy, never `rec` - HERE, before the export,
         * the placement and the switch-48 shadow compare below, so a reusing draw compares the clamped record it placed.
         * build 0.0.488: a stripped record asks desc_dcc_ok ONLY (never desc_tiled_ok NOR desc_tiled_okt, both of which
         * a residency copy can answer), whatever its mode; NULL refuses; `clamp` stays 0 for it. Every other record asks
         * exactly what it always did. MERGE 0.0.489: the stripped-record branch is tested FIRST, so 0.0.486's ask never sees
         * a stripped record, and a record that is not stripped takes 0.0.486's path unchanged. */
        uint32_t clamp = 0u;
        int proven = dcc ? (ex->desc_dcc_ok ? (ex->desc_dcc_ok(ex->desc_ctx, sva, mode, elemBytes) == 1) : 0)
                         : ex->desc_tiled_okt ? (ex->desc_tiled_okt(ex->desc_ctx, sva, mode, elemBytes, rec, &clamp) == 1)
                         : ex->desc_tiled_ok ? (ex->desc_tiled_ok(ex->desc_ctx, sva, mode, elemBytes) == 1) : 0;
        if (proven && mode && clamp == 1u) xlat12_tdesc_clamp_mip0(g[i]);
        /* build 0.0.554 (ADMIT-STALE-112.md section 3): THE STALE-ADMIT, between the ask and the export. Only a TILED
         * record that is NOT stripped and that every ask just refused is offered to ex->desc_stale_ok (NULL: never); a stripped record is
         * never offered (counted in stale_dcc). A yes makes the input PROVEN from here on - what the export and the refusal test below
         * read - and marks it in in_admit; the callback's clamp request clamps OUR translated copy exactly as desc_tiled_okt's does. Every
         * later rung (the other textures, the S#, the placement, the dependency gate, the copy guard) still runs. */
        if (!proven && mode && ex->desc_stale_ok) {
            if (dcc) ds->stale_dcc++;
            else {
                const uint32_t r = d_stale_admit(ex, a, ds, (draw_at & 0xFFFFFFu) | (i << 24), rec, mode);
                if (r) { proven = 1; ds->in_admit |= 1u << i; if (r == 2u) xlat12_tdesc_clamp_mip0(g[i]); }
            }
        }
        /* 0.0.390 ( part 5 (i)): EXPORT THE INPUT, whatever the rungs below then do with it. Recorded BEFORE the
         * provenance refusal, so a refused draw's list is the list it actually gathered up to that point - which is what
         * the rule needs in order to say WHICH input was unproven rather than only that one was. */
        if (i < XLAT12_DRAW_IN_MAX) {
            ds->in_va[i] = sva; ds->in_mode[i] = mode; ds->in_proven[i] = proven ? 1u : 0u;
            ds->in_idx[i] = aidx[i];   /* build 0.0.553: the index whose record gave sva; export only */
            if (ds->in_n <= i) ds->in_n = i + 1u;
        }
        if (dcc) { ds->dcc_stripped++; if (!proven) ds->dcc_unproven++; }   /* build 0.0.488 */
        if ((mode || dcc) && !proven) {   /* build 0.0.488: `|| dcc` - a stripped record is never admitted unproven (0.0.554: `proven` includes an admission) */
            ds->prov_va = sva; ds->prov_mode = mode; ds->prov_path = 2u;          /*: name the surface */
            /* build 0.0.512: the not-last case's probe (XLAT12_DE_CLASS_GLASS only; nothing else reaches it) */
            if (ex->flags & XLAT12_EXTRA_DRAW_ELIDE) d_de_nl_note(ex, a, ibase, aidx, i, ds);
            return d_tbl_fail(ds, draw_at, XLAT12_TDESC_PROVENANCE);
        }
        if (!mode && !proven) lin++;
    }
    /* 0.0.394: in_samp_va was already set above, beside in_tbl_va/in_img_va, so a provenance refusal enumerates
     * all three fixed pages. This is still the S# this draw actually reads and the value is identical.
     * build 0.0.447 (S5-COVERAGE-PART2.md Q1, "translate each S#"): the direct-SGPR shape still reads/translates
     * exactly ONE S# (nsampEff 1, unchanged loop trip count and unchanged addresses - OFF-identity for every
     * existing row); the class-11 shape reads/translates ONE S# per entry already validated above (sIdx[]). */
    /* build 0.0.470: d_tbl_nsamp_eff - class 11's per-entry count as before, 1 for direct and class-10 rows (as
     * before for direct), and 0 for a no-sampler row: it reads and translates NO S#. */
    const uint32_t nsampEff = d_tbl_nsamp_eff(a);
    for (uint32_t i = 0; i < nsampEff; i++) {
        const uint32_t idx = class11 ? sIdx[i] : sv;
        if (!d_tbl_read(ex, sbase + d_tbl_off(idx, 4u), 4u, sr, &code)) return d_tbl_fail(ds, draw_at, code);
        const uint32_t st = xlat12_samp_desc_g10_to_g12(sr, sg[i]);
        if (st) return d_tbl_fail(ds, draw_at, 0x110u | st);
    }
    /* build 0.0.454 item 1 (switch 48): A REUSING DRAW PLACES NOTHING NEW. Everything above - the slot rungs,
     * the exports, the reads, the translations and the provenance ask for EVERY T# this draw reads - ran exactly as
     * for a fresh placement. Here: a record the shadow still holds must translate to the bytes it placed (else
     * UNSTABLE); a texture / sampler written in THIS region reuses an identical record already in the shadow or is
     * appended to its spare space (none left: NO_ROOM), and its in-region index is rewritten to that record - and
     * recorded as a redirect (patched/ppos) exactly as a fresh placement's indices are, so the REDIRECTED rung
     * protects every later draw from it. Checked in full before anything is written. */
    if (reuse) {
        /* build 0.0.480: under XLAT12_EXTRA_UNIT the shadow is a DEFERRED block (sh.A is its pending index) whose
         * records live in the caller's storage until the unit is placed; in place it is out[sh.A..], as always. */
        uint32_t *const SB = (ex->flags & XLAT12_EXTRA_UNIT) ? &ex->unit->dw[ex->unit->pend[tb->sh.A].off] : &out[tb->sh.A];
        const uint32_t T0 = 8u, S0 = 8u + 8u * tb->sh.tcap;
        uint32_t rr[2] = { 0u, 0u }, held = 0, nt = tb->sh.tn, nsn = tb->sh.sn, q = 0;
        for (uint32_t i = 0; i < a->ntex && i < 2u; i++) {
            const uint32_t k = a->tex[i];
            uint32_t r = 0xFFFFFFFFu;
            if (d_sh_holds(tb, p, k)) {
                r = out[p->ud_pos[k]];                                    /* < tn: checked where aidx was read */
                for (uint32_t w = 0; w < 8u; w++) if (SB[T0 + 8u * r + w] != g[i][w]) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_UNSTABLE);
                held |= 1u << i;
            } else {
                for (uint32_t z = 0; z < tb->sh.tn && r == 0xFFFFFFFFu; z++) {
                    int same = tb->sh.tidx[z] == aidx[i];
                    for (uint32_t w = 0; w < 8u && same; w++) same = SB[T0 + 8u * z + w] == g[i][w];
                    if (same) r = z;
                }
                if (r == 0xFFFFFFFFu && i == 1u && rr[0] >= tb->sh.tn && aidx[1] == aidx[0]) {   /* appended just above */
                    int same = 1;
                    for (uint32_t w = 0; w < 8u; w++) same = same && g[1][w] == g[0][w];
                    if (same) r = rr[0];
                }
                if (r == 0xFFFFFFFFu) {
                    if (nt >= tb->sh.tcap || nt >= D_SH_TMAX) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_NO_ROOM);
                    r = nt++;
                }
            }
            rr[i] = r;
        }
        if (d_sh_holds(tb, p, a->samp)) {
            q = out[p->ud_pos[a->samp]];                                  /* < sn: checked where sv was read */
            for (uint32_t w = 0; w < 4u; w++) if (SB[S0 + 4u * q + w] != sg[0][w]) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_UNSTABLE);
            held |= 4u;
        } else {
            q = 0xFFFFFFFFu;
            for (uint32_t z = 0; z < tb->sh.sn && q == 0xFFFFFFFFu; z++) {
                int same = tb->sh.sidx[z] == sv;
                for (uint32_t w = 0; w < 4u && same; w++) same = SB[S0 + 4u * z + w] == sg[0][w];
                if (same) q = z;
            }
            if (q == 0xFFFFFFFFu) {
                if (nsn >= tb->sh.scap || nsn >= D_SH_SMAX) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_NO_ROOM);
                q = nsn++;
            }
        }
        /* checked: write the appended records, then rewrite and record the in-region indices */
        for (uint32_t i = 0; i < a->ntex && i < 2u; i++) {
            if ((held >> i) & 1u) continue;
            const uint32_t k = a->tex[i], r = rr[i];
            if (r >= tb->sh.tn) { for (uint32_t w = 0; w < 8u; w++) SB[T0 + 8u * r + w] = g[i][w]; tb->sh.tidx[r] = aidx[i]; }
            out[p->ud_pos[k]] = r;
            tb->patched |= 1u << k; tb->ppos[k] = p->ud_pos[k]; tb->sh.mask |= 1u << k;
        }
        if (!(held & 4u)) {
            const uint32_t k = a->samp;
            if (q >= tb->sh.sn) { for (uint32_t w = 0; w < 4u; w++) SB[S0 + 4u * q + w] = sg[0][w]; tb->sh.sidx[q] = sv; }
            out[p->ud_pos[k]] = q;
            tb->patched |= 1u << k; tb->ppos[k] = p->ud_pos[k]; tb->sh.mask |= 1u << k;
        }
        ds->table_appended += (nt - tb->sh.tn) + (nsn - tb->sh.sn);
        tb->sh.tn = (uint8_t)nt; tb->sh.sn = (uint8_t)nsn;
        if (ex->flags & XLAT12_EXTRA_UNIT) { ex->unit->pend[tb->sh.A].tn = nt; ex->unit->pend[tb->sh.A].sn = nsn; }   /* build 0.0.480 */
        ds->table_draws++; ds->table_img += a->ntex; ds->table_samp += 1u; ds->table_llc += nllc; ds->table_iter256 += nit;
        ds->table_lin_unproven += lin; ds->table_reused++;
        ds->err_reg = 0; ds->err_in_dword = 0; ds->err_op = 0xFFFFFFFFu;
        return 0;
    }
    /* place: one pad run becomes PACKET3(NOP) whose body carries [table 8][T# 8 x ntex][S# 4 x nsampEff], 32-byte
     * aligned - and, for class-11 ONLY, a further [entries {k,0} x nsamp] (S5-COVERAGE-PART2.md Q1/Q4 step 5's own
     * placement list). With XLAT12_EXTRA_DESC_INV the translation's FIRST placement starts its run with the 8-dword
     * cache invalidate, then the NOP. `need`'s extra term is 0 for every existing (non-class-11) row: OFF-identity
     * holds exactly as before this build task. */
    /* build 0.0.453 item 5: skip ONLY when the flag asks AND this translation's own head-check (computed once,
     * at the top of xlat12_ib_translate_draw_ex) confirmed Apple's own segment-head ACQUIRE_MEM already covers
     * every cache XLAT12_DESC_INV_GCR does - never merely because the flag is set. */
    const uint32_t inv = ((ex->flags & XLAT12_EXTRA_DESC_INV) && !tb->inv_done &&
                          !((ex->flags & XLAT12_EXTRA_DESC_INV_APPLE_HEAD) && tb->head_inv_ok)) ? XLAT12_DESC_INV_DWORDS : 0u;
    /* build 0.0.470: d_tbl_need - byte-identical to the expression it replaces for every earlier row (the class-10
     * entry-region term is 0 unless textbl1 is set, the S# term 0 only for a no-sampler row). */
    const uint32_t need = d_tbl_need(a);
    /* build 0.0.454 item 2 (switch 48; xlat12_ib.h XLAT12_EXTRA_TABLE_REUSE (a) for the rule and its sources):
     * 16-byte alignment with the flag, 32 without it (byte-identical OFF). */
    const int reuseFlag = (ex->flags & XLAT12_EXTRA_TABLE_REUSE) != 0u;
    const uint64_t alignMask = reuseFlag ? 15ull : 31ull;
    /* build 0.0.480 (P3, xlat12_ib.h XLAT12_EXTRA_UNIT): a unit DEFERS the placement. The records are built below
     * exactly as today, into the caller's pending storage instead of a pad run (`B`), and every VA-dependent word
     * (the two heap bases, the entry pointers, the table pointer redirect) is written 0 here and rewritten by
     * d_unit_finish once the block has a place. `A` is then the block's pending index, which is what sh.A names. */
    xlat12_unit *const U = d_unit_of(ex);
    uint32_t r = 0, A = 0, L = 0, *B;
    /* build 0.0.454 item 1 (switch 48): a direct-sampler row's T# and S# arrays grow into the run's spare
     * dwords (T# first, up to D_SH_TMAX, then S#, up to D_SH_SMAX), so a later draw can reuse this shadow. `need`
     * above is still the minimum, so a placement fits exactly when it did before. Without the flag, and for a
     * class-11 row, tcap = ntex and scap = 1: the layout the previous line of code always built. */
    /* build 0.0.470: the two new shapes never grow a reusable shadow either: tcap = ntex, scap = nsampEff. */
    uint32_t tcap = a->ntex, scap = (class10 || nosamp) ? nsampEff : 1u;
    if (U) {
        /* the pending list is capped, and one more placement REFUSES - it is never truncated or overwritten; an
         * invalidate still owed here would be one the unit never placed (d_unit_inv places it first): refuse too */
        A = U->npend;
        B = inv ? 0 : d_unit_pend(U, a, p, reuseFlag && !class11 && !class10 && !nosamp, nsampEff, need, (uint32_t)alignMask,
                                   draw_at, &tcap, &scap);
        if (!B) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_TOO_MANY);
    } else {
        for (; r < tb->nrun; r++) {
            const uint32_t p0 = tb->run_at[r], L0 = tb->run_len[r];
            if (L0 < inv + 2u || L0 - inv - 2u > 0x3FFFu) continue;
            A = p0 + inv + 1u;
            while ((ex->ib_va + 4ull * A) & alignMask) A++;
            if (A + need <= p0 + L0) break;
        }
        if (r == tb->nrun) return d_tbl_fail(ds, draw_at, XLAT12_TDESC_NO_ROOM);
        const uint32_t p0 = tb->run_at[r];
        L = tb->run_len[r];
        if (reuseFlag && !class11 && !class10 && !nosamp) {
            const uint32_t spare = p0 + L - A - need;
            const uint32_t tx = spare / 8u < D_SH_TMAX - a->ntex ? spare / 8u : D_SH_TMAX - a->ntex;
            const uint32_t sx = (spare - 8u * tx) / 4u < D_SH_SMAX - 1u ? (spare - 8u * tx) / 4u : D_SH_SMAX - 1u;
            tcap = a->ntex + tx; scap = 1u + sx;
        }
        for (uint32_t k = 0; k < inv; k++) out[p0 + k] = kDescInv[k];
        out[p0 + inv] = D_TBL_NOP_HDR | ((L - inv - 2u) << 16);
        for (uint32_t k = p0 + inv + 1u; k < p0 + L; k++) out[k] = 0u;
        if (inv) { tb->inv_done = 1u; ds->table_inv++; }
        B = &out[A];
    }
    const uint64_t va = U ? 0ull : ex->ib_va + 4ull * A, iva = va + 32ull, sva2 = iva + 32ull * tcap;
    B[0] = (uint32_t)iva;  B[1] = (uint32_t)(iva >> 32);
    /* build 0.0.470: a no-sampler row places no S#, so the shadow table's +0x10 stays 0 (the program never loads it). */
    if (nsampEff) { B[4] = (uint32_t)sva2; B[5] = (uint32_t)(sva2 >> 32); }
    for (uint32_t i = 0; i < a->ntex; i++) for (uint32_t k = 0; k < 8u; k++) B[8u + 8u * i + k] = g[i][k];
    for (uint32_t i = 0; i < nsampEff; i++) for (uint32_t k = 0; k < 4u; k++) B[8u + 8u * tcap + 4u * i + k] = sg[i][k];
    /* class-11 ONLY: the redirected pointer table, right after the S# records - entry k = {k, 0}, so the SAME
     * sext32(idx<<4) arithmetic the program already runs against sbase (sva2 above) lands on translated S# k. */
    uint64_t entva = 0ull;
    if (class11) {
        const uint32_t entOff = 8u + 8u * a->ntex + 4u * nsampEff;
        for (uint32_t k = 0; k < a->nsamp; k++) { B[entOff + 2u * k] = k; B[entOff + 2u * k + 1u] = 0u; }
        entva = va + 4ull * entOff;
    }
    /* build 0.0.470 (NO-SAMPLER-CLASS10.md section 2) — class-10 ONLY: the redirected texture-entry table, right after
     * the S#. Apple's LAYOUT, our VALUES: entry i sits at the SAME byte offset tent[i] the program loads it from, and is
     * {i, 0} - so the program's own sext32(entry << 5) against the shadow's image heap (iva) lands on translated T# i.
     * Every other dword of the region is the NOP body's zero fill (written above), inside d_tbl_need's tent_max/4 + 2. */
    uint64_t tentva = 0ull;
    if (class10) {
        const uint32_t tentOff = 8u + 8u * a->ntex + 4u * nsampEff;
        for (uint32_t i = 0; i < a->ntex && i < 3u; i++) { B[tentOff + a->tent[i] / 4u] = i; B[tentOff + a->tent[i] / 4u + 1u] = 0u; }
        tentva = va + 4ull * tentOff;
    }
    if (!U) tb->run_len[r] = 0u;   /* used */
    /* redirect: the table pointer to the shadow, each image index to its record, and EITHER the direct sampler
     * index to 0 (unchanged) OR, class-11 only, the class-11 pointer to the redirected entries table above. */
    /* build 0.0.470: a class-10 row redirects its textbl pair (to the entry table above) in place of texture index
     * slots it does not have; a no-sampler row redirects NO sampler slot (it read none). */
    out[p->ud_pos[a->table]] = (uint32_t)va; out[p->ud_pos[a->table + 1u]] = (uint32_t)(va >> 32);
    if (class10) { out[p->ud_pos[a->textbl1 - 1u]] = (uint32_t)tentva; out[p->ud_pos[a->textbl1]] = (uint32_t)(tentva >> 32); }
    else for (uint32_t i = 0; i < a->ntex; i++) out[p->ud_pos[a->tex[i]]] = i;
    if (class11) { out[p->ud_pos[a->samptbl]] = (uint32_t)entva; out[p->ud_pos[a->samptbl + 1u]] = (uint32_t)(entva >> 32); }
    else if (!nosamp) { out[p->ud_pos[a->samp]] = 0u; }
    for (uint32_t i = 0; i < ns; i++) { tb->patched |= 1u << sl[i]; tb->ppos[sl[i]] = p->ud_pos[sl[i]]; }
    /* build 0.0.454 item 1 (switch 48): this placement becomes the translation's reusable shadow (a class-11
     * placement ends the previous one: its redirects are not a direct-sampler shadow's). Its `mask` is exactly the
     * slots just redirected, so d_sh_holds never answers for another placement's redirect. Apple's values are the
     * ones read above, before the redirect. Nothing here runs without the flag. */
    if (reuseFlag) {
        /* build 0.0.470 (NO-SAMPLER-CLASS10.md section 6, the design's B13): the two new shapes end the previous
         * shadow exactly as class 11 does - their redirects of the table pair are not a direct-sampler shadow's. */
        if (class11 || class10 || nosamp) tb->sh.valid = 0u;
        else {
            tb->sh.tva = tva; tb->sh.A = A; tb->sh.mask = 0u;
            for (uint32_t i = 0; i < ns; i++) tb->sh.mask |= 1u << sl[i];
            for (uint32_t i = 0; i < a->ntex && i < 2u; i++) tb->sh.tidx[i] = aidx[i];
            tb->sh.sidx[0] = sv;
            tb->sh.tn = (uint8_t)a->ntex; tb->sh.tcap = (uint8_t)tcap; tb->sh.sn = 1u; tb->sh.scap = (uint8_t)scap;
            tb->sh.table = (uint8_t)a->table; tb->sh.samp = (uint8_t)a->samp; tb->sh.valid = 1u;
        }
    }
    ds->table_draws++; ds->table_img += a->ntex; ds->table_samp += nsampEff; ds->table_llc += nllc; ds->table_iter256 += nit;
    ds->table_lin_unproven += lin; ds->table_dwords += L;   /* build 0.0.480: L 0 for a unit - counted when placed */
    ds->err_reg = 0; ds->err_in_dword = 0; ds->err_op = 0xFFFFFFFFu;
    return 0;
}

static uint64_t d_pair_va(uint32_t lo, uint32_t hi) { return ((uint64_t)(hi & 0xFFu) << 40) | ((uint64_t)lo << 8); }

/* Field-by-field copy of xlat12_draw_profile, in place of a struct assignment: a plain `*dst = *src` on this struct
 * (144 bytes) is lowered by the backend to a call to memcpy(), which the kext build has nothing to link against -
 * see kextcheck's undefined-symbol proof. Named field copies (and small, fixed-trip-count array loops that get fully
 * unrolled at -O2) compile to direct loads/stores instead, exactly like the explicit per-word zero loops already used
 * for DPair/DTable/xlat12_draw_stats elsewhere in this file. */
_Static_assert(sizeof(xlat12_draw_profile) == 160u,
               "xlat12_draw_profile changed size: update d_profile_copy so it still copies every field");
/* D4-PRIME-FIXES.md item 3(a),  — THE READ-SET PROOF CONTRACT'S OWN VERSION. This file's read-set
 * admission rule (`d_readset_stage`'s `pd1 && (!hasImage || pii)`) is written against PROOF VERSION 2 (a STORE no
 * longer zeroes proof_depth1_data_only by itself - it disqualifies only under tools/gfx-readset.py's own rules, and
 * an image op no longer zeroes it either - see xlat12_readset.h's own banner). A generator regression back to
 * version 1's semantics must fail this build loudly rather than silently admitting programs this rule was never
 * proved against. */
_Static_assert(XLAT12_READSET_PROOF_VERSION == 2u,
               "xlat12_readset.h's proof version changed: re-derive d_readset_stage's admission rule against it");
/* build 0.0.504: XLAT12_READSET_PTR_MAX 4 -> 5 (ws_J_VfxXghb reads five user-data pointers). The
 * table-path vertex fallback (d_table_desc's `rrow` loop) copies a read-set row's pointers into in_vptr[], which holds
 * XLAT12_ABI_PTR_MAX: a read-set cap above that could only ever set in_over there. Pin that every row a read-set row
 * can carry also fits the table path, and that the cap is exactly what the generator emitted (tools/gfx-readset.py). */
_Static_assert(XLAT12_READSET_PTR_MAX == 5u && XLAT12_READSET_PTR_MAX <= XLAT12_ABI_PTR_MAX,
               "xlat12_readset.h's pointer cap changed: re-check d_readset_stage and the table-path rrow loop");
static void d_profile_copy(xlat12_draw_profile *dst, const xlat12_draw_profile *src)
{
    dst->vs_rsrc1_gs = src->vs_rsrc1_gs; dst->vs_rsrc2_gs = src->vs_rsrc2_gs; dst->vs_stages_en = src->vs_stages_en;
    dst->ps_rsrc1 = src->ps_rsrc1; dst->ps_rsrc2 = src->ps_rsrc2;
    dst->ps_input_ena = src->ps_input_ena; dst->ps_input_addr = src->ps_input_addr;
    dst->ge_cntl = src->ge_cntl; dst->ge_max_output = src->ge_max_output;
    dst->rsrc4_gs = src->rsrc4_gs; dst->rsrc4_ps = src->rsrc4_ps; dst->gs_out_config_ps = src->gs_out_config_ps;
    dst->binner_cntl0 = src->binner_cntl0; dst->ngg_subgrp_cntl = src->ngg_subgrp_cntl;
    dst->gs_max_vert_out = src->gs_max_vert_out; dst->gs_instance_cnt = src->gs_instance_cnt;
    dst->gs_out_prim_type = src->gs_out_prim_type; dst->spi_shader_idx_format = src->spi_shader_idx_format;
    for (uint32_t k = 0; k < 4u; k++) dst->vs_isa_head[k] = src->vs_isa_head[k];
    for (uint32_t k = 0; k < 4u; k++) dst->ps_isa_head[k] = src->ps_isa_head[k];
    for (uint32_t k = 0; k < 4u; k++) dst->vs_isa_head_rec[k] = src->vs_isa_head_rec[k];
    dst->vs_pgm_va = src->vs_pgm_va;
    dst->vs_drops_params = src->vs_drops_params;
    dst->ps_inline_tex1 = src->ps_inline_tex1; dst->ps_inline_samp1 = src->ps_inline_samp1;
    dst->ps_table_abi1 = src->ps_table_abi1;
    dst->vs_abi_ptr1 = src->vs_abi_ptr1;   /* 0.0.391 */
    dst->ps_id = src->ps_id;               /* 0.0.398: the in-force fragment identity */
    dst->ps_readset1 = src->ps_readset1; dst->vs_readset1 = src->vs_readset1;   /* D4' (D4-PRIME.md item 2) */
}

/* Note a program-address write and, when that stage's address has CHANGED, ask the caller to refresh that stage's fields.
 * Returns 0, or XLAT12_IB_ERR_PAIR when the caller refuses the program. */
static uint32_t d_pair_note(const xlat12_draw_profile *base, const xlat12_draw_extra *ex, xlat12_draw_stats *ds,
                            DPair *p, uint32_t g10, uint32_t val)
{
    uint32_t stage;
    if (!p) return 0u;
    /* BEFORE the resolver gate: SPI_PS_IN_CONTROL is what the interpolation guard reads, and it must be recorded
     * whether or not this caller resolves programs. Last write wins, and only writes seen before the draw count. */
    if (g10 == XLAT12_REG_PS_IN_CONTROL) { p->ps_in_ctl = val; p->ps_in_seen = 1u; }
    if (!ex || !ex->pgm_profile) return 0u;
    if (g10 == 0xb120u) p->vs_lo = val;
    else if (g10 == 0xb124u) p->vs_hi = val;
    else if (g10 == 0xb020u) p->ps_lo = val;
    else if (g10 == 0xb024u) p->ps_hi = val;
    else return 0u;
    stage = (g10 == 0xb120u || g10 == 0xb124u) ? 1u : 0u;
    {
        const uint32_t lo = stage ? p->vs_lo : p->ps_lo, hi = stage ? p->vs_hi : p->ps_hi;
        const uint64_t va = d_pair_va(lo, hi);
        if (!lo) return 0u;                                   /* address not complete yet */
        if (p->have && va == (stage ? p->res_vs : p->res_ps)) return 0u;   /* unchanged */
        if (!p->have) { d_profile_copy(&p->cur, base); p->have = 1; }  /* start from the caller's profile, fill stages over it */
        /* 0.0.311: CLEAR the relocated address before asking. A resolver that answers it for one vertex
         * program and leaves it alone for the next would point the second program's draw at the FIRST one's code - which
         * renders wrong geometry instead of refusing, the failure this translator must never have. Clearing here makes
         * "did not answer" mean "not relocated" rather than "same as last time". */
        /* Both per-program answers are cleared before asking, for the same reason: a resolver that answers for one
         * program and not the next must not leak the first one's answer into it. For vs_drops_params the leak would
         * be in the dangerous direction - a program that DOES export parameters inheriting "drops them" would have
         * its draws served under the interpolation guard instead of refused. */
        if (stage) { p->cur.vs_pgm_va = 0ull; p->cur.vs_drops_params = 0u; p->cur.vs_abi_ptr1 = 0u; p->cur.vs_readset1 = 0u; }
        else { p->cur.ps_inline_tex1 = 0u; p->cur.ps_inline_samp1 = 0u; p->cur.ps_table_abi1 = 0u;
               p->cur.ps_id = XLAT12_PS_ID_NONE; p->cur.ps_readset1 = 0u; }   /* / M4-DESC-TABLE-IMPL / 0.0.398 / D4' (D4-PRIME.md item 2): no leak */
        if (!ex->pgm_profile(ex->pgm_ctx, stage, va, &p->cur)) {
            if (stage) ds->pair_vs_va = va; else ds->pair_ps_va = va;
            return XLAT12_IB_ERR_PAIR;
        }
        /* The same structural rule the segment-wide address is held to (PGM_LO is VA >> 8), applied where a resolver's
         * answer enters: a misaligned or out-of-range relocation is refused, never rounded. */
        if (stage && p->cur.vs_pgm_va &&
            ((p->cur.vs_pgm_va & (XLAT12_RELOC_ALIGN - 1u)) || p->cur.vs_pgm_va >= (1ull << 48))) {
            ds->pair_vs_va = va;
            return XLAT12_IB_ERR_RING;
        }
        if (stage) p->res_vs = va; else p->res_ps = va;
        ds->pairs++;
    }
    return 0u;
}

/* The profile in force for the next register: the resolved one once a pair has been resolved, else the caller's. */
static const xlat12_draw_profile *d_pf(const xlat12_draw_profile *base, const DPair *p)
{
    return (p && p->have) ? &p->cur : base;
}

/* 0.0.409: resolve ONE pre-scanned stage into `cur`, exactly as d_pair_note does (same clears, same
 * structural relocation check), and return 1. 0 = the resolver refused (or the answer is unusable), which makes the
 * whole pre-scan fall back to the base profile. A stage whose LO write is absent or zero never reaches here. */
static int d_pair_pre_stage(const xlat12_draw_extra *ex, xlat12_draw_profile *cur, uint32_t stage, uint32_t lo, uint32_t hi)
{
    const uint64_t va = d_pair_va(lo, hi);
    if (stage) { cur->vs_pgm_va = 0ull; cur->vs_drops_params = 0u; cur->vs_abi_ptr1 = 0u; cur->vs_readset1 = 0u; }
    else { cur->ps_inline_tex1 = 0u; cur->ps_inline_samp1 = 0u; cur->ps_table_abi1 = 0u;
           cur->ps_id = XLAT12_PS_ID_NONE; cur->ps_readset1 = 0u; }   /* same no-leak clears as d_pair_note */
    if (!ex->pgm_profile(ex->pgm_ctx, stage, va, cur)) return 0;
    if (stage && cur->vs_pgm_va &&
        ((cur->vs_pgm_va & (XLAT12_RELOC_ALIGN - 1u)) || cur->vs_pgm_va >= (1ull << 48)))
        return 0;                               /* the same structural rule d_pair_note applies to a relocation */
    return 1;
}

/* 0.0.409: PRE-RESOLVE THE REGION'S PROGRAM PAIR, before d_region() synthesises the pair-dependent
 * state. d_synth() runs at VGT_SHADER_STAGES_EN, which a legacy-VS stream writes BEFORE its SPI_SHADER_PGM_LO/HI
 * pair, so through 0.0.408 SPI_SHADER_GS_OUT_CONFIG_PS came from the base (m2tri) profile whatever program the draw
 * actually bound. This walks [from, to) once for the LAST write of the ES/GS pair (gfx10 0xb120/0xb124) and the PS
 * pair (0xb020/0xb024), resolves each stage through the SAME ex->pgm_profile callback d_pair_note uses, and seeds
 * `p` so the walk that follows sees that pair as already resolved (so the resolver is asked once, not twice).
 *
 * TRANSACTIONAL AND FAIL-CLOSED. The two stages are resolved into a scratch profile; if ANY present stage refuses,
 * NOTHING is committed (no res_*, no cur, no lo/hi) and pair_pre_unresolved is counted - the region then translates
 * from the base profile exactly as 0.0.408 did, and the walk's d_pair_note still refuses an unusable program with
 * XLAT12_IB_ERR_PAIR as before. A stage whose LO was never written, or was written zero, keeps the base value and is
 * neither resolved nor counted. NO DWORD IS EMITTED OR CONSUMED: this changes values only, never the output length.
 * Nothing here runs unless XLAT12_EXTRA_PAIR_PRE is set, so OFF is 0.0.408 byte for byte. */
static void d_pair_pre(const xlat12_draw_profile *base, const xlat12_draw_extra *ex, xlat12_draw_stats *ds,
                       const uint32_t *in, uint32_t n, uint32_t from, uint32_t to, DPair *p)
{
    if (!ex || !ex->pgm_profile || !p) return;
    int hv = 0, hp = 0;
    uint32_t vlo = 0, vhi = 0, plo = 0, phi = 0;
    for (uint32_t i = from; i < to; ) {
        const uint32_t h = in[i], l = plen_at(in, i, n);
        if (!l) break;
        const uint32_t op = PO(h);
        if (h != XLAT12_IB_NOP && PT(h) == 3u && is_set(op)) {
            const uint32_t b = d_base(op), off = in[i + 1u] & 0xFFFFu;
            for (uint32_t k = 0; k + 2u < l; k++) {
                const uint32_t g10 = (b + off + k) << 2, val = in[i + 2u + k];
                if (g10 == 0xb120u) { vlo = val; hv = 1; }
                else if (g10 == 0xb124u) { vhi = val; }
                else if (g10 == 0xb020u) { plo = val; hp = 1; }
                else if (g10 == 0xb024u) { phi = val; }
            }
        }
        i += l;
    }
    const int rv = hv && vlo != 0u, rp = hp && plo != 0u;
    const int nv = rv && !(p->have && d_pair_va(vlo, vhi) == p->res_vs);
    const int np = rp && !(p->have && d_pair_va(plo, phi) == p->res_ps);
    if (!nv && !np) return;                     /* nothing new to resolve: base, or this very pair already in force */
    xlat12_draw_profile tmp;
    if (p->have) d_profile_copy(&tmp, &p->cur); else d_profile_copy(&tmp, base);
    if (nv && !d_pair_pre_stage(ex, &tmp, 1u, vlo, vhi)) { ds->pair_pre_unresolved++; return; }
    if (np && !d_pair_pre_stage(ex, &tmp, 0u, plo, phi)) { ds->pair_pre_unresolved++; return; }
    if (nv) { p->res_vs = d_pair_va(vlo, vhi); p->vs_lo = vlo; p->vs_hi = vhi; ds->pair_pre_resolved++; }
    if (np) { p->res_ps = d_pair_va(plo, phi); p->ps_lo = plo; p->ps_hi = phi; ds->pair_pre_resolved++; }
    d_profile_copy(&p->cur, &tmp);              /* field-by-field: a struct assignment would call memcpy in the kext */
    p->have = 1;
}
