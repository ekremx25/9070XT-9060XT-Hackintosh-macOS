// xlat12_ib_draw_checks.inc — part of xlat12_ib.c: draw predicates, compute clear and barrier checks
/* 0.0.307: ONE REGION of the stream - the packets between two draws, or before the first. Extracted
 * UNCHANGED from xlat12_ib_translate_draw_ex so that a stream with several draws can be translated region by region; the
 * single-draw case calls it exactly once and its output is byte-identical (the golden r44 vectors prove it). `e` carries
 * the emitter across the call, `from`/`to` are absolute dword indices into `in`. */

uint32_t xlat12_ib_count_draws(const uint32_t *out, uint32_t n)
{
    uint32_t c = 0, i = 0;
    if (!out) return 0xFFFFFFFFu;
    while (i < n) {
        const uint32_t l = plen_at(out, i, n);
        if (!l) return 0xFFFFFFFFu;   /* not a packet stream: never equal to a draw count */
        if (out[i] != XLAT12_IB_NOP && PT(out[i]) == 3u && is_draw(PO(out[i]))) c++;
        i += l;
    }
    return c;
}

/* Predicate part 4: 1 when THIS translation's own packets in in[0..upto) establish a colour-only write set for the draw at
 * `upto`. Tracked by their gfx10 context dword offsets: DB_Z_INFO 0x10 (0x28040, FORMAT [1:0]), DB_STENCIL_INFO 0x11
 * (0x28044, FORMAT [0]), VGT_STRMOUT_CONFIG 0x2e5 (0x28B94), CB_TARGET_MASK 0x8e (0x28238), CB_COLORn_BASE 0x318 + 0xf n
 * (0x28C60 + 0x3C n). A register written from memory (LOAD_CONTEXT_REG / _INDEX, CLEAR_STATE) or through a register-
 * destination WRITE_DATA / COPY_DATA / WAIT_REG_MEM before the draw is a value this scan cannot see: 0. */
/* build 0.0.512 (XLAT12_DE_CLASS_GLASS rows only, `lcr_absent`): a LOAD_CONTEXT_REG every (offset, count) pair of which names
 * only registers gfx12 does not have (xlat12_lookup class XLAT12_CLS_ABSENT; a count of 0 names none) is the packet the
 * translator DROPS (its own LOAD_CONTEXT_REG rung, : `ds->memloaded_dropped++; i += l; continue;` - never emitted), so
 * it sets no register the GPU runs with and hides nothing from this scan. Decoded exactly as that rung decodes it (addr_lo,
 * addr_hi, then pairs; a malformed body or a count over 0x4000 is not absent). b's BA draw follows one such packet with a count
 * of 0 (run10t F107 IB1 unit k11, input dword 1093: `c0036100 00437478 00000004 00000000 00000000`). Pure. */
static uint32_t d_de_lcr_absent(const uint32_t *in, uint32_t i, uint32_t l)
{
    if (l < 4u || ((l - 3u) & 1u) != 0u) return 0u;
    for (uint32_t k = i + 3u; k + 1u < i + l; k += 2u) {
        const uint32_t off = in[k] & 0xFFFFu, cnt2 = in[k + 1u];
        if (cnt2 > 0x4000u) return 0u;
        for (uint32_t j = 0; j < cnt2; j++) {
            uint32_t t12 = 0, cls = XLAT12_CLS_UNKNOWN;
            if (!xlat12_lookup((0xa000u + off + j) << 2, &t12, &cls) || cls != XLAT12_CLS_ABSENT) return 0u;
        }
    }
    return 1u;
}
static D_NOINLINE uint32_t d_de_writeset_ok(const uint32_t *in, uint32_t n, uint32_t upto, uint32_t lcr_absent)
{
    uint32_t seen = 0, zi = 0, si = 0, so = 0, tm = 0, cbb[8] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
    for (uint32_t i = 0; i < upto && i < n;) {
        const uint32_t h = in[i], l = plen_at(in, i, n);
        if (!l) return 0u;
        if (h != XLAT12_IB_NOP && PT(h) == 3u) {
            const uint32_t op = PO(h);
            if (op == OP_SET_CONTEXT_REG && l >= 3u) {
                const uint32_t off = in[i + 1u] & 0xFFFFu;
                for (uint32_t k = 0; k + 2u < l; k++) {
                    const uint32_t r = off + k, v = in[i + 2u + k];
                    if (r == 0x10u) { zi = v; seen |= 1u; }
                    else if (r == 0x11u) { si = v; seen |= 2u; }
                    else if (r == 0x2e5u) { so = v; seen |= 4u; }
                    else if (r == 0x8eu) { tm = v; seen |= 8u; }
                    else if (r >= 0x318u && r <= 0x318u + 7u * 0xfu && (r - 0x318u) % 0xfu == 0u) {
                        const uint32_t cb = (r - 0x318u) / 0xfu;
                        cbb[cb] = v; seen |= 0x10u << cb;
                    }
                }
            } else if (op == OP_LOAD_CONTEXT_REG && lcr_absent && d_de_lcr_absent(in, i, l)) {
                /* build 0.0.512: dropped by the translator, never run (d_de_lcr_absent) - glass rows only */
            } else if (op == OP_LOAD_CONTEXT_REG || op == OP_LOAD_CONTEXT_REG_INDEX || op == OP_CLEAR_STATE) {
                return 0u;
            } else if ((op == OP_WRITE_DATA || op == OP_COPY_DATA) && l >= 2u && ((in[i + 1u] >> 8) & 0xFu) == 0u) {
                return 0u;
            } else if (op == OP_WAIT_REG_MEM && l >= 2u && ((in[i + 1u] >> 6) & 3u) == 1u) {
                return 0u;
            }
        }
        i += l;
    }
    if ((seen & 7u) != 7u || (zi & 3u) || (si & 1u) || so) return 0u;
    for (uint32_t cb = 1; cb < 8u; cb++) {
        if ((seen >> (4u + cb)) & 1u) { if (cbb[cb]) return 0u; }
        else if (!(seen & 8u) || ((tm >> (4u * cb)) & 0xFu)) return 0u;
    }
    return 1u;
}

