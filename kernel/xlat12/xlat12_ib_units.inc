// xlat12_ib_units.inc — part of xlat12_ib.c: continuation units and deferred block packing
/* =================================================================================================================
 * build 0.0.480 — CONTINUATION UNITS (xlat12_ib.h XLAT12_EXTRA_UNIT; an internal design note Q11).
 * Every helper below runs only when d_unit_of() returns non-NULL, i.e. only under the flag; OFF none is reached.
 * They are separate NOINLINE functions so that the unit path adds no locals to translate_draw_ex's own frame (the
 * design's stack budget: translate_draw_ex <= 0x4e8, d_table_desc <= 0x1e8); all their state is the caller's.
 * ================================================================================================================= */
/* The caller's IN fields must describe a unit this translation can walk: 1..XLAT12_UNIT_CONS_MAX constituents, the
 * first at in[0], the rest strictly increasing and inside the stream. Anything else is a caller error (ERR_ARG). */
static int d_unit_args_ok(const xlat12_unit *U, uint32_t n)
{
    if (!U || U->ncons < 1u || U->ncons > XLAT12_UNIT_CONS_MAX || U->cons_in[0] != 0u) return 0;
    for (uint32_t j = 1; j < U->ncons; j++)
        if (U->cons_in[j] <= U->cons_in[j - 1u] || U->cons_in[j] >= n) return 0;
    return 1;
}

/* Reset every OUT and WORK field (never an IN field) at the top of a unit translation, and empty the pool journal:
 * from here on it names this translation's placements only. Field by field: a struct assignment could call memcpy. */
static D_NOINLINE void d_unit_reset(xlat12_unit *U)
{
    for (uint32_t j = 0; j < XLAT12_UNIT_CONS_MAX; j++) U->cons_out[j] = 0u;
    U->cons_seen = 0u; U->last_head_out = 0u; U->stream_end = 0u; U->tail_in_place = 0u; U->slack = 0u;
    U->own_dw = 0u; U->pool_dw = 0u; U->placed = 0u; U->unredir = 0u; U->hs_patched = 0u; U->inv_inline = 0u;
    U->cb_calls = 0u; U->ocur = 0u; U->rings_done = 0u; U->blk_from = 0u; U->blk_to = 0u; U->npend = 0u; U->nhs = 0u; U->hs_lo_open = 0u; U->hs_lo_pos = 0u;
    U->pk_runs = 0u; U->pk_recs = 0u; U->pk_saved = 0u;   /* build 0.0.501: PACK's OUT and WORK fields (never `pack`) */
    U->pk_own[0] = 0xFFFFFFFFu; U->pk_own[1] = 0xFFFFFFFFu; U->pk_np = 0u;
    for (uint32_t j = 0; j < XLAT12_UNIT_PEND_MAX; j++) { U->pk_pr[j] = 0u; U->pk_ph[j] = 0; }
    if (U->pool) U->pool->jn = 0u;
    U->spill_dw = 0u;                        /* build 0.0.522 (switch 76): the spill tier's OUT and its journal */
    if (U->spill) U->spill->jn = 0u;
}

/* A constituent head is reached at input dword `i`: record where it lands in the output (after closing any open SET
 * packet, so it is the head packet's own first dword) and hand the PREVIOUS constituent's finished slice to the
 * caller's provenance feed - that slice can vouch for every draw from this head on, never for one before it (the
 * same "added AFTER it asked" order the kext keeps between separately translated segments). */
static D_NOINLINE void d_unit_head(xlat12_unit *U, DEmit *e)
{
    d_close(e);
    const uint32_t j = U->cons_seen;
    U->cons_out[j] = e->n;
    if (j >= 1u && U->cons_fn && U->cons_out[j] >= U->cons_out[j - 1u]) {
        U->cons_fn(U->cons_ctx, &e->out[U->cons_out[j - 1u]], U->cons_out[j] - U->cons_out[j - 1u]);
        U->cb_calls++;
    }
    U->cons_seen = j + 1u;
}

/* 1 when gfx12 register `g12` is one the extra block (d_rings) of THIS translation wrote: the block is walked as it
 * sits in the output ([blk_from, blk_to), recorded right after d_rings), so the answer is exactly what was emitted -
 * never a second hand-kept list of d_rings' registers that could drift from it. */
