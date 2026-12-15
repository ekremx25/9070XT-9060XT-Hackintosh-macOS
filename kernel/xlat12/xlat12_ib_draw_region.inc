// xlat12_ib_draw_region.inc — part of xlat12_ib.c: translation of the packet region between draws
static uint32_t d_region(const xlat12_draw_profile *pf, const xlat12_draw_extra *ex, xlat12_draw_stats *ds,
                         const uint32_t *in, uint32_t n, uint32_t *out, uint32_t from, uint32_t to, DEmit *e,
                         DPair *pr, DTable *tb)
{
    uint32_t i = from;
    xlat12_unit *const U = d_unit_of(ex);   /* build 0.0.480: NULL unless XLAT12_EXTRA_UNIT */
    while (i < to) {
        const uint32_t h = in[i], l = plen_at(in, i, n);
        ds->err_in_dword = i;
        uint32_t s = 0;
        /* build 0.0.480: a constituent head of the unit lands here (its output dword, and the previous one's feed) */
        if (U && U->cons_seen < U->ncons && i == U->cons_in[U->cons_seen]) d_unit_head(U, e);
        /* build 0.0.535 (XLAT12_EXTRA_NCLEAR): where N's compute run begins in the output. OFF: one test. */
        if (l && ex && (ex->flags & XLAT12_EXTRA_NCLEAR)) d_nc_run_note(pr, &in[i], l, e->n, i);
        if (h == XLAT12_IB_NOP || PT(h) == 2u || PO(h) == OP_NOP) {
            d_close(e);
            /* build 0.0.539 (XLAT12_PWS_SLOT_*): Apple's disabled top-of-pipe wait slot after a CONVERTED barrier - nothing */
            if (d_pws_slot_drop(ds, pr, in, i, l)) { i += l; continue; }
            if (e->cap - e->n < l) { ds->err_op = OP_NOP; return XLAT12_IB_ERR_TOO_LONG; }
            for (uint32_t k = 0; k < l; k++) out[e->n++] = in[i + k];
            i += l; continue;
        }
        const uint32_t op = PO(h);
        ds->err_op = op;
        /* 0.0.390: count, never decide. Reached only for packets OUTSIDE a NOP body, because the NOP
         * branch above copies a NOP whole and continues. Nothing below reads either counter. */
        if (op == OP_WAIT_REG_MEM) ds->r4_waits++;
        else if (op == OP_WRITE_DATA || op == OP_COPY_DATA || op == OP_RELEASE_MEM) ds->r4_memwrites++;
        /* build 0.0.487 (xlat12_ib.h XLAT12_EXTRA_CS_ELIDE, switch 57; COMPUTE-N.md Q6 items 1-2) — THE COMPUTE-N ELIDE,
         * placed AFTER the R4 counters (a dispatch is neither a wait nor a write: r4 is unchanged) and BEFORE the D7 READSET
         * block (an elided dispatch reads nothing, so it sets no XLAT12_RS_WHY_DISPATCH). A PROVEN N dispatch (P2-P5 in
         * d_cs_elide_why) becomes a same-length PACKET3 NOP in place; anything else falls through to today's code, the
         * READSET decline and then IB_ERR_UNLISTED. OFF (the flag unset) this `if` is one test and nothing else. */
        if (op == OP_DISPATCH_DIRECT && ex && (ex->flags & XLAT12_EXTRA_CS_ELIDE)) {
            const uint32_t why = d_cs_elide_why(ex, pr, in, n, i, l, to);
            ds->cs_seen++;
            if (why == 0u) {
                d_close(e);
                /* build 0.0.535 (XLAT12_EXTRA_NCLEAR, switch 91): the zero fill in place of N's compute run and dispatch,
                 * or - not provable here - 57's NOP below, unchanged. */
                if ((ex->flags & XLAT12_EXTRA_NCLEAR) && d_nclear(ds, pr, e, in, n, i, l, from, to)) { ds->cs_elided++; i += l; continue; }
                if (e->cap - e->n < l) return XLAT12_IB_ERR_TOO_LONG;
                out[e->n++] = XLAT12_CS_ELIDE_NOP;
                for (uint32_t k = 1u; k < l; k++) out[e->n++] = 0u;
                ds->cs_elided++;
                i += l; continue;
            }
            if (why == 2u) ds->cs_ref_p2++;
            else if (why == 3u) ds->cs_ref_p3++;
            else if (why == 4u) ds->cs_ref_p4++;
            else ds->cs_ref_p5++;
        }
        /* D7 (D4-PRIME-FIXES.md item 7,  (B)), REVERTED at reviewer item 4 (0.0.442, review of
         * 0.0.441) — DISPATCH_DIRECT/_INDIRECT (0x15/0x16) and the INDIRECT draws (DRAW_INDIRECT/DRAW_INDEX_INDIRECT,
         * 0x24/0x25) still SET the read-set decline bit under READSET (none of the four name their real inputs
         * statically), but the WHOLE TRANSLATION now REFUSES UNLISTED exactly as 0.0.440 had it - it does NOT copy
         * the packet through. 0.0.441's own text here ("so the frame can still commit while the read-set machinery
         * marks itself INCOMPLETE") was wrong: passing a dispatch/indirect-draw packet through is a translation
         * policy change no switch should silently make, and the review found nothing downstream actually reads
         * rs_decl_why to gate a commit on it - only xlat12_ib_draw_verify's own UNLISTED-opcode walk would have
         * caught the copied-through packet AFTER the fact, one rung later than it should refuse. Gated: with
         * READSET off, this branch does not run and the bit is never set - the existing UNLISTED refusal below
         * (unconditional on the opcode) is reached exactly as before this item existed. */
        if ((op == OP_DISPATCH_DIRECT || op == OP_DISPATCH_INDIRECT || op == OP_DRAW_INDIRECT || op == OP_DRAW_INDEX_INDIRECT) &&
            ex && (ex->flags & XLAT12_EXTRA_READSET)) {
            ds->rs_declined = 1u;
            ds->rs_decl_why |= XLAT12_RS_WHY_DISPATCH;
        }
        /* D4-PRIME-FIXES.md item 4 (D4-4),  — REPLACES 0.0.439's INDEX_BASE-only append (R1-MEMDST.md
         * Q6): INDEX_BASE alone names a BASE, not a read - the actual range an indexed draw touches depends on the
         * draw's own offset/count and the bound INDEX_TYPE's element size, which is what DRAW_INDEX_2 and
         * DRAW_INDEX_OFFSET_2 (below, at the draw itself) resolve through `d_rs_range`. This branch only LATCHES the
         * base into the per-segment DPair, exactly as INDEX_BUFFER_SIZE and INDEX_TYPE do beside it - none of the
         * three alone is a read. `ib_base` is INDEX_BASE's own packing: ADDR_LO bit 0 is reserved (masked), ADDR_HI
         * is 16 bits (Mesa's own INDEX_BASE encoding, radv_cmd_buffer.c:6259). */
        else if (op == OP_INDEX_BASE && ex && (ex->flags & XLAT12_EXTRA_READSET) && l >= 3u) {
            pr->ib_base = ((uint64_t)in[i + 1u] & ~(uint64_t)1u) | (((uint64_t)in[i + 2u] & 0xFFFFull) << 32);
        }
        /* D4-PRIME-FIXES.md item 4 (D4-4) — INDEX_BUFFER_SIZE's body: the bound index buffer's own COUNT (not
         * bytes), used to bounds-check DRAW_INDEX_OFFSET_2's offset + count below. */
        else if (op == OP_INDEX_BUFFER_SIZE && ex && (ex->flags & XLAT12_EXTRA_READSET) && l >= 2u) {
            pr->ib_size = in[i + 1u];
        }
        /* D4-PRIME-FIXES.md item 4 (D4-4) — THE DEDICATED INDEX_TYPE PACKET. F48 instead uses SET_UCONFIG_REG_INDEX
         * to dword offset 0x243 (0x20000243) for the same field - captured beside the generic register loop below,
         * where that packet is otherwise processed. `ib_type_seen` distinguishes "never written" from a
         * legitimately-zero (DX_INDEX_16) value; DPair's own zero-init cannot make that distinction by itself. */
        else if (op == OP_INDEX_TYPE && ex && (ex->flags & XLAT12_EXTRA_READSET) && l >= 2u) {
            pr->ib_type = in[i + 1u] & 3u; pr->ib_type_seen = 1u;
        }
        if (op == OP_CONTEXT_CONTROL) {
            if (ctxctl_is_proven(&in[i], l)) {
                d_close(e);
                if (e->cap - e->n < l) return XLAT12_IB_ERR_TOO_LONG;
                for (uint32_t k = 0; k < l; k++) out[e->n++] = in[i + k];
            } else if (l == 3u && in[i + 1] == 0x80000002u && in[i + 2] == 0x80000000u && i + 3u < n &&
                       ctxctl_is_proven(&in[i + 3], plen_at(in, i + 3u, n))) {
                ds->ctxctl_dropped++;                    /* overridden by the proven form in the very next packet */
            } else {
                /* 0.0.306: every OTHER form asks the CP to restore per-context state from the STATE SHADOW in
                 * memory - Apple's shadow, laid out for gfx10 - which would overwrite exactly the gfx12 state d_synth() and
                 * d_rings() have just synthesised. That is the 0x2803c hazard in another shape: a value that is harmless on
                 * its own part and destructive on ours. The five forms a 12-frame census of real SecurityAgent IBs found are
                 *   80000000/80000000 x50 (the proven one, copied above), 80000002/80000000 x23, 80000002/80000002 x6,
                 *   80010002/00000000 x1, 80000002/00000000 x1
                 * and for every one of them we emit the PROVEN form instead: load nothing, shadow nothing, deterministically.
                 * SUSPECTED that this is CORRECT and not merely safe - it changes what the CP restores across a context
                 * switch - and only a hardware run with a translated frame settles it. */
                if (l != 3u) return XLAT12_ERR_MEMLOADED;
                d_close(e);
                if (e->cap - e->n < 3u) return XLAT12_IB_ERR_TOO_LONG;
                out[e->n++] = XLAT12_IB_CTXCTL_HDR;
                out[e->n++] = XLAT12_IB_CTXCTL_DW1;
                out[e->n++] = XLAT12_IB_CTXCTL_DW2;
                ds->ctxctl_neutralised++;
                /* build 0.0.449 item 3 (F4, MIB-A1-PATH.md B2) — a non-proven CONTEXT_CONTROL (this branch:
                 * every form the proven rung above and the "overridden by the very next packet" rung did not
                 * already account for) asks the CP to restore per-context state from Apple's gfx10 shadow, which
                 * this translator does not track - any PS/VS value carried up to this point can no longer be
                 * trusted as "what Apple's stream last wrote". */
                if (ex && (ex->flags & XLAT12_EXTRA_UD_REEMIT)) d_ud_carry_clear(ex->ud_carry);
                /* build 0.0.455 item 2 (F4, 0.0.454 review): the SAME restore invalidates switch 48's
                 * reusable shadow (DTable.sh) exactly as it invalidates the carry - the shadow's redirect is only
                 * as trustworthy as the SGPR state it was placed against, and a non-proven CONTEXT_CONTROL may
                 * have overwritten that state from Apple's untracked gfx10 shadow. `tb` is unconditionally
                 * non-NULL (the caller always passes `&tbl`, zeroed whether or not XLAT12_EXTRA_TABLE_DESC is
                 * set), so this is a plain, always-safe write; nothing reads `sh.valid` unless TABLE_DESC is also
                 * on, and nothing sets XLAT12_EXTRA_TABLE_REUSE without it either. */
                if (tb) tb->sh.valid = 0u;
            }
            i += l; continue;
        }
        /* 0.0.306: LOAD_CONTEXT_REG is DROPPED when every register it names is absent on gfx12, and refused
         * otherwise, naming the register. In 26 packets over 12 real SecurityAgent IBs every one loaded only
         * CB_COLOR0/1_CLEAR_WORD0/1 (or nothing at all) - registers gfx12 does not have, because it does fast clears
         * differently - so the whole packet is state the target part cannot hold and nothing has to be read out of the
         * client's memory. A load that named a register gfx12 DOES have would need its memory read and re-emitted as SET
         * packets; that is not built, and this refuses rather than guessing. Body: addr_lo, addr_hi, then (dword offset,
         * count) pairs against the context base 0xa000. */
        if (op == OP_LOAD_CONTEXT_REG) {
            if (l < 4u || ((l - 3u) & 1u) != 0u) { ds->err_op = op; return XLAT12_ERR_MEMLOADED; }
            for (uint32_t k = i + 3u; k + 1u < i + l; k += 2u) {
                const uint32_t off = in[k] & 0xFFFFu, cnt2 = in[k + 1u];
                if (cnt2 > 0x4000u) { ds->err_op = op; return XLAT12_ERR_MEMLOADED; }
                for (uint32_t j = 0; j < cnt2; j++) {
                    const uint32_t g10 = (0xa000u + off + j) << 2;
                    uint32_t t12 = 0, cls = XLAT12_CLS_UNKNOWN;
                    if (!xlat12_lookup(g10, &t12, &cls) || cls != XLAT12_CLS_ABSENT) {
                        ds->err_reg = g10; ds->err_op = op; return XLAT12_ERR_MEMLOADED;
                    }
                }
            }
            ds->memloaded_dropped++;
            i += l; continue;
        }
        if (is_memloaded(op)) return XLAT12_ERR_MEMLOADED;
        if (op == OP_DMA_DATA) {
            if (l == 7u && in[i + 1] == 0x60200001u && in[i + 4] == 0u && in[i + 5] == 0u) {
                ds->prefetch_nopped++; i += l; continue;   /* prefetch_parser, dst_nowhere: reads, writes nothing */
            }
            return XLAT12_IB_ERR_UNLISTED;
        }
        if (op == OP_WRITE_DATA || op == OP_WAIT_REG_MEM || op == OP_COPY_DATA) {
            if (!operand_ok(&in[i], l)) return XLAT12_IB_ERR_REG_OPERAND;
            /* build 0.0.449 item 2 (F2, review of 0.0.448) — THE REGISTER-WRITE HOLE, AS A REFUSAL. Not
             * gated: runs whatever the switches say, like every other refusal-direction rung in this function.
             * 0.0.448 CLEARED the seen bit instead of refusing (which could turn a 0.0.447 REDIRECTED refusal
             * into a silent admission with different bytes - the review's own finding) and its own decoding was
             * off by one; REPLACED here.
             *
             * WRITE_DATA (op 0x37): a register-destination form (DST_SEL [11:8] == 0, CONFIRMED field position -
             * gfx_dep.h's own citation, matching operand_ok above) is header, control, address, address-hi, THEN
             * data (CONFIRMED against Apple's own writeWriteData1RegCmdPacket disassembly, display_pipe_guard.h:
             * dw0 header, dw1 control, dw2 register dword offset, dw3 0 [address-hi, unused for a register
             * destination but still PRESENT], dw4 value) - so ndata = l - 4, NOT l - 3 as 0.0.448 had it.
             * WR_ONE_ADDR (bit 16 of the control dword, the SAME disassembly) writes the SAME register `ndata`
             * times; without it, p[2]..p[2]+ndata-1 are consecutive registers (auto-increment) - checked by
             * RANGE OVERLAP (d_ud_range_hits), not a per-dword loop, so there is NO CAP (0.0.448's 64-dword cap
             * could miss a longer write that ran into the range from below).
             *
             * COPY_DATA (op 0x40): a register-destination form (DST_SEL [11:8] == 0) writes ONE register at
             * p[4], or TWO (p[4], p[4]+1) when COUNT_SEL (bit 16, the standard PM4 field position) selects a
             * 64-bit copy - SUSPECTED, not independently confirmed against a real Apple COPY_DATA build site the
             * way WRITE_DATA's WR_ONE_ADDR is; harmless either way, since refusing on it only ever WIDENS a
             * refusal, never narrows one.
             *
             * WAIT_REG_MEM (op 0x3C), CORRECTED (build 0.0.451 item 4, S2, review of 0.0.450): operand_ok's
             * own "wr_wait_wr_reg" form - OPERATION bits [7:6] of the control dword == 1, register space (MEM_SPACE
             * bits [5:4] != 1). CONFIRMED against the vendored Linux source (re/linux-amdgpu/gfx_v12_0.c):
             * gfx_v12_0_ring_emit_reg_write_reg_wait(ring, reg0, reg1, ref, mask) at line 4739 calls
             * gfx_v12_0_wait_reg_mem(ring, usepfp, mem_space=0, opt=1, addr0=reg0, addr1=reg1, ref, mask, 0x20) at
             * line 4745, and gfx_v12_0_wait_reg_mem (line 430) writes addr0 to dword2 (our p[2]) and addr1 to
             * dword3 (our p[3]) via PACKET3(WAIT_REG_MEM, 5) - the function's OWN NAME says which role each plays:
             * reg0/p[2] is WRITTEN (with `ref`, once the wait condition on reg1/p[3] is met), and reg1/p[3] is the
             * one WAITED ON (polled, never written). The PREVIOUS comment here had this backwards (named p[3] as
             * the write target) and the dedicated check below matched that error, checking only p[3] via
             * xlat12_ud_range_hits and never p[2] with it - operand_ok's OWN p[2] check (`reg_identical`, a
             * single-register IDENTICAL-class lookup, not the range check) already happened to refuse a PS/VS p[2]
             * before this code is ever reached, so the practical gap was narrow, but the dedicated RANGE check
             * belongs on the register this packet ACTUALLY writes, not the one it merely polls. Checked below:
             * both p[2] and p[3], regardless of which the hardware treats as which - the brief's own instruction. */
            if (op == OP_WRITE_DATA && ((in[i + 1] >> 8) & 0xFu) == 0u) {
                const uint32_t oneAddr = (in[i + 1] >> 16) & 1u;
                const uint32_t ndata = l - 4u;   /* operand_ok already proved l >= 4 for WRITE_DATA; may be 0 */
                if (ndata) {
                    const uint32_t first = in[i + 2u];
                    const uint32_t last = oneAddr ? first : first + ndata - 1u;
                    if (xlat12_ud_range_hits(first, last)) return XLAT12_IB_ERR_REG_OPERAND;
                }
            } else if (op == OP_COPY_DATA && ((in[i + 1] >> 8) & 0xFu) == 0u) {
                const uint32_t wide = (in[i + 1] >> 16) & 1u;
                const uint32_t first = in[i + 4u];
                if (xlat12_ud_range_hits(first, wide ? first + 1u : first)) return XLAT12_IB_ERR_REG_OPERAND;
            } else if (op == OP_WAIT_REG_MEM && ((in[i + 1] >> 4) & 3u) != 1u && ((in[i + 1] >> 6) & 3u) == 1u) {
                // p[2] (reg0) is the register this operation WRITES; p[3] (reg1) is the one it polls - both checked
                // (see the banner above): a hit on EITHER refuses.
                if (xlat12_ud_range_hits(in[i + 2u], in[i + 2u]) || xlat12_ud_range_hits(in[i + 3u], in[i + 3u]))
                    return XLAT12_IB_ERR_REG_OPERAND;
            }
            /* build 0.0.487 (P2): a register write into the compute block is state this translation did not prove. */
            if (ex && (ex->flags & XLAT12_EXTRA_CS_ELIDE)) d_cs_forget(pr, &in[i], l);
            d_close(e);
            if (e->cap - e->n < l) return XLAT12_IB_ERR_TOO_LONG;
            for (uint32_t k = 0; k < l; k++) out[e->n++] = in[i + k];
            i += l; continue;
        }
        if (op == OP_SET_CONTEXT_REG || op == OP_SET_SH_REG || op == OP_SET_UCONFIG_REG) {
            const uint32_t base = d_base(op), off = in[i + 1] & 0xFFFFu, flags = PF(h);
            int anyStages = 0;
            d_close(e);
            for (uint32_t k = 0; k + 2u < l; k++) {
                const uint32_t g10 = (base + off + k) << 2;
                uint32_t g12 = 0, v12 = 0; int emit = 0, st = 0;
                if ((s = d_pair_note(pf, ex, ds, pr, g10, in[i + 2u + k])) != 0u) return s;
                /* build 0.0.448 item 1 (MIB-A1-PATH.md Q1 B2): recorded UNCONDITIONALLY, "whether or not it
                 * is emitted" - unlike d_ud_note/d_vsud_note below, which only run inside `if (emit)`. build
                 * 0.0.449 item 1 (F1): the carry is caller-owned (`ex->ud_carry`); gated on the flag so a caller
                 * without UD_REEMIT set never has this struct dereferenced, whatever `ex->ud_carry` holds. */
                if (ex && (ex->flags & XLAT12_EXTRA_UD_REEMIT)) d_ud_carry_note(ex->ud_carry, g10, in[i + 2u + k]);
                /* build 0.0.487 (P2): the compute state THIS translation writes, by the raw input value. */
                if (op == OP_SET_SH_REG && ex && (ex->flags & XLAT12_EXTRA_CS_ELIDE)) d_cs_note(pr, g10, in[i + 2u + k]);
                /* build 0.0.535 item 4: the draw's own CB0 and scissors, for the T# observer's caller (read-only). */
                if (op == OP_SET_CONTEXT_REG && ex && ex->tex_state) d_ts_note(ex->tex_state, g10, in[i + 2u + k]);
                /* D4-PRIME-FIXES.md item 4 (D4-4),  — INDEX_TYPE VIA SET_UCONFIG_REG. F48 sets
                 * VGT_INDEX_TYPE this way (0x20000243 through the _INDEX form below, not this plain form; kept here
                 * too for a stream that sets it without an index register). A READ of what the stream declares, not
                 * a translation - captured from the RAW input dword regardless of whether the register emits. */
                if (op == OP_SET_UCONFIG_REG && ex && (ex->flags & XLAT12_EXTRA_READSET) && off + k == 0x243u) {
                    pr->ib_type = in[i + 2u + k] & 3u; pr->ib_type_seen = 1u;
                }
                /* build 0.0.536 (XLAT12_EXTRA_RECT2D): VGT_PRIMITIVE_TYPE (dword 0x242 of the uconfig base), recorded always */
                if (op == OP_SET_UCONFIG_REG && off + k == 0x242u)
                    pr->r2d = (pr->r2d & ~0x13Fu) | (in[i + 2u + k] & 0x3Fu) | XLAT12_R2D_PRIM_SEEN;
                if ((s = d_reg(d_pf(pf, pr), ex, ds, g10, in[i + 2u + k], &g12, &v12, &emit, &st)) != 0u) return s;
                /* build 0.0.536 (XLAT12_EXTRA_RECT2D): the VGT_GS_OUT_PRIM_TYPE value this translation emits, recorded always */
                if (emit && g12 == 0x30998u) pr->r2d = (pr->r2d & 0xFFFFu) | ((v12 & 0xFFu) << 16) | XLAT12_R2D_GSO_SEEN;
                /* build 0.0.453 item 1 (Fix E): RSRC2_PS is recorded UNCONDITIONALLY, like d_pair_note above -
                 * d_reg always emits this register (case 0xb02cu), but the note must not depend on that staying true. */
                if (g10 == 0xb02cu) { pr->ps_usg = ds->ps_user_sgpr; pr->ps_usg_seen = 1u; }
                if (emit) {
                    /* build 0.0.480: inside a unit, no later packet may rewrite what the extra block wrote */
                    if (U && d_unit_blockreg(U, out, g12)) { ds->err_reg = g10; ds->err_op = XLAT12_UNIT_BLOCK_REWRITE; return XLAT12_IB_ERR_DRAW_SHAPE; }
                    /* build 0.0.502: DB_SPI_VRS_CENTER_LOCATION = 0 as the first value of the packet that carries the stream's
                     * own region-0 DB_SHADER_CONTROL (the two are contiguous on gfx12: 0x28068, 0x2806c) - 1 dword, not a 3-dword
                     * packet in the extra block. d_vrs_prefollow says when; d_rings covers the region 0 in which it never fires. */
                    if (d_vrs_prefollow(ex, pr, g12)) {
                        if ((s = d_add(e, XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION, flags, 0u)) != 0u) { ds->err_reg = g10; return s == XLAT12_ERR_CAPACITY ? XLAT12_IB_ERR_TOO_LONG : s; }
                        pr->vrs_state = XLAT12_VRS_PREFOLLOW;
                    }
                    if ((s = d_add(e, g12, flags, v12)) != 0u) { ds->err_reg = g10; return s == XLAT12_ERR_CAPACITY ? XLAT12_IB_ERR_TOO_LONG : s; }
                    ds->regs_emitted++;
                    if (op == OP_SET_SH_REG && g12 == g10) d_ud_note(pr, g10, e->n - 1u);   /*: where this value landed */
                    if (op == OP_SET_SH_REG) d_vsud_note(pr, g10, e->n - 1u);   /* cond 4: the VS half, by gfx10 address */
                    d_ptr_note(pr, g12, e->n - 1u);   /* */
                    if (U && d_unit_hs_note(U, g12, e->n - 1u)) { ds->err_reg = g10; ds->err_op = XLAT12_UNIT_HS_OVER; return XLAT12_IB_ERR_DRAW_SHAPE; }
                    uint32_t f12 = 0, fv = 0;   /* 0.0.220: the raster/CB delta's follow-on write, in the same packet */
                    if (ex && (ex->flags & XLAT12_EXTRA_RASTER) && d_follow(g10, in[i + 2u + k], &f12, &fv)) {
                        if ((s = d_add(e, f12, flags, fv)) != 0u) { ds->err_reg = g10; return s == XLAT12_ERR_CAPACITY ? XLAT12_IB_ERR_TOO_LONG : s; }
                        ds->raster_follow++;
                        if (g10 == 0x28c6cu) ds->raster_follow_view++; else ds->raster_follow_attrib++;   /* */
                    }
                    /* 0.0.389: PA_SC_HISZ_CONTROL beside PA_SC_HIZ_INFO. No flag: see d_hisz_follow. */
                    if (d_hisz_follow(g12, &f12, &fv)) {
                        if ((s = d_add(e, f12, flags, fv)) != 0u) { ds->err_reg = g10; return s == XLAT12_ERR_CAPACITY ? XLAT12_IB_ERR_TOO_LONG : s; }
                        ds->hisz_control++;
                    }
                }
                anyStages |= st;
            }
            d_close(e);
            /* 0.0.409: with XLAT12_EXTRA_PAIR_PRE the pair is already resolved by d_pair_pre(), so the
             * synthesised NGG state is built from the bound program; OFF (and any caller without the flag) passes `pf`
             * exactly as 0.0.408 did, byte for byte. */
            {
                const xlat12_draw_profile *spf = (ex && (ex->flags & XLAT12_EXTRA_PAIR_PRE)) ? d_pf(pf, pr) : pf;
                if (anyStages && (s = d_synth(spf, ex, e, ds)) != 0u) return s == XLAT12_ERR_CAPACITY ? XLAT12_IB_ERR_TOO_LONG : s;
            }
            i += l; continue;
        }
        if (op == OP_SET_SH_REG_INDEX || op == OP_SET_UCONFIG_REG_INDEX) {
            const uint32_t base = d_base(op), off = in[i + 1] & 0xFFFFu, idx = in[i + 1] >> 28, flags = PF(h);
            if (in[i + 1] & 0x0FFF0000u) return XLAT12_ERR_BAD_INDEX;
            for (uint32_t k = 0; k + 2u < l; k++) {
                const uint32_t g10 = (base + off + k) << 2;
                uint32_t g12 = 0, v12 = 0; int emit = 0, st = 0;
                if ((s = d_pair_note(pf, ex, ds, pr, g10, in[i + 2u + k])) != 0u) return s;
                /* build 0.0.448 item 1 (MIB-A1-PATH.md Q1 B2): the SET_SH_REG_INDEX / SET_UCONFIG_REG_INDEX
                 * form gets the SAME unconditional carry as the plain form above, gated the same way (item 1,
                 * build 0.0.449 F1). */
                if (ex && (ex->flags & XLAT12_EXTRA_UD_REEMIT)) d_ud_carry_note(ex->ud_carry, g10, in[i + 2u + k]);
                /* build 0.0.487 (P2): the SAME note for the _INDEX form. */
                if (op == OP_SET_SH_REG_INDEX && ex && (ex->flags & XLAT12_EXTRA_CS_ELIDE)) d_cs_note(pr, g10, in[i + 2u + k]);
                /* D4-PRIME-FIXES.md item 4 (D4-4),  — INDEX_TYPE VIA SET_UCONFIG_REG_INDEX: F48's OWN
                 * form (0x20000243: op 0x7A, dword offset 0x243, index 2). Captured from the RAW input dword. */
                if (op == OP_SET_UCONFIG_REG_INDEX && ex && (ex->flags & XLAT12_EXTRA_READSET) && off + k == 0x243u) {
                    pr->ib_type = in[i + 2u + k] & 3u; pr->ib_type_seen = 1u;
                }
                /* build 0.0.536 (XLAT12_EXTRA_RECT2D): VGT_PRIMITIVE_TYPE through the _INDEX form too, recorded always */
                if (op == OP_SET_UCONFIG_REG_INDEX && off + k == 0x242u)
                    pr->r2d = (pr->r2d & ~0x13Fu) | (in[i + 2u + k] & 0x3Fu) | XLAT12_R2D_PRIM_SEEN;
                if ((s = d_reg(d_pf(pf, pr), ex, ds, g10, in[i + 2u + k], &g12, &v12, &emit, &st)) != 0u) return s;
                if (st) return XLAT12_IB_ERR_DRAW_SHAPE;          /* VGT_SHADER_STAGES_EN is never an index write */
                /* build 0.0.453 item 1 (Fix E): the SAME unconditional RSRC2_PS note as the plain form above. */
                if (g10 == 0xb02cu) { pr->ps_usg = ds->ps_user_sgpr; pr->ps_usg_seen = 1u; }
                if (emit) {
                    if (U && d_unit_blockreg(U, out, g12)) { ds->err_reg = g10; ds->err_op = XLAT12_UNIT_BLOCK_REWRITE; return XLAT12_IB_ERR_DRAW_SHAPE; }   /* build 0.0.480 */
                    if ((s = d_add_index(e, op, idx, g12, flags, v12)) != 0u) { ds->err_reg = g10; return s == XLAT12_ERR_CAPACITY ? XLAT12_IB_ERR_TOO_LONG : s; }
                    ds->regs_emitted++;
                    if (op == OP_SET_SH_REG_INDEX && g12 == g10) d_ud_note(pr, g10, e->n - 1u);   /* */
                    if (op == OP_SET_SH_REG_INDEX) d_vsud_note(pr, g10, e->n - 1u);   /* cond 4 */
                    d_ptr_note(pr, g12, e->n - 1u);   /* */
                    if (U && d_unit_hs_note(U, g12, e->n - 1u)) { ds->err_reg = g10; ds->err_op = XLAT12_UNIT_HS_OVER; return XLAT12_IB_ERR_DRAW_SHAPE; }   /* build 0.0.480 */
                }
            }
            i += l; continue;
        }
        if (is_passthrough(op) && !is_draw(op) && op != OP_DISPATCH_DIRECT) {
            d_close(e);
            /* build 0.0.537 (xlat12_ib.h XLAT12_EXTRA_PWS, switch 93): Apple's CB/DB barrier becomes our RELEASE_MEM(PWS) +
             * ACQUIRE_MEM(PWS) in place, only in a region that ends at a draw (to < n) with 16 dwords left; else the verbatim copy
             * below, counted. Every other ACQUIRE_MEM shape is counted and copied as today. OFF: one test. */
            if (op == OP_ACQUIRE_MEM && pr->pws && d_pws(ds, pr, e, &in[i], l, to < n ? to - i : 0u)) {
                /* build 0.0.539 (XLAT12_PWS_SLOT_*): only after the conversion, only a slot inside this region - marked here,
                 * dropped by the NOP branch 10 dwords on (after this barrier's EVENT_WRITE 0xE, copied as always) */
                if (xlat12_ib_pws_slot_at(&in[i], to - i)) pr->pws_slot = i + 10u;
                i += l; continue;
            }
            if (e->cap - e->n < l) return XLAT12_IB_ERR_TOO_LONG;
            for (uint32_t k = 0; k < l; k++) out[e->n++] = in[i + k];
            i += l; continue;
        }
        return XLAT12_IB_ERR_UNLISTED;                         /* COND_EXEC, nested IB, dispatches, anything else */
    }
    pr->pws_slot = 0u;   /* build 0.0.539: a slot is marked and dropped inside one region, never carried to the next */
    return 0;
}