/* Predicate parts 1-3 and 5 (part 4 above), asked ONLY at the table step's refusal: 1 = elide the draw at `at` (the
 * bookkeeping is done: counted, logged, the exports emptied, the refusal cleared); 0 = refuse with `st` exactly as today. */
static D_NOINLINE uint32_t d_draw_elide(const xlat12_draw_profile *cp, const xlat12_draw_extra *ex, xlat12_draw_stats *ds,
                                        const uint32_t *in, uint32_t n, uint32_t at, uint32_t st)
{
    if (st != XLAT12_IB_ERR_DESC || ds->err_op != XLAT12_TDESC_PROVENANCE) return 0u;
    ds->de_seen++;
    if (!cp->ps_table_abi1 || cp->ps_table_abi1 > D_TBL_ABIS) { ds->de_not_row++; return 0u; }
    const DTableAbi *a = &kDTableAbi[cp->ps_table_abi1 - 1u];
    const uint32_t nt = a->ntex;
    uint32_t last = (nt >= 1u && nt <= XLAT12_DRAW_IN_MAX && ds->in_n == nt && !ds->in_proven[nt - 1u] &&
                     ds->in_va[nt - 1u] == ds->prov_va) ? 1u : 0u;
    for (uint32_t i = 0; last && i + 1u < nt; i++) if (!ds->in_proven[i]) last = 0u;
    const DDrawElideRow *r = d_de_row(ex, a->ndw, a->fnv);
    /* build 0.0.512 (XLAT12_DE_CLASS_GLASS): a NOT-LAST row replaces part 2 - its refusal must be on ITS texture (never its
     * last), every earlier texture proven, and the table step's probe must have proven every LATER one (de_nl bit 4). A refusal
     * on any other texture of such a row, the last included, is not-last. Rows with nl_tex 0xFF: part 2 exactly as before. */
    if (r && r->nl_tex != 0xFFu) {
        const uint32_t t = r->nl_tex;
        uint32_t ok = (t + 1u < nt && nt <= XLAT12_DRAW_IN_MAX && ds->de_nl == (uint8_t)((t + 1u) | 0x10u) && ds->in_n == t + 1u &&
                       !ds->in_proven[t] && ds->in_va[t] == ds->prov_va) ? 1u : 0u;
        for (uint32_t i = 0; ok && i < t; i++) if (!ds->in_proven[i]) ok = 0u;
        last = ok;
    }
    if (!last) { ds->de_not_last++; return 0u; }
    if (!r) { ds->de_not_row++; ds->de_nr_ndw = (uint16_t)a->ndw; ds->de_nr_fnv = a->fnv; return 0u; }
    if (r->require_dcc && ds->dcc_unproven == ds->de_dcc0) { ds->de_no_dcc++; return 0u; }
    if (!d_de_writeset_ok(in, n, at, r->cls == XLAT12_DE_CLASS_GLASS ? 1u : 0u)) { ds->de_writeset++; return 0u; }
    if (ds->draw_elided >= XLAT12_DRAW_ELIDE_MAX) { ds->de_cap++; return 0u; }
    const uint32_t q = ds->draw_elided;
    ds->de_at[q] = at; ds->de_row[q] = (uint8_t)r->row; ds->de_va8[q] = (uint32_t)(ds->prov_va >> 8); ds->de_mode[q] = (uint8_t)ds->prov_mode;
    ds->draw_elided++;
    d_in_clear(ds);   /* the draw reads nothing: no export may name this draw's inputs */
    ds->de_nl = 0u;   /* build 0.0.512 */
    ds->err_op = 0xFFFFFFFFu; ds->err_in_dword = 0u; ds->err_reg = 0u;
    ds->prov_va = 0ull; ds->prov_mode = 0u; ds->prov_path = 0u;
    return 1u;
}

/* build 0.0.552 (xlat12_ib.h XLAT12_DE_CLASS_AN / _AN_SHADOW, switch 110;  PLAN (2)) — THE AN ROW, asked at the
 * table draw's step BEFORE d_table_desc, only under the flag with one of the two AN bits. Keyed on the in-force fragment program's
 * kDTableAbi identity (ndw, fnv) == AN's exactly - no other row, no refusal needed. 1 = elide (ON only; bookkept like
 * d_draw_elide's yes: counted, exports emptied, nothing refused); 0 = go to the table step exactly as without the bit. SHADOW
 * answers 0 always and only counts. Parts 4 and 5 of the refusal-side predicate hold here too (the write set, the cap). */