static int d_unit_blockreg(const xlat12_unit *U, const uint32_t *out, uint32_t g12)
{
    if (!U->rings_done) return 0;
    for (uint32_t i = U->blk_from; i < U->blk_to; ) {
        const uint32_t h = out[i];
        if (PT(h) != 3u) return 1;                    /* not our own packet shape: answer "ours" and refuse (fail-closed) */
        const uint32_t l = PC(h) + 2u, op = PO(h), b = d_base(op);
        if (i + l > U->blk_to) return 1;
        if (b && l >= 3u) for (uint32_t k = 0; k + 2u < l; k++) if (((b + (out[i + 1u] & 0xFFFFu) + k) << 2) == g12) return 1;
        i += l;
    }
    return 0;
}

/* The HS pointer pair: every lo-then-hi write of gfx12 SPI_SHADER_PGM_LO/HI_HS is remembered, so the unit can
 * patch EVERY zero pair its constituents wrote (d_unit_finish), not only region 0's last. 1 = over the cap (refuse). */
static int d_unit_hs_note(xlat12_unit *U, uint32_t g12, uint32_t pos)
{
    if (g12 == 0xb410u) { U->hs_lo_open = 1u; U->hs_lo_pos = pos; return 0; }
    if (g12 != 0xb414u || !U->hs_lo_open) return 0;
    U->hs_lo_open = 0u;
    if (U->nhs >= XLAT12_UNIT_HS_MAX) return 1;
    U->hs_lo[U->nhs] = U->hs_lo_pos; U->hs_hi[U->nhs] = pos; U->nhs++;
    return 0;
}

/* P4 (design Q3): at a draw of the unit, every user-data slot an EARLIER draw's table step redirected - and that THIS
 * draw's program can read - gets Apple's carried value re-emitted in this region, through the same d_reg/d_add path a
 * live write takes, when the carry holds the slot. The skips are the REDIRECTED rung's own (the reusable shadow's own
 * row slots under switch 48; a slot at or past the RSRC2_PS USER_SGPR count in force). A slot with no carried value is
 * left alone, and the rung refuses it REDIRECTED exactly as it always did. */
static D_NOINLINE uint32_t d_unit_unredirect(const xlat12_draw_profile *pf, const xlat12_draw_extra *ex,
                                             xlat12_draw_stats *ds, DEmit *e, DPair *pr, const DTable *tb,
                                             uint32_t oreg, uint32_t draw_at)
{
    xlat12_unit *const U = ex->unit;
    const xlat12_ud_carry *carry = ex->ud_carry;
    const xlat12_draw_profile *ucp = d_pf(pf, pr);
    const DTableAbi *ua = (ucp->ps_table_abi1 && ucp->ps_table_abi1 <= D_TBL_ABIS) ? &kDTableAbi[ucp->ps_table_abi1 - 1u] : 0;
    const int ureuse = ua && d_sh_reuse_ok(ex, ua, pr, tb, oreg);
    for (uint32_t k = 0; k < D_PS_UDN; k++) {
        if (ureuse && d_sh_row_holds(ua, tb, pr, k)) continue;
        if (pr->ps_usg_seen && k >= pr->ps_usg) continue;
        if (!(((tb->patched >> k) & 1u) && ((pr->ud_seen >> k) & 1u) && pr->ud_pos[k] == tb->ppos[k])) continue;
        if (!carry || !((carry->ps_ok >> k) & 1u)) continue;   /* no carried value: the rung refuses REDIRECTED */
        const uint32_t g10 = D_PS_UD0 + 4u * k;
        uint32_t g12 = 0, v12 = 0, rst; int emit = 0, st = 0;
        if ((rst = d_reg(ucp, ex, ds, g10, carry->ps_val[k], &g12, &v12, &emit, &st)) != 0u) return rst;
        if (!emit) continue;
        if ((rst = d_add(e, g12, 0u, v12)) != 0u) {
            if (rst == XLAT12_ERR_CAPACITY) { ds->err_op = XLAT12_REEMIT_NO_ROOM; ds->err_in_dword = draw_at; return XLAT12_IB_ERR_TOO_LONG; }
            return rst;
        }
        if (g12 == g10) d_ud_note(pr, g10, e->n - 1u);
        U->unredir++;
    }
    d_close(e);
    return 0;
}

/* C4: the translation's cache invalidate, INLINE in a unit's stream right before its first table draw (kDescInv, byte
 * for byte the packet XLAT12_EXTRA_DESC_INV places in a pad run elsewhere), unless it was already placed or the
 * unit's own head covers it (XLAT12_EXTRA_DESC_INV_APPLE_HEAD with head_inv_ok - which the caller may only set for a
 * head that EXECUTES). d_table_desc then finds inv_done and places no invalidate of its own. */