static D_NOINLINE uint32_t d_de_an(const xlat12_draw_profile *cp, const xlat12_draw_extra *ex, xlat12_draw_stats *ds,
                                   const uint32_t *in, uint32_t n, uint32_t at)
{
    const uint32_t cls = ex->draw_elide_rows & (XLAT12_DE_CLASS_AN | XLAT12_DE_CLASS_AN_SHADOW);
    if (!cls || !cp->ps_table_abi1 || cp->ps_table_abi1 > D_TBL_ABIS) return 0u;
    const DTableAbi *a = &kDTableAbi[cp->ps_table_abi1 - 1u];
    if (a->ndw != XLAT12_DE_AN_NDW || a->fnv != XLAT12_DE_AN_FNV) return 0u;
    if (ds->de_an_seen < 255u) ds->de_an_seen++;
    if (!d_de_writeset_ok(in, n, at, 0u)) { if (ds->de_an_ref_ws < 255u) ds->de_an_ref_ws++; return 0u; }
    if (ds->draw_elided >= XLAT12_DRAW_ELIDE_MAX) { if (ds->de_an_ref_cap < 255u) ds->de_an_ref_cap++; return 0u; }
    if (cls != XLAT12_DE_CLASS_AN) { if (ds->de_an_would < 255u) ds->de_an_would++; return 0u; }   /* SHADOW: counted only */
    const uint32_t q = ds->draw_elided;
    ds->de_at[q] = at; ds->de_row[q] = (uint8_t)XLAT12_DE_ROW_AN; ds->de_va8[q] = 0u; ds->de_mode[q] = 0u;
    ds->draw_elided++;
    d_in_clear(ds);   /* the draw reads nothing: no export may name this draw's inputs */
    return 1u;
}

/* The NOP of the draw's own length where the draw would have gone: in place at out[at..], or a unit's through the same
 * steps d_unit_draw takes (close the open packet, room, write, advance the unit's output cursor). */
static D_NOINLINE uint32_t d_draw_elide_emit(xlat12_unit *U, DEmit *e, uint32_t *out, uint32_t at, uint32_t l, xlat12_draw_stats *ds)
{
    if (l < 2u || l - 2u > 0x3FFFu) { ds->err_op = 0xFFu; ds->err_in_dword = at; return XLAT12_IB_ERR_DRAW_SHAPE; }
    uint32_t *d = out + at;
    if (U) {
        d_close(e);
        if (e->cap - e->n < l) { ds->err_op = XLAT12_UNIT_DRAW_ROOM; ds->err_in_dword = at; return XLAT12_IB_ERR_TOO_LONG; }
        d = e->out + e->n;
        U->ocur = e->n + l;
    }
    d[0] = 0xC0001000u | ((l - 2u) << 16);
    for (uint32_t k = 1; k < l; k++) d[k] = 0u;
    return 0u;
}

/* The backstop (xlat12_ib.h): 1 (refuse, err_op XLAT12_DE_BACKSTOP) when the finished output does not carry exactly
 * draws - draw_elided draw packets. Exported so its answer is tested directly. */
uint32_t xlat12_ib_de_backstop(const uint32_t *out, uint32_t n, xlat12_draw_stats *ds)
{
    if (ds->draw_elided <= ds->draws && xlat12_ib_count_draws(out, n) == ds->draws - ds->draw_elided) return 0u;
    ds->err_op = XLAT12_DE_BACKSTOP; ds->err_reg = 0u; ds->err_in_dword = 0u;
    return 1u;
}

/* ---- build 0.0.487 (xlat12_ib.h XLAT12_EXTRA_CS_ELIDE, switch 57; an internal design note Q6) ----------------------
 * P2's register set: the bit of gfx10 compute register `g10` in DPair.cs_ok, or -1 for any other address. */
static int d_cs_bit(uint32_t g10)
{
    switch (g10) {
    case 0xb810u: return 0;  case 0xb814u: return 1;  case 0xb818u: return 2;    /* COMPUTE_START_X/Y/Z */
    case 0xb81cu: return 3;  case 0xb820u: return 4;  case 0xb824u: return 5;    /* COMPUTE_NUM_THREAD_X/Y/Z */
    case 0xb830u: return 6;  case 0xb834u: return 7;                              /* COMPUTE_PGM_LO/HI */
    case 0xb848u: return 8;  case 0xb84cu: return 9;                              /* COMPUTE_PGM_RSRC1/2 */
    case 0xb854u: return 10; case 0xb860u: return 11; case 0xb8a0u: return 12;   /* RESOURCE_LIMITS, TMPRING_SIZE, RSRC3 */
    default: break;
    }
    if (g10 >= 0xb900u && g10 <= 0xb91cu) return 13 + (int)((g10 - 0xb900u) >> 2);   /* COMPUTE_USER_DATA_0.._7 */
    return -1;
}
/* P2, per write: N's exact value for bit `b` (COMPUTE-N.md Q1's table, all 226 captured dispatches). */
static int d_cs_want(int b, uint32_t v)
{
    switch (b) {
    case 3:  return v == 0x40u;                   /* NUM_THREAD_X: 64 threads */
    case 4: case 5: return v == 1u;               /* NUM_THREAD_Y/Z */
    case 6:  return 1;                            /* PGM_LO: any - P4 proves what lives there */
    case 7:  return v < 0x100u;                   /* PGM_HI: the address bits only (d_pair_va's own [7:0]) */
    case 8:  return v == XLAT12_CS_N_PGM_RSRC1;
    case 9:  return v == XLAT12_CS_N_PGM_RSRC2;
    case 13: return 1;                            /* USER_DATA_0: the V# base - P5 proves what it is */
    case 14: return v == XLAT12_CS_N_UD1;         /* V# word 1: base_hi 4, stride 16 */
    case 15: return v == XLAT12_CS_N_UD2;         /* V# word 2: 1024 records */
    case 16: return v == XLAT12_CS_N_UD3;         /* V# word 3 */
    default: return v == 0u;                      /* START_X/Y/Z, RESOURCE_LIMITS, TMPRING, RSRC3, USER_DATA_4.._7 (fill) */
    }
}
static void d_cs_note(DPair *p, uint32_t g10, uint32_t v)
{
    const int b = d_cs_bit(g10);
    if (b < 0) return;
    if (b == 6) p->cs_lo = v; else if (b == 7) p->cs_hi = v; else if (b == 13) p->cs_ud0 = v;
    if (d_cs_want(b, v)) p->cs_ok |= 1u << b; else p->cs_ok &= ~(1u << b);
}
/* P2's other half: a register-destination WRITE_DATA / COPY_DATA / WAIT_REG_MEM whose register lies in the compute block
 * [0xb800, 0xba00) (dwords 0x2e00..0x2e7f) FORGETS every compute value this translation recorded - the state in force is
 * then not one this translation proved. Decoded exactly as d_region's own register-write refusal decodes them. */
static void d_cs_forget(DPair *p, const uint32_t *pk, uint32_t l)
{
    const uint32_t op = PO(pk[0]);
    uint32_t first = 0u, last = 0u, hit = 0u;
    if (op == OP_WRITE_DATA && l >= 5u && ((pk[1] >> 8) & 0xFu) == 0u) {
        first = pk[2]; last = ((pk[1] >> 16) & 1u) ? first : first + (l - 4u) - 1u; hit = 1u;
    } else if (op == OP_COPY_DATA && l >= 6u && ((pk[1] >> 8) & 0xFu) == 0u) {
        first = pk[4]; last = ((pk[1] >> 16) & 1u) ? first + 1u : first; hit = 1u;
    } else if (op == OP_WAIT_REG_MEM && l >= 7u && ((pk[1] >> 4) & 3u) != 1u) {
        first = pk[2] < pk[3] ? pk[2] : pk[3]; last = pk[2] < pk[3] ? pk[3] : pk[2]; hit = 1u;
    }
    if (hit && first <= 0x2e7fu && last >= 0x2e00u) p->cs_ok = 0u;
}
/* P5: over [from, to) - the dispatch's end up to the next draw, or the segment's end - the window's OWN writes put in force,
 * at some packet boundary, a colour target 0 bound WITH DCC: CB_COLOR0_INFO with DCC_ENABLE (bit 28) and
 * CB_COLOR0_DCC_BASE == base >> 8, both written in the window and in force together; and no CB_COLOR0_DCC_BASE_EXT write
 * in the window is non-zero (unwritten or 0). A bind that is missing, whose DCC_ENABLE is clear, whose DCC_BASE names
 * another buffer, or that only follows the next draw, is not N's consumer and refuses. "Some boundary", not "the last
 * write": run10c F101/F104/F115 bind N's target with DCC and then rebind colour target 0 to another surface before the
 * draw - the design's "finds" (COMPUTE-N.md Q6 P5, Q3's 206/206) - and the buffer is a DCC key buffer either way. */
static int d_cs_dcc_bound(const uint32_t *in, uint32_t n, uint32_t from, uint32_t to, uint64_t base)
{
    uint32_t info = 0u, infoSeen = 0u, dcc = 0u, dccSeen = 0u, found = 0u;
    for (uint32_t i = from; i < to; ) {
        const uint32_t h = in[i], l = plen_at(in, i, n);
        if (!l) return 0;
        if (h != XLAT12_IB_NOP && PT(h) == 3u && PO(h) == OP_SET_CONTEXT_REG && l >= 3u) {
            const uint32_t off = in[i + 1u] & 0xFFFFu;
            for (uint32_t k = 0; k + 2u < l; k++) {
                const uint32_t g10 = (0xa000u + off + k) << 2, v = in[i + 2u + k];
                if (g10 == 0x28c70u) { info = v; infoSeen = 1u; }          /* CB_COLOR0_INFO */
                else if (g10 == 0x28c94u) { dcc = v; dccSeen = 1u; }       /* CB_COLOR0_DCC_BASE (ABSENT on gfx12) */
                else if (g10 == 0x28ea0u && v != 0u) return 0;             /* CB_COLOR0_DCC_BASE_EXT (ABSENT on gfx12) */
            }
            if (infoSeen && ((info >> 28) & 1u) && dccSeen && ((uint64_t)dcc << 8) == base) found = 1u;
        }
        i += l;
    }
    return (int)found;
}
/* P2..P5 over the dispatch at in[i] (P1 is the caller's flag test plus translate_draw_ex's ERR_ARG). 0 = PROVEN; else the
 * number of the FIRST part that failed. Not inlined, so its scan never lands on translate_draw_ex's own frame. */
static D_NOINLINE uint32_t d_cs_elide_why(const xlat12_draw_extra *ex, const DPair *pr, const uint32_t *in, uint32_t n,
                                          uint32_t i, uint32_t l, uint32_t to)
{
    if (pr->cs_ok != XLAT12_CS_N_ALL) return 2u;
    if (l != 5u || in[i] != 0xC0031502u || in[i + 1u] != 0x10u || in[i + 2u] != 1u || in[i + 3u] != 1u || in[i + 4u] != 1u)
        return 3u;
    if (!ex->cs_is_n || ex->cs_is_n(ex->cs_ctx, d_pair_va(pr->cs_lo, pr->cs_hi)) != 1) return 4u;
    const uint64_t base = (uint64_t)pr->cs_ud0 | ((uint64_t)(XLAT12_CS_N_UD1 & 0xFFFFu) << 32);
    if (!d_cs_dcc_bound(in, n, i + l, to, base)) return 5u;
    return 0u;
}