static D_NOINLINE uint32_t d_unit_inv(const xlat12_draw_extra *ex, DEmit *e, DTable *tb, xlat12_draw_stats *ds, uint32_t draw_at)
{
    if (!(ex->flags & XLAT12_EXTRA_DESC_INV) || tb->inv_done) return 0;
    if ((ex->flags & XLAT12_EXTRA_DESC_INV_APPLE_HEAD) && tb->head_inv_ok) return 0;
    d_close(e);
    if (e->cap - e->n < XLAT12_DESC_INV_DWORDS) { ds->err_op = XLAT12_UNIT_DRAW_ROOM; ds->err_in_dword = draw_at; return XLAT12_IB_ERR_TOO_LONG; }
    for (uint32_t k = 0; k < XLAT12_DESC_INV_DWORDS; k++) e->out[e->n++] = kDescInv[k];
    tb->inv_done = 1u; ds->table_inv++; ex->unit->inv_inline++;
    return 0;
}

/* P2: a unit's draw packet goes right after its region, and the next region starts right after it. */
static D_NOINLINE uint32_t d_unit_draw(xlat12_unit *U, DEmit *e, const uint32_t *in, uint32_t at, uint32_t l, xlat12_draw_stats *ds)
{
    d_close(e);
    if (e->cap - e->n < l) { ds->err_op = XLAT12_UNIT_DRAW_ROOM; ds->err_in_dword = at; return XLAT12_IB_ERR_TOO_LONG; }
    for (uint32_t k = 0; k < l; k++) e->out[e->n + k] = in[at + k];
    U->ocur = e->n + l;
    return 0;
}

/* P2: where the tail region (after the unit's last draw) starts. At its own input dword `cursor` when the stream is not
 * ahead of it - the dwords in between become the unit's first own free run - else right after the stream. */
static D_NOINLINE uint32_t d_unit_tail(xlat12_unit *U, uint32_t *out, uint32_t cursor)
{
    if (U->ocur > cursor) return U->ocur;
    for (uint32_t k = U->ocur; k < cursor; k++) out[k] = XLAT12_IB_NOP;
    U->tail_in_place = 1u;
    return cursor;
}

/* Where one deferred block lands: `hA` its body's first dword, `vA` that dword's GPU VA. */
static void d_unit_write_block(const xlat12_unit *U, const xlat12_unit_pend *b, uint32_t *hA, uint64_t vA, uint32_t *out)
{
    const uint32_t *src = &U->dw[b->off];
    for (uint32_t k = 0; k < 8u; k++) hA[k] = 0u;
    for (uint32_t k = 0; k < 8u * b->tn; k++) hA[8u + k] = src[8u + k];
    for (uint32_t k = 0; k < 4u * b->sn; k++) hA[8u + 8u * b->tn + k] = src[8u + 8u * b->tcap + k];
    const uint32_t eo = 8u + 8u * b->tn + 4u * b->sn;
    for (uint32_t k = 0; k < b->ext_len; k++) hA[eo + k] = src[8u + 8u * b->tcap + 4u * b->scap + k];
    const uint64_t iva = vA + 32ull, sva2 = iva + 32ull * b->tn, eva = vA + 4ull * eo;
    hA[0] = (uint32_t)iva; hA[1] = (uint32_t)(iva >> 32);
    if (b->nsamp_eff) { hA[4] = (uint32_t)sva2; hA[5] = (uint32_t)(sva2 >> 32); }
    out[b->tpos[0]] = (uint32_t)vA; out[b->tpos[1]] = (uint32_t)(vA >> 32);
    if (b->epos[0] != 0xFFFFFFFFu) { out[b->epos[0]] = (uint32_t)eva; out[b->epos[1]] = (uint32_t)(eva >> 32); }
}

/* The body starts at the first dword of a run [0, len) whose VA is `va` that is at least one past the NOP header and
 * aligned to `mask`: the offset of that dword, or ~0 when `blen` more dwords do not fit. */
static uint32_t d_unit_fit(uint64_t va, uint32_t len, uint32_t mask, uint32_t blen)
{
    uint32_t o = 1u;
    while (o < len && ((va + 4ull * o) & (uint64_t)mask)) o++;
    return (o < len && blen <= len - o) ? o : 0xFFFFFFFFu;
}