/* ---- build 0.0.535 (xlat12_ib.h XLAT12_EXTRA_NCLEAR, switch 91;  fix 1) ---------------------------------------
 * 1 when in[i..i+l) is a SET_SH_REG / SET_SH_REG_INDEX packet writing ONLY compute registers: dword offsets [0x200, 0x280)
 * from the SH base (bytes [0xb800, 0xba00)), the block d_cs_forget guards. */
static int d_nc_is_cs_set(const uint32_t *p, uint32_t l)
{
    const uint32_t h = p[0], op = PO(h);
    if (h == XLAT12_IB_NOP || PT(h) != 3u || (op != OP_SET_SH_REG && op != OP_SET_SH_REG_INDEX) || l < 3u) return 0;
    const uint32_t off = p[1] & 0xFFFFu;
    return off >= 0x200u && off + (l - 2u) <= 0x280u;
}
/* The run's bookkeeping, at the top of d_region's loop for EVERY packet (under the flag only). `on` = the output cursor now. */
static void d_nc_run_note(DPair *pr, const uint32_t *p, uint32_t l, uint32_t on, uint32_t i)
{
    if (p[0] != XLAT12_IB_NOP && PT(p[0]) == 3u && PO(p[0]) == OP_DISPATCH_DIRECT) return;   /* the elision reads the run */
    if (d_nc_is_cs_set(p, l)) { if (!pr->nc_run_ok) { pr->nc_run_ok = 1u; pr->nc_run_out = on; pr->nc_run_in = i; } }
    else pr->nc_run_ok = 0u;
}
/* build 0.0.535 fix round (a) (review: gfx12 CP DMA is not L2-coherent - mesa ac_gpu_info.c sets cp_dma_use_L2 false and
 * cp_sdma_ge_use_system_memory_scope for GFX12 - so the fill's visibility rests on APPLE's OWN barriers around N). THE BARRIERS, in
 * Apple's input, both required:
 *   BEFORE (d_nc_bar_before, over [from, run_in) of this region): a RELEASE_MEM whose control is 0x514 (EVENT_TYPE 0x14
 *   CACHE_FLUSH_AND_INV_TS, EVENT_INDEX 5: end of pipe) writing DATA to fence address A, then a memory WAIT_REG_MEM (bit 4) equal
 *   (function 3) on the same A for that DATA, then only EVENT_WRITE 0x407 (CS_PARTIAL_FLUSH) and finally, IMMEDIATELY before N's
 *   compute run, an ACQUIRE_MEM whose GCR_CNTL (dword 7: mesa pkt3.json GCR_CNTL at pkt3 0x587) has GL2_WB (bit 15);
 *   AFTER (d_nc_bar_after): the first two packets after the dispatch are EVENT_WRITE 0x407 (CS_PARTIAL_FLUSH) and an ACQUIRE_MEM
 *   with GL2_INV (GCR_CNTL bit 14), both before the next draw (the window ends at the next draw).
 * NOP packets between them are skipped; anything else fails the rule. 1 = the barrier holds. */