/* build 0.0.501 (PACK): d_unit_fit with the first candidate offset `o0` - 1 when the block opens a NOP (its header
 * takes dword 0), 0 when it is appended inside the run's open NOP (the run starts right after the previous block). */
static uint32_t d_unit_fit_from(uint64_t va, uint32_t len, uint32_t mask, uint32_t blen, uint32_t o0)
{
    uint32_t o = o0;
    while (o < len && ((va + 4ull * o) & (uint64_t)mask)) o++;
    return (o < len && blen <= len - o) ? o : 0xFFFFFFFFu;
}

/* build 0.0.501 (an internal design note Q3 C2, ; xlat12_ib.h `pack`, switch 67) - THE PACK LOOP.
 * The same blocks, in the same order, first-fit over the same runs as the loop in d_unit_finish (own run 0, own run 1, then
 * the frame pool) - but every block placed in a run goes inside ONE PACKET3(NOP) per run: the run's first block opens it
 * (the header at the run's cursor, the body at the first dword after it aligned to the block's mask), a later block is
 * appended at the first aligned dword at or after the run's cursor, pad dwords are written 0, and the open header's count
 * is rewritten after every block to cover exactly the dwords used since it. Pool placements are journalled per block as
 * today (the run's first entry covers the header), so xlat12_pool_undo restores every one; a full journal refuses the run
 * as today; no room anywhere undoes the pool and refuses XLAT12_TDESC_NO_ROOM naming the draw that asked, as today. The
 * open headers live in the unit's own WORK fields (pk_own, pk_pr/pk_ph), never on this frame. d_unit_finish calls it
 * last (a sibling call: its own frame is gone first), after the HS pairs and U->slack. A header's count is bounded by the blocks one translation places (at most
 * XLAT12_UNIT_PEND_MAX of at most XLAT12_UNIT_PEND_DW body dwords plus their pad), far under PACKET3's 14-bit count. */
static D_NOINLINE uint32_t d_unit_pack(const xlat12_draw_extra *ex, xlat12_unit *U, uint32_t *out, uint32_t n,
                                       xlat12_draw_stats *ds)
{
    /* the same two own runs d_unit_finish computed: [ocur, ocur + slack - after-tail) and [stream_end, n) */
    uint32_t ra[2], rl[2];
    ra[1] = U->stream_end; rl[1] = n - U->stream_end;
    ra[0] = U->ocur; rl[0] = U->slack - rl[1];
    for (uint32_t b = 0; b < U->npend; b++) {
        xlat12_unit_pend *pb = &U->pend[b];
        const uint32_t blen = 8u + 8u * pb->tn + 4u * pb->sn + pb->ext_len;
        const uint64_t mask = (uint64_t)pb->align_mask;
        uint32_t used = 0u;
        for (uint32_t r = 0; r < 2u && !used; r++) {
            const uint32_t open = U->pk_own[r] != 0xFFFFFFFFu;
            const uint64_t va0 = ex->ib_va + 4ull * ra[r];
            const uint32_t o = d_unit_fit_from(va0, rl[r], pb->align_mask, blen, open ? 0u : 1u);
            if (o == 0xFFFFFFFFu) continue;
            used = o + blen;
            if (open) { uint32_t of = 1u; while (of < 32u && ((va0 + 4ull * of) & mask)) of++; U->pk_saved += of > o ? of - o : 0u; }
            else { U->pk_own[r] = ra[r]; U->pk_runs++; }
            for (uint32_t k = open ? 0u : 1u; k < o; k++) out[ra[r] + k] = 0u;
            d_unit_write_block(U, pb, &out[ra[r] + o], va0 + 4ull * o, out);
            ra[r] += used; rl[r] -= used; U->own_dw += used;
            out[U->pk_own[r]] = D_TBL_NOP_HDR | ((ra[r] - U->pk_own[r] - 2u) << 16);
        }
        /* build 0.0.522 (switch 76): tier 0 the frame pool (today), tier 1 the spill tier, LAST; a spill run's open NOP is
         * remembered under key XLAT12_POOL_RUNS + r, so it can never be confused with the pool's run r. U->spill NULL: tier 1
         * offers nothing and this is the pool loop of 0.0.501 exactly. */
        for (uint32_t tier = 0; tier < 2u && !used; tier++) {
        xlat12_pool *pl = tier ? U->spill : U->pool;
        const uint32_t key0 = tier ? XLAT12_POOL_RUNS : 0u;
        for (uint32_t r = 0; pl && !used && r < pl->nrun && r < XLAT12_POOL_RUNS; r++) {
            xlat12_pool_run *pr = &pl->run[r];
            uint32_t *ph = 0;
            for (uint32_t q = 0; q < U->pk_np && q < XLAT12_UNIT_PEND_MAX; q++) if (U->pk_pr[q] == key0 + r) ph = U->pk_ph[q];
            const uint32_t o = d_unit_fit_from(pr->va, pr->len, pb->align_mask, blen, ph ? 0u : 1u);
            if (o == 0xFFFFFFFFu) continue;
            if (pl->jn >= XLAT12_UNIT_PEND_MAX) break;   /* cannot journal it: do not take it */
            if (!ph && U->pk_np >= XLAT12_UNIT_PEND_MAX) break;   /* cannot remember its NOP: do not take it */
            used = o + blen;
            xlat12_pool_jent *j = &pl->j[pl->jn++];
            j->host = pr->host; j->va = pr->va; j->len = pr->len; j->used = used; j->r = r;
            if (ph) { uint32_t of = 1u; while (of < 32u && ((pr->va + 4ull * of) & mask)) of++; U->pk_saved += of > o ? of - o : 0u; }
            else { ph = pr->host; U->pk_pr[U->pk_np] = key0 + r; U->pk_ph[U->pk_np] = ph; U->pk_np++; U->pk_runs++; }
            for (uint32_t k = (ph == pr->host) ? 1u : 0u; k < o; k++) pr->host[k] = 0u;
            d_unit_write_block(U, pb, &pr->host[o], pr->va + 4ull * o, out);
            pr->host += used; pr->va += 4ull * used; pr->len -= used;
            if (tier) U->spill_dw += used; else U->pool_dw += used;
            ph[0] = D_TBL_NOP_HDR | (((uint32_t)(pr->host - ph) - 2u) << 16);
        }
        }
        if (!used) {
            if (U->pool) (void)xlat12_pool_undo(U->pool);
            if (U->spill) (void)xlat12_pool_undo(U->spill);   /* build 0.0.522: both journals, as one refusal */
            return d_tbl_fail(ds, pb->draw_at, XLAT12_TDESC_NO_ROOM);
        }
        pb->placed_len = used; U->placed++; U->pk_recs++;
        ds->table_dwords += used;
    }
    return 0;
}

/* P3 and the unit's close-out, after the tail region: (1) every zero HS pointer pair the unit wrote gets the
 * ring-offsets pointer (: d_rings' rule, now for every pair, not only region 0's last); (2) every deferred block is
 * placed - first-fit in the unit's own free runs (the gap before an in-place tail, then everything after the tail),
 * else first-fit in the frame pool (journalled) - as one PACKET3(NOP) covering exactly what it takes, and its VA words
 * are written; (3) the constituent table must be complete. Any refusal undoes this translation's pool placements. */
static D_NOINLINE uint32_t d_unit_finish(const xlat12_draw_extra *ex, xlat12_unit *U, uint32_t *out, uint32_t n,
                                         uint32_t tail_end, uint32_t cursor, xlat12_draw_stats *ds)
{
    U->stream_end = tail_end;
    U->last_head_out = U->cons_out[U->ncons - 1u];
    if (U->cons_seen != U->ncons) { ds->err_op = 0xE3u; ds->err_in_dword = U->cons_in[U->cons_seen < U->ncons ? U->cons_seen : 0u];
                                    return XLAT12_IB_ERR_DRAW_SHAPE; }   /* a constituent head was never walked past */
    if (ex->ring_va)
        for (uint32_t q = 0; q < U->nhs; q++) {
            const uint32_t lo = U->hs_lo[q], hi = U->hs_hi[q];
            if (out[lo] == 0u && out[hi] == 0u) {
                out[lo] = (uint32_t)ex->gs_sgpr0_va; out[hi] = (uint32_t)(ex->gs_sgpr0_va >> 32);
                ds->ring_ptr_stages |= 2u; U->hs_patched++;
            } else if (out[lo] != (uint32_t)ex->gs_sgpr0_va || out[hi] != (uint32_t)(ex->gs_sgpr0_va >> 32)) {
                ds->ring_ptr_stages |= 8u;   /* Apple's own HS program address: never clobbered */
            }
        }
    uint32_t ra[2], rl[2];
    ra[0] = U->ocur; rl[0] = U->tail_in_place ? cursor - U->ocur : 0u;
    ra[1] = tail_end; rl[1] = n - tail_end;
    U->slack = rl[0] + rl[1];
    if (U->pack) return d_unit_pack(ex, U, out, n, ds);   /* build 0.0.501 (switch 67); OFF: the loop below, unchanged */
    for (uint32_t b = 0; b < U->npend; b++) {
        xlat12_unit_pend *pb = &U->pend[b];
        const uint32_t blen = 8u + 8u * pb->tn + 4u * pb->sn + pb->ext_len;
        uint32_t used = 0u;
        for (uint32_t r = 0; r < 2u && !used; r++) {
            const uint32_t o = d_unit_fit(ex->ib_va + 4ull * ra[r], rl[r], pb->align_mask, blen);
            if (o == 0xFFFFFFFFu) continue;
            used = o + blen;
            uint32_t *h = &out[ra[r]];
            h[0] = D_TBL_NOP_HDR | ((used - 2u) << 16);
            for (uint32_t k = 1u; k < o; k++) h[k] = 0u;
            d_unit_write_block(U, pb, &h[o], ex->ib_va + 4ull * (ra[r] + o), out);
            ra[r] += used; rl[r] -= used; U->own_dw += used;
        }
        /* build 0.0.522 (switch 76): tier 0 the frame pool (today), tier 1 the spill tier, LAST (U->spill NULL: nothing) */
        for (uint32_t tier = 0; tier < 2u && !used; tier++) {
        xlat12_pool *pl = tier ? U->spill : U->pool;
        for (uint32_t r = 0; pl && !used && r < pl->nrun && r < XLAT12_POOL_RUNS; r++) {
            xlat12_pool_run *pr = &pl->run[r];
            const uint32_t o = d_unit_fit(pr->va, pr->len, pb->align_mask, blen);
            if (o == 0xFFFFFFFFu) continue;
            if (pl->jn >= XLAT12_UNIT_PEND_MAX) break;   /* cannot journal it: do not take it */
            used = o + blen;
            xlat12_pool_jent *j = &pl->j[pl->jn++];
            j->host = pr->host; j->va = pr->va; j->len = pr->len; j->used = used; j->r = r;
            pr->host[0] = D_TBL_NOP_HDR | ((used - 2u) << 16);
            for (uint32_t k = 1u; k < o; k++) pr->host[k] = 0u;
            d_unit_write_block(U, pb, &pr->host[o], pr->va + 4ull * o, out);
            pr->host += used; pr->va += 4ull * used; pr->len -= used;
            if (tier) U->spill_dw += used; else U->pool_dw += used;
        }
        }
        if (!used) {
            if (U->pool) (void)xlat12_pool_undo(U->pool);
            if (U->spill) (void)xlat12_pool_undo(U->spill);   /* build 0.0.522: both journals, as one refusal */
            return d_tbl_fail(ds, pb->draw_at, XLAT12_TDESC_NO_ROOM);
        }
        pb->placed_len = used; U->placed++;
        ds->table_dwords += used;
    }
    return 0;
}