#define D_NC_GCR_GL2_INV (1u << 14)
#define D_NC_GCR_GL2_WB  (1u << 15)
static int d_nc_bar_before(const uint32_t *in, uint32_t n, uint32_t from, uint32_t run_in)
{
    enum { S_NONE = 0, S_REL, S_WAIT, S_ACQ };
    uint32_t stage = S_NONE, a_lo = 0u, a_hi = 0u, data = 0u;
    for (uint32_t i = from; i < run_in; ) {
        const uint32_t h = in[i], l = plen_at(in, i, n);
        if (!l) return 0;
        if (h == XLAT12_IB_NOP || PT(h) == 2u || PO(h) == OP_NOP) { i += l; continue; }
        const uint32_t op = PO(h);
        if (op == OP_RELEASE_MEM && l == 8u && in[i + 1u] == 0x514u) {
            stage = S_REL; a_lo = in[i + 3u]; a_hi = in[i + 4u]; data = in[i + 5u];
        } else if (stage == S_REL && op == OP_WAIT_REG_MEM && l == 7u && ((in[i + 1u] >> 4) & 1u) && (in[i + 1u] & 7u) == 3u &&
                   in[i + 2u] == a_lo && in[i + 3u] == a_hi && in[i + 4u] == data) {
            stage = S_WAIT;
        } else if (stage == S_WAIT && op == OP_EVENT_WRITE && l == 2u && in[i + 1u] == 0x407u) {
            /* CS_PARTIAL_FLUSH between the wait and the acquire: allowed */
        } else if (stage == S_WAIT && op == OP_ACQUIRE_MEM && l == 8u && (in[i + 7u] & D_NC_GCR_GL2_WB)) {
            stage = S_ACQ;
        } else stage = S_NONE;   /* anything else after the triplet breaks the chain */
        i += l;
    }
    return stage == S_ACQ;
}
static int d_nc_bar_after(const uint32_t *in, uint32_t n, uint32_t from, uint32_t to)
{
    uint32_t k = 0u;
    for (uint32_t i = from; i < to && k < 2u; ) {
        const uint32_t h = in[i], l = plen_at(in, i, n);
        if (!l) return 0;
        if (h == XLAT12_IB_NOP || PT(h) == 2u || PO(h) == OP_NOP) { i += l; continue; }
        if (k == 0u && !(PO(h) == OP_EVENT_WRITE && l == 2u && in[i + 1u] == 0x407u)) return 0;
        if (k == 1u && !(PO(h) == OP_ACQUIRE_MEM && l == 8u && (in[i + 7u] & D_NC_GCR_GL2_INV))) return 0;
        k++; i += l;
    }
    return k == 2u;
}
/* E1: the extent over [from, to) (the window P5 scanned). 0 = proven, *va / *size set; 1 = refused. */
static uint32_t d_nc_extent(const uint32_t *in, uint32_t n, uint32_t from, uint32_t to, uint64_t dccBase, uint64_t *va, uint32_t *size)
{
    uint32_t v[9] = { 0u }, seen = 0u, found = 0u;
    uint64_t fva = 0ull; uint32_t fsz = 0u;
    /* 0 BASE 0x28c60, 1 INFO 0x28c70, 2 ATTRIB 0x28c74, 3 VIEW 0x28c6c, 4 DCC_BASE 0x28c94, 5 ATTRIB2 0x28ec0, 6 ATTRIB3 0x28ee0,
     * 7 BASE_EXT 0x28e40, 8 DCC_BASE_EXT 0x28ea0 */
    static const uint32_t kReg[9] = { 0x28c60u, 0x28c70u, 0x28c74u, 0x28c6cu, 0x28c94u, 0x28ec0u, 0x28ee0u, 0x28e40u, 0x28ea0u };
    for (uint32_t i = from; i < to; ) {
        const uint32_t h = in[i], l = plen_at(in, i, n);
        if (!l) return 1u;
        if (h != XLAT12_IB_NOP && PT(h) == 3u && PO(h) == OP_SET_CONTEXT_REG && l >= 3u) {
            const uint32_t off = in[i + 1u] & 0xFFFFu;
            for (uint32_t k = 0; k + 2u < l; k++) {
                const uint32_t g10 = (0xa000u + off + k) << 2;
                for (uint32_t r = 0; r < 9u; r++) if (kReg[r] == g10) { v[r] = in[i + 2u + k]; seen |= 1u << r; }
            }
            /* a boundary where P5's bind holds with every register the extent needs written in the window (BASE, INFO,
             * ATTRIB, VIEW, DCC_BASE, ATTRIB2, ATTRIB3); a boundary before the last of them is not yet a candidate */
            if ((seen & 0x7Fu) == 0x7Fu && ((v[1] >> 28) & 1u) && ((uint64_t)v[4] << 8) == dccBase) {
                if (((seen >> 7) & 1u) && v[7]) return 1u;                             /* BASE_EXT */
                if (((seen >> 8) & 1u) && v[8]) return 1u;                             /* DCC_BASE_EXT */
                if (v[2] || v[3]) return 1u;                                           /* samples/fragments, slice */
                const uint32_t fmt = (v[1] >> 2) & 0x1Fu, bpp = fmt == 10u ? 4u : fmt == 12u ? 8u : 0u;
                const uint32_t h14 = (v[5] & 0x3FFFu) + 1u, w14 = ((v[5] >> 14) & 0x3FFFu) + 1u, mip = v[5] >> 28;
                const uint32_t depth = v[6] & 0x1FFFu, sw = (v[6] >> 14) & 0x1Fu, rtype = (v[6] >> 24) & 3u;
                if (!bpp || mip || depth || sw != 27u || rtype != 1u) return 1u;
                const uint32_t bw = 128u, bh = bpp == 4u ? 128u : 64u;               /* the 64 KiB 2D block */
                const uint64_t want = (uint64_t)((w14 + bw - 1u) / bw * bw) * (uint64_t)((h14 + bh - 1u) / bh * bh) * bpp;
                const uint64_t base = (uint64_t)v[0] << 8;
                if (!base || base >= dccBase || dccBase - base != want || want > 0xFFFFFFFFull || (want & 3u)) return 1u;
                if (found && (fva != base || fsz != (uint32_t)want)) return 1u;        /* every boundary names one extent */
                found = 1u; fva = base; fsz = (uint32_t)want;
            }
        }
        i += l;
    }
    if (!found) return 1u;
    *va = fva; *size = fsz;
    return 0u;
}
/* E2/E3 at a PROVEN N dispatch in[i..i+l) (d_cs_elide_why answered 0), `e` closed. 1 = the fill replaced N's compute run and
 * the dispatch in the output; 0 = fall back to 57's NOP (counted, nothing written). Not inlined: its locals stay off
 * translate_draw_ex's frame. */
static D_NOINLINE uint32_t d_nclear(xlat12_draw_stats *ds, const DPair *pr, DEmit *e, const uint32_t *in, uint32_t n,
                                    uint32_t i, uint32_t l, uint32_t from, uint32_t to)
{
    /* fix round (b): past XLAT12_NCLEAR_MAX fills in this translation, 57's NOP (the kext's check can then name every fill) */
    if (ds->nc_filled >= XLAT12_NCLEAR_MAX) { ds->nc_ref_max = 1u; return 0u; }
    const uint64_t dccBase = (uint64_t)pr->cs_ud0 | ((uint64_t)(XLAT12_CS_N_UD1 & 0xFFFFu) << 32);
    uint64_t va = 0ull; uint32_t size = 0u;
    if (d_nc_extent(in, n, i + l, to, dccBase, &va, &size)) { ds->nc_ref_extent = 1u; return 0u; }
    /* the run: recorded at its first packet, and re-checked in the OUTPUT - every packet from there to the cursor a compute SET */
    const uint32_t p = pr->nc_run_out;
    if (!pr->nc_run_ok || p > e->n || pr->nc_run_in >= i) { ds->nc_ref_run = 1u; return 0u; }
    /* fix round (a): Apple's own barriers on both sides of N, in its input */
    if (!d_nc_bar_before(in, n, from, pr->nc_run_in) || !d_nc_bar_after(in, n, i + l, to)) { ds->nc_ref_barrier = 1u; return 0u; }
    for (uint32_t j = p; j < e->n; ) {
        const uint32_t lj = plen_at(e->out, j, e->n);
        if (!lj || !d_nc_is_cs_set(&e->out[j], lj)) { ds->nc_ref_run = 1u; return 0u; }
        j += lj;
    }
    const uint32_t k = (size + XLAT12_NCLEAR_MAX_BYTES - 1u) / XLAT12_NCLEAR_MAX_BYTES, need = 7u * k;
    if ((uint64_t)p + need > (uint64_t)i + l || (uint64_t)p + need > e->cap) { ds->nc_ref_room = 1u; return 0u; }
    e->n = p;
    for (uint32_t q = 0; q < k; q++) {
        const uint64_t d = va + (uint64_t)q * XLAT12_NCLEAR_MAX_BYTES;
        const uint32_t b = q + 1u < k ? XLAT12_NCLEAR_MAX_BYTES : size - q * XLAT12_NCLEAR_MAX_BYTES;
        e->out[e->n++] = XLAT12_NCLEAR_HDR; e->out[e->n++] = XLAT12_NCLEAR_CTRL;
        e->out[e->n++] = 0u; e->out[e->n++] = 0u;                                      /* data 0, src_hi 0 */
        e->out[e->n++] = (uint32_t)d; e->out[e->n++] = (uint32_t)(d >> 32);
        e->out[e->n++] = b;                                                             /* COMMAND: BYTE_COUNT only */
    }
    ds->nc_va8[ds->nc_filled] = (uint32_t)(va >> 8); ds->nc_len[ds->nc_filled] = size;   /* < XLAT12_NCLEAR_MAX: checked on entry */
    ds->nc_filled++; ds->nc_bytes += size; ds->nc_pkts += k;
    return 1u;
}
uint32_t xlat12_ib_nclear_check(const uint32_t *out, uint32_t n, const xlat12_draw_stats *ds)
{
    if (!out || !ds) return 1u;
    uint32_t pk = 0u, q = 0u;
    uint64_t want = 0ull, left = 0ull;   /* the recorded fill being matched: next destination, bytes still to cover */
    for (uint32_t i = 0; i < n; ) {
        const uint32_t h = out[i], l = plen_at(out, i, n);
        if (!l) return 1u;
        if (h != XLAT12_IB_NOP && PT(h) == 3u && PO(h) == OP_DMA_DATA) {
            if (!xlat12_ib_nclear_pkt_ok(&out[i], l)) return 1u;
            const uint64_t d = (uint64_t)out[i + 4u] | ((uint64_t)out[i + 5u] << 32);
            if (!left && q < ds->nc_filled && q < XLAT12_NCLEAR_MAX) { want = (uint64_t)ds->nc_va8[q] << 8; left = ds->nc_len[q]; q++; }
            if (!left) return 1u;                                    /* a fill packet no recorded fill accounts for */
            if (d != want || out[i + 6u] > left) return 1u;
            want += out[i + 6u]; left -= out[i + 6u];
            pk++;
        } else if (left) return 1u;                                  /* a recorded fill's packets are contiguous */
        i += l;
    }
    const uint32_t rec = ds->nc_filled < XLAT12_NCLEAR_MAX ? ds->nc_filled : XLAT12_NCLEAR_MAX;
    return (pk == ds->nc_pkts && q == rec && !left) ? 0u : 1u;
}
/* build 0.0.535 item 4: the draw's own CB0 and scissors (xlat12_tex_state), from a SET_CONTEXT_REG write. */
static void d_ts_note(xlat12_tex_state *t, uint32_t g10, uint32_t v)
{
    switch (g10) {
    case 0x28c60u: t->cb0 = v; t->seen |= 1u; break;
    case 0x28e40u: t->cb0_ext = v; t->seen |= 2u; break;
    case 0x28204u: t->win_tl = v; t->seen |= 4u; break;
    case 0x28208u: t->win_br = v; t->seen |= 8u; break;
    case 0x28240u: t->gen_tl = v; t->seen |= 0x10u; break;
    case 0x28244u: t->gen_br = v; t->seen |= 0x20u; break;
    case 0x28250u: t->vp_tl = v; t->seen |= 0x40u; break;
    case 0x28254u: t->vp_br = v; t->seen |= 0x80u; break;
    default: break;
    }
}

/* build 0.0.502: 1 when gfx12 DB_SPI_VRS_CENTER_LOCATION (0x28068) = 0 is to be written NOW, in front
 * of the stream's own gfx12 DB_SHADER_CONTROL (0x2806c, gfx10.3 0x2880c's FIELD_REPACK row) - only with a ring (the same
 * scope as d_rings' fallback), only in region 0 (before the first draw) and only once. d_add then merges the two into ONE
 * SET_CONTEXT_REG: +1 dword where d_rings' own packet costs 3, which is what keeps tight units' deferred records placing
 * (decide44 F77/F54: a 3-dword block write left 100 of the 101 own dwords their four records need, NO_ROOM). */
static int d_vrs_prefollow(const xlat12_draw_extra *ex, const DPair *pr, uint32_t g12)
{
    return g12 == 0x2806cu && ex && ex->ring_va && pr->vrs_state == 0u;
}