uint32_t xlat12_pool_add_free(xlat12_pool *pl, uint32_t *out, uint32_t n, uint64_t va)
{
    uint32_t added = 0, i = 0;
    if (!pl || !out) return 0;
    while (i < n) {
        if (out[i] == XLAT12_IB_NOP) {
            uint32_t z = i;
            while (z < n && out[z] == XLAT12_IB_NOP) z++;
            if (z - i >= XLAT12_POOL_MIN_RUN) {
                if (pl->nrun < XLAT12_POOL_RUNS) {
                    pl->run[pl->nrun].host = &out[i]; pl->run[pl->nrun].va = va + 4ull * i; pl->run[pl->nrun].len = z - i;
                    pl->nrun++; added++;
                } else pl->lost++;
            }
            i = z; continue;
        }
        const uint32_t l = plen_at(out, i, n);   /* a packet: its body is never a run, whatever its dwords hold */
        if (!l) break;                           /* a stream this walk does not understand offers nothing more */
        i += l;
    }
    return added;
}

uint32_t xlat12_pool_undo(xlat12_pool *pl)
{
    uint32_t dw = 0;
    if (!pl) return 0;
    while (pl->jn) {
        const xlat12_pool_jent *j = &pl->j[--pl->jn];
        for (uint32_t k = 0; k < j->used; k++) j->host[k] = XLAT12_IB_NOP;
        if (j->r < XLAT12_POOL_RUNS) { pl->run[j->r].host = j->host; pl->run[j->r].va = j->va; pl->run[j->r].len = j->len; }
        dw += j->used;
    }
    return dw;
}