/* build 0.0.537 fix round item 3 (xhigh review): 1 when the rest of the barrier's region - p[l, rest), the input
 * from just after the barrier up to the region's draw - holds Apple's buried fence828 packet (a 9-dword NOP whose body is a
 * RELEASE_MEM: C0071000 C0064900, gfx_fence828.h n48_f828_find's own pattern). Converting there would move that packet 8 dwords
 * later, off the offset R1's fence identity requires it at (gfx_memdst.h: the exempt row must sit where Apple's input holds it):
 * the per-draw trailer barrier (EVENT_WRITE 0x16 + the barrier + that NOP) is the case. An unwalkable rest also answers 1. Pure. */
static int d_pws_fence_after(const uint32_t *p, uint32_t l, uint32_t rest)
{
    for (uint32_t i = l; i < rest; ) {
        const uint32_t k = plen_at(p, i, rest);
        if (!k) return 1;
        if (p[i] == 0xC0071000u && i + 1u < rest && p[i + 1u] == 0xC0064900u) return 1;
        i += k;
    }
    return 0;
}

/* build 0.0.537 (xlat12_ib.h XLAT12_EXTRA_PWS, switch 93; ) — ONE ACQUIRE_MEM met by d_region's pass-through
 * branch under the flag. Returns 1 when it emitted our RELEASE_MEM(PWS) + ACQUIRE_MEM(PWS) pair in place of Apple's CB/DB barrier
 * (16 dwords at e->n, the release first); 0 when the caller must copy the packet verbatim, as today: any other shape (counted
 * `pws_other`), or Apple's barrier with no room for the pair - the region after the last draw (`rest` 0: never room), fewer
 * than 16 dwords left at the barrier, a fallback pass (pr->pws bit 0 clear), or (fix round item 3) Apple's buried fence828 packet
 * later in the same region (d_pws_fence_after: the pair would move it; counted `pws_fence` too) - counted `pws_noroom`. The encodings and their derivation
 * are on XLAT12_EXTRA_PWS. Nothing else is read or written. */
static D_NOINLINE int d_pws(xlat12_draw_stats *ds, const DPair *pr, DEmit *e, const uint32_t *p, uint32_t l, uint32_t rest)
{
    if (!xlat12_ib_pws_apple_ok(p, l)) { if (ds->pws_other < 0xFFFFu) ds->pws_other++; return 0; }
    if (ds->pws_seen < 0xFFFFu) ds->pws_seen++;
    const int predraw = rest != 0u;
    if (!(pr->pws & 1u) || !predraw || e->cap - e->n < 16u || d_pws_fence_after(p, l, rest)) {
        if (ds->pws_noroom < 0xFFFFu) ds->pws_noroom++;
        if (!predraw && ds->pws_tail < 0xFFFFu) ds->pws_tail++;
        else if (predraw && (pr->pws & 1u) && e->cap - e->n >= 16u && ds->pws_fence < 0xFFFFu) ds->pws_fence++;
        return 0;
    }
    uint32_t *o = &e->out[e->n];
    o[0] = XLAT12_PWS_REL_HDR; o[1] = XLAT12_PWS_REL_W1;
    for (uint32_t k = 2u; k < 8u; k++) o[k] = 0u;
    o[8] = XLAT12_PWS_ACQ_HDR; o[9] = XLAT12_PWS_ACQ_W1; o[10] = 0xFFFFFFFFu; o[11] = 0x01FFFFFFu;
    o[12] = 0u; o[13] = 0u; o[14] = XLAT12_PWS_ACQ_W6; o[15] = XLAT12_PWS_ACQ_W7;
    e->n += 16u;
    if (ds->pws_conv < 0xFFFFu) ds->pws_conv++;
    return 1;
}

uint32_t xlat12_ib_pws_check(const uint32_t *out, uint32_t n)
{
    uint32_t i = 0, pending = 0;
    if (!out) return 1u;
    while (i < n) {
        const uint32_t h = out[i], l = plen_at(out, i, n);
        if (!l) return 1u;
        if (h == XLAT12_IB_NOP || PT(h) == 2u || PO(h) == OP_NOP) { i += l; continue; }
        const uint32_t op = PO(h);
        const int rel = op == OP_RELEASE_MEM && l >= 2u && (out[i + 1u] & 0x80000000u);
        const int acq = op == OP_ACQUIRE_MEM && l >= 7u && (out[i + 6u] & 0x80000000u);
        if (pending) {   /* the packet right after our release must be our acquire */
            if (!acq || !xlat12_ib_pws_acquire_ok(&out[i], l)) return 1u;
            pending = 0u;
        } else if (acq) {
            return 1u;   /* a PWS acquire with no PWS release directly before it */
        } else if (rel) {
            if (!xlat12_ib_pws_release_ok(&out[i], l)) return 1u;
            pending = 1u;
        }
        i += l;
    }
    return pending;   /* a release at the very end has no acquire */
}

/* build 0.0.539 (xlat12_ib.h XLAT12_PWS_SLOT_*) — d_region's NOP branch at input dword i (a NOP of l dwords): 1 when it is
 * EXACTLY the slot d_region marked after a conversion (the marked dword, re-matched here: SLOT0 SLOT1, 8 dwords) - the caller then
 * emits nothing for it (the room credit, taken only now) and it is counted `pws_slot`; 0 for every other NOP (copied as always). */
static int d_pws_slot_drop(xlat12_draw_stats *ds, const DPair *pr, const uint32_t *in, uint32_t i, uint32_t l)
{
    if (!pr->pws_slot || i != pr->pws_slot) return 0;
    if (!xlat12_ib_pws_slot_pkt(&in[i], l)) return 0;
    if (ds->pws_slot < 0xFFFFu) ds->pws_slot++;
    return 1;
}
