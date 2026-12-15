/* xlat12_ib - IB-level driver around xlat12_translate. Contract: xlat12_ib.h. */
#include "xlat12_ib.h"
/* The two control streams below are captured Apple IBs and are NOT in the public tree. Without
 * -DXLAT12_APPLE_FIXTURES (and tests/fixture_r30_blit_ib.h, tests/fixture_r44_drawinj.h) the self-tests
 * return an incomplete result, which every caller treats as a failure and REFUSES. */
#ifdef XLAT12_APPLE_FIXTURES
#include "tests/fixture_r30_blit_ib.h"   /* Apple's real blit IB, the self-test control */
#include "tests/fixture_r44_drawinj.h"   /* Apple's real drawinj render stream, the draw control */
#endif
/* 0.0.224: our programs by exact code identity (tools/gfx-shader-ids.py).
 *: XLAT12_SHADER_IDS_HEADER is an OFFLINE-ONLY compile-time switch. Undefined - the kext build
 * and every existing test - it is exactly the shipped table below. tools/m4-xlat/replay.c compiles a SECOND copy of this
 * file with it naming xlat12_shader_ids_candidates.h (the shipped rows followed by rows not yet reviewed), so a candidate
 * row can be judged by the kext's own matcher over captured frames without the kext ever holding it. */
#ifdef XLAT12_SHADER_IDS_HEADER
#include XLAT12_SHADER_IDS_HEADER
#else
#include "xlat12_shader_ids.h"
#endif
#include "xlat12_desc.h"                   /* 0.0.232: gfx10.3 -> gfx12 image and sampler descriptors (tools/gen-desc-xlat.py) */
#include "xlat12_shader_desc.h"            /*: which identities read a client descriptor (tools/gfx-shader-desc.py) */
#include "xlat12_readset.h"                /* D4' (an internal design note item 2): GENERATED read-set rows, tools/gfx-readset.py */
#include "xlat12_scissor.h"                /* build 0.0.499: gfx12 scissor BR is INCLUSIVE - d_scissor */

#define PT(h)   (((h) >> 30) & 3u)
#define PC(h)   (((h) >> 16) & 0x3FFFu)
#define PO(h)   (((h) >> 8) & 0xFFu)
#define PF(h)   ((h) & 0xFFu)

/* opcodes: Mesa src/amd/common/sid.h @4519cc56 */
enum {
    OP_NOP = 0x10, OP_SET_BASE = 0x11, OP_CLEAR_STATE = 0x12, OP_INDEX_BUFFER_SIZE = 0x13,
    OP_DISPATCH_DIRECT = 0x15,
    OP_DISPATCH_INDIRECT = 0x16, OP_COND_EXEC = 0x22, OP_DRAW_INDIRECT = 0x24,
    OP_DRAW_INDEX_INDIRECT = 0x25, OP_DRAW_INDEX_2 = 0x27, OP_CONTEXT_CONTROL = 0x28,
    OP_INDEX_BASE = 0x26, OP_INDEX_TYPE = 0x2A, OP_DRAW_INDEX_AUTO = 0x2D, OP_NUM_INSTANCES = 0x2F,
    OP_DRAW_INDEX_OFFSET_2 = 0x35, OP_WRITE_DATA = 0x37, OP_WAIT_REG_MEM = 0x3C,
    OP_INDIRECT_BUFFER = 0x3F, OP_COPY_DATA = 0x40, OP_PFP_SYNC_ME = 0x42, OP_EVENT_WRITE = 0x46,
    OP_EVENT_WRITE_EOP = 0x47, OP_RELEASE_MEM = 0x49, OP_DMA_DATA = 0x50, OP_ACQUIRE_MEM = 0x58,
    OP_LOAD_UCONFIG_REG = 0x5E, OP_LOAD_SH_REG = 0x5F, OP_LOAD_CONFIG_REG = 0x60,
    OP_LOAD_CONTEXT_REG = 0x61, OP_LOAD_SH_REG_INDEX = 0x63, OP_SET_CONFIG_REG = 0x68,
    OP_SET_CONTEXT_REG = 0x69, OP_SET_SH_REG = 0x76, OP_SET_UCONFIG_REG = 0x79,
    OP_SET_UCONFIG_REG_INDEX = 0x7A, OP_SET_SH_REG_INDEX = 0x9B, OP_LOAD_CONTEXT_REG_INDEX = 0x9F
};

static int is_memloaded(uint32_t op)
{
    return op == OP_CLEAR_STATE || op == OP_LOAD_UCONFIG_REG || op == OP_LOAD_SH_REG ||
           op == OP_LOAD_CONFIG_REG || op == OP_LOAD_CONTEXT_REG || op == OP_LOAD_SH_REG_INDEX ||
           op == OP_LOAD_CONTEXT_REG_INDEX;
}

static int is_set(uint32_t op)
{
    return op == OP_SET_CONTEXT_REG || op == OP_SET_SH_REG || op == OP_SET_UCONFIG_REG ||
           op == OP_SET_SH_REG_INDEX || op == OP_SET_UCONFIG_REG_INDEX;
}

static int is_draw(uint32_t op)
{
    return op == OP_DRAW_INDEX_AUTO || op == OP_DRAW_INDEX_2 || op == OP_DRAW_INDEX_OFFSET_2 ||
           op == OP_DRAW_INDIRECT || op == OP_DRAW_INDEX_INDIRECT;
}

/* Packets copied verbatim by translate (proven in the blit IB, or draw bookkeeping). */
static int is_passthrough(uint32_t op)
{
    return op == OP_RELEASE_MEM || op == OP_ACQUIRE_MEM || op == OP_EVENT_WRITE ||
           op == OP_EVENT_WRITE_EOP || op == OP_DISPATCH_DIRECT || op == OP_DRAW_INDEX_AUTO ||
           op == OP_DRAW_INDEX_2 || op == OP_DRAW_INDEX_OFFSET_2 || op == OP_NUM_INSTANCES ||
           op == OP_INDEX_TYPE || op == OP_PFP_SYNC_ME || op == OP_SET_BASE ||
           /* 0.0.307: INDEX_BASE and INDEX_BUFFER_SIZE. These are the "four unlisted opcodes per frame"
            * the census counted - 20 of each over 12 real SecurityAgent IBs, about two of each per frame. Neither carries
            * anything register-mapped: INDEX_BASE's body is the index buffer's CLIENT VA (addr_lo, addr_hi, observed
            * `00001000 00000004` = 0x400001000) and INDEX_BUFFER_SIZE's is one dword of index count (observed 0x204).
            * Both exist unchanged on gfx12 - RADV emits them with no generation guard at all
            * (re/graphics/src/mesa/src/amd/vulkan/radv_cmd_buffer.c:6259 and :6263) - and DRAW_INDEX_2, which is ALREADY
            * pass-through here, is meaningless without them. Excluding them was the same family of oversight as the
            * user-data windows stopping at 11: an allow-list that never met a real client frame. */
           op == OP_INDEX_BASE || op == OP_INDEX_BUFFER_SIZE;
}

/* Compute SH register offsets (from the 0x2c00 PM4 base) Apple's blit IB programs and r38/r39
 * executed untranslated on gfx12 (r30 vmib dump). */
static int cs_offset_proven(uint32_t off)
{
    return (off >= 0x204u && off <= 0x209u) || off == 0x20cu || off == 0x20du || off == 0x212u ||
           off == 0x213u || (off >= 0x215u && off <= 0x21au) || (off >= 0x222u && off <= 0x228u) ||
           off == 0x22au || (off >= 0x240u && off <= 0x247u);
}

/* Packet length in dwords at in[i] (0xFFFF1000 and TYPE2 are one dword), or 0 if not a packet. */
static uint32_t plen_at(const uint32_t *in, uint32_t i, uint32_t n)
{
    const uint32_t h = in[i];
    if (h == XLAT12_IB_NOP) return 1u;
    if (PT(h) == 2u) return 1u;
    if (PT(h) != 3u) return 0u;
    const uint32_t len = PC(h) + 2u;
    return ((uint64_t)i + len <= (uint64_t)n) ? len : 0u;
}

static int reg_identical(uint32_t dword_index)
{
    uint32_t g12 = 0, cls = 0;
    if (dword_index > 0x3FFFFFFFu) return 0;
    return xlat12_lookup(dword_index << 2, &g12, &cls) && cls == XLAT12_CLS_IDENTICAL;
}

/* 1 when a compute-typed SET_SH_REG / SET_SH_REG_INDEX covers only proven offsets. */
static int cs_set_proven(const uint32_t *p, uint32_t len)
{
    const uint32_t h = p[0], op = PO(h);
    if (!(PF(h) & 2u) || (op != OP_SET_SH_REG && op != OP_SET_SH_REG_INDEX) || len < 3u) return 0;
    const uint32_t off = p[1] & 0xFFFFu;
    if (op == OP_SET_SH_REG_INDEX && (((p[1] >> 28) & 0xFu) != 3u || (p[1] & 0x0FFF0000u))) return 0;
    for (uint32_t k = 0; k < len - 2u; k++)
        if (!cs_offset_proven(off + k)) return 0;
    return 1;
}

static int ctxctl_is_proven(const uint32_t *p, uint32_t len)
{
    return len == 3u && p[0] == XLAT12_IB_CTXCTL_HDR && p[1] == XLAT12_IB_CTXCTL_DW1 &&
           p[2] == XLAT12_IB_CTXCTL_DW2;
}

/* Register-operand check for WRITE_DATA / WAIT_REG_MEM / COPY_DATA: 1 = acceptable as is. */
static int operand_ok(const uint32_t *p, uint32_t len)
{
    const uint32_t op = PO(p[0]);
    if (op == OP_WRITE_DATA) {
        if (len < 4u) return 0;
        if (((p[1] >> 8) & 0xFu) != 0u) return 1;               /* memory destination */
        return reg_identical(p[2]);
    }
    if (op == OP_WAIT_REG_MEM) {
        if (len < 7u) return 0;
        if (((p[1] >> 4) & 3u) == 1u) return 1;                 /* memory space */
        if (!reg_identical(p[2])) return 0;
        if (((p[1] >> 6) & 3u) == 1u && !reg_identical(p[3])) return 0;   /* wr_wait_wr_reg */
        return 1;
    }
    if (op == OP_COPY_DATA) {
        if (len < 6u) return 0;
        if ((p[1] & 0xFu) == 0u && !reg_identical(p[2])) return 0;
        if (((p[1] >> 8) & 0xFu) == 0u && !reg_identical(p[4])) return 0;
        return 1;
    }
    return 1;
}

uint32_t xlat12_ib_walk(const uint32_t *in, uint32_t n)
{
    uint32_t i = 0;
    if (!in) return 0;
    while (i < n) {
        const uint32_t l = plen_at(in, i, n);
        if (!l) break;
        i += l;
    }
    return i;
}

static void count_set_regs(const uint32_t *p, uint32_t len, xlat12_ib_census *c)
{
    const uint32_t op = PO(p[0]);
    uint32_t base = 0;
    switch (op) {
    case OP_SET_CONTEXT_REG:       base = 0xa000u; break;
    case OP_SET_SH_REG:
    case OP_SET_SH_REG_INDEX:      base = 0x2c00u; break;
    case OP_SET_UCONFIG_REG:
    case OP_SET_UCONFIG_REG_INDEX: base = 0xc000u; break;
    default: return;
    }
    if (cs_set_proven(p, len)) { c->cs_proven_regs += len - 2u; c->regs += len - 2u; return; }
    const uint32_t off = p[1] & 0xFFFFu;
    for (uint32_t k = 0; k + 2u < len; k++) {
        const uint32_t addr = (base + off + k) << 2;
        uint32_t g12 = 0, cls = XLAT12_CLS_UNKNOWN;
        if (!xlat12_lookup(addr, &g12, &cls)) cls = XLAT12_CLS_UNKNOWN;
        if (cls > XLAT12_CLS_MAX) cls = XLAT12_CLS_UNKNOWN;   /* 0.0.389: MAX is REUSED, which has its own bucket */
        c->reg_cls[cls]++;
        c->regs++;
        if (cls == XLAT12_CLS_UNKNOWN && !c->first_unknown_reg) c->first_unknown_reg = addr;
    }
}

void xlat12_ib_census_run(const uint32_t *in, uint32_t n, xlat12_ib_census *c)
{
    if (!c) return;
    for (uint32_t k = 0; k < sizeof *c / sizeof(uint32_t); k++) ((uint32_t *)c)[k] = 0;
    c->first_unlisted_op = 0xFFFFFFFFu;
    c->first_memloaded_op = 0xFFFFFFFFu;
    if (!in) return;
    uint32_t i = 0, lastWasNop = 0;
    c->first_is_ctxctl = (n >= 1u && PT(in[0]) == 3u && PO(in[0]) == OP_CONTEXT_CONTROL);
    while (i < n) {
        const uint32_t l = plen_at(in, i, n);
        if (!l) break;
        const uint32_t h = in[i];
        c->packets++;
        if (h == XLAT12_IB_NOP || PT(h) == 2u) {
            lastWasNop = 1;
        } else {
            const uint32_t op = PO(h);
            lastWasNop = (op == OP_NOP);
            if (op == OP_NOP) {
            } else if (op == OP_CONTEXT_CONTROL) {
                if (ctxctl_is_proven(&in[i], l)) c->ctxctl_proven++;
                else { c->ctxctl_other++; if (c->first_memloaded_op == 0xFFFFFFFFu) c->first_memloaded_op = op; }
            } else if (is_memloaded(op)) {
                if (op == OP_CLEAR_STATE) c->clear_state++; else c->load_reg++;
                if (c->first_memloaded_op == 0xFFFFFFFFu) c->first_memloaded_op = op;
            } else if (is_set(op)) {
                if (op == OP_SET_CONTEXT_REG) c->set_ctx++;
                else if (op == OP_SET_UCONFIG_REG) c->set_ucfg++;
                else if (op == OP_SET_SH_REG) { if (PF(h) & 2u) c->set_sh_cs++; else c->set_sh_gfx++; }
                else c->set_index++;
                count_set_regs(&in[i], l, c);
            } else if (op == OP_COND_EXEC) {
                c->cond_exec++;
            } else if (op == OP_INDIRECT_BUFFER) {
                c->nested_ib++;
            } else if (op == OP_DMA_DATA) {
                c->dma_data++;
            } else if (op == OP_WRITE_DATA || op == OP_WAIT_REG_MEM || op == OP_COPY_DATA) {
                if (op == OP_COPY_DATA) c->copy_data++;
                if (!operand_ok(&in[i], l)) c->reg_operand_bad++;
            } else if (is_passthrough(op)) {
                if (is_draw(op)) c->draws++;
                if (op == OP_DISPATCH_DIRECT) c->dispatches++;
            } else {
                if (op == OP_DISPATCH_INDIRECT) c->dispatches++;
                c->unlisted++;
                if (c->first_unlisted_op == 0xFFFFFFFFu) c->first_unlisted_op = op;
            }
        }
        i += l;
        if (i < n && (i % 128u) == 0u && lastWasNop) c->early_nop_128++;
    }
    c->walk_len = i;
    if (i > 0u && (i % 128u) == 0u && lastWasNop) {
        c->ends_on_nop_128 = 1;
        if (c->early_nop_128 && i < n) c->early_nop_128--;   /* the final boundary is not "early" */
    }
}

static int blank_keeps(const uint32_t *p, uint32_t len)
{
    const uint32_t h = p[0];
    if (h == XLAT12_IB_NOP || PT(h) == 2u) return 1;
    const uint32_t op = PO(h);
    if (op == OP_NOP || op == OP_RELEASE_MEM || op == OP_ACQUIRE_MEM || op == OP_EVENT_WRITE) return 1;
    if (op == OP_CONTEXT_CONTROL) return ctxctl_is_proven(p, len);
    if (op == OP_WRITE_DATA) return len >= 4u && ((p[1] >> 8) & 0xFu) != 0u;
    if (op == OP_WAIT_REG_MEM) return len >= 7u && ((p[1] >> 4) & 3u) == 1u;
    return 0;
}

uint32_t xlat12_ib_blank(const uint32_t *in, uint32_t n, uint32_t *out, uint32_t *kept, uint32_t *blanked)
{
    uint32_t i = 0, nk = 0, nb = 0, blankUntil = 0;
    if (kept) *kept = 0;
    if (blanked) *blanked = 0;
    if ((!in || !out) && n) return XLAT12_ERR_ARG;
    while (i < n) {
        const uint32_t l = plen_at(in, i, n);
        if (!l) return (PT(in[i]) == 3u) ? XLAT12_ERR_TRUNCATED : XLAT12_ERR_BAD_PACKET;
        int keep = blank_keeps(&in[i], l) && i >= blankUntil;
        if (in[i] != XLAT12_IB_NOP && PT(in[i]) == 3u && PO(in[i]) == OP_COND_EXEC && l == 5u) {
            keep = 0;                                         /* blank the gate and its whole region */
            const uint32_t end = i + l + (in[i + 4u] & 0x3FFFu);
            if (end > blankUntil) blankUntil = end;
        }
        for (uint32_t k = 0; k < l; k++) out[i + k] = keep ? in[i + k] : XLAT12_IB_NOP;
        if (keep) nk++; else nb++;
        i += l;
    }
    if (kept) *kept = nk;
    if (blanked) *blanked = nb;
    return 0;
}

static void acc_stats(xlat12_stats *t, const xlat12_stats *s)
{
    t->packets_in += s->packets_in; t->packets_out += s->packets_out;
    t->set_packets_in += s->set_packets_in; t->set_packets_out += s->set_packets_out;
    t->set_packets_empty += s->set_packets_empty; t->set_runs_split += s->set_runs_split;
    t->regs_in += s->regs_in; t->regs_identical += s->regs_identical; t->regs_moved += s->regs_moved;
    t->regs_repacked += s->regs_repacked; t->regs_dropped_absent += s->regs_dropped_absent;
    t->regs_dropped_legacy_vs += s->regs_dropped_legacy_vs;
}

static uint32_t tr_region(xlat12_ctx *ctx, const uint32_t *in, uint32_t n, uint32_t *out, uint32_t cap,
                          uint32_t *out_len, xlat12_stats *st, uint32_t *err_op, int allowCond)
{
    uint32_t i = 0, o = 0;
    while (i < n) {
        const uint32_t h = in[i];
        const uint32_t l = plen_at(in, i, n);
        if (!l) { *err_op = h; return (PT(h) == 3u) ? XLAT12_ERR_TRUNCATED : XLAT12_ERR_BAD_PACKET; }
        const uint32_t op = (h == XLAT12_IB_NOP || PT(h) == 2u) ? OP_NOP : PO(h);
        st->err_in_dword = i;
        if (h == XLAT12_IB_NOP || PT(h) == 2u || op == OP_NOP || is_passthrough(op) ||
            (op == OP_CONTEXT_CONTROL && ctxctl_is_proven(&in[i], l)) ||
            ((op == OP_WRITE_DATA || op == OP_WAIT_REG_MEM || op == OP_COPY_DATA) && operand_ok(&in[i], l)) ||
            (is_set(op) && cs_set_proven(&in[i], l))) {
            if (cap - o < l) { *err_op = op; return XLAT12_ERR_CAPACITY; }
            for (uint32_t k = 0; k < l; k++) out[o + k] = in[i + k];
            o += l; i += l; continue;
        }
        if (op == OP_CONTEXT_CONTROL || is_memloaded(op)) { *err_op = op; return XLAT12_ERR_MEMLOADED; }
        if (op == OP_WRITE_DATA || op == OP_WAIT_REG_MEM || op == OP_COPY_DATA) {
            *err_op = op; st->err_reg_addr = (l > 2u) ? in[i + 2u] << 2 : 0; return XLAT12_IB_ERR_REG_OPERAND;
        }
        if (is_set(op)) {
            xlat12_stats s1; uint32_t m = 0;
            const xlat12_status s = xlat12_translate(ctx, &in[i], l, &out[o], cap - o, &m, &s1);
            acc_stats(st, &s1);
            if (s != XLAT12_OK) {
                *err_op = op; st->err_reg_addr = s1.err_reg_addr; st->err_name = s1.err_name; return s;
            }
            o += m; i += l; continue;
        }
        if (op == OP_COND_EXEC) {
            if (!allowCond || l != 5u) { *err_op = op; return XLAT12_IB_ERR_COND_EXEC; }
            const uint32_t exec = in[i + 4u] & 0x3FFFu;
            if ((uint64_t)i + l + exec > (uint64_t)n || cap - o < 5u) { *err_op = op; return
                (cap - o < 5u) ? XLAT12_ERR_CAPACITY : XLAT12_IB_ERR_COND_EXEC; }
            uint32_t m = 0;
            const uint32_t s = tr_region(ctx, &in[i + l], exec, &out[o + 5u], cap - o - 5u, &m, st, err_op, 0);
            if (s == XLAT12_ERR_TRUNCATED || s == XLAT12_ERR_BAD_PACKET) { *err_op = op; return XLAT12_IB_ERR_COND_EXEC; }
            if (s != 0u) return s;
            if (m > 0x3FFFu) { *err_op = op; return XLAT12_IB_ERR_COND_EXEC; }
            for (uint32_t k = 0; k < 4u; k++) out[o + k] = in[i + k];
            out[o + 4u] = (in[i + 4u] & ~0x3FFFu) | m;       /* rule 50: exec count over the new region */
            o += 5u + m; i += l + exec; continue;
        }
        *err_op = op;
        return XLAT12_IB_ERR_UNLISTED;
    }
    *out_len = o;
    return 0;
}

uint32_t xlat12_ib_translate(xlat12_ctx *ctx, const uint32_t *in, uint32_t n, uint32_t *out,
                             uint32_t cap, uint32_t *out_len, xlat12_stats *stats, uint32_t *err_op)
{
    xlat12_stats local;
    uint32_t eop = 0xFFFFFFFFu, len = 0;
    xlat12_stats *st = stats ? stats : &local;
    for (uint32_t k = 0; k < sizeof *st / sizeof(uint32_t) && k < 17u; k++) ((uint32_t *)st)[k] = 0;
    st->err_name = 0;
    if (out_len) *out_len = 0;
    if (err_op) *err_op = 0xFFFFFFFFu;
    if ((!in && n) || (!out && cap)) return XLAT12_ERR_ARG;
    const uint32_t s = tr_region(ctx, in, n, out, cap, &len, st, &eop, 1);
    if (err_op) *err_op = eop;
    if (s != 0u) return s;
    st->dwords_out = len;
    if (out_len) *out_len = len;
    return 0;
}

uint32_t xlat12_ib_pad(uint32_t *buf, uint32_t len, uint32_t target)
{
    if (len > target) return XLAT12_IB_ERR_TOO_LONG;
    if (!buf && target) return XLAT12_ERR_ARG;
    for (uint32_t i = len; i < target; i++) buf[i] = XLAT12_IB_NOP;
    return 0;
}

const char *xlat12_ib_status_name(uint32_t s)
{
    switch (s) {
    case XLAT12_IB_ERR_UNLISTED:    return "IB_ERR_UNLISTED";
    case XLAT12_IB_ERR_REG_OPERAND: return "IB_ERR_REG_OPERAND";
    case XLAT12_IB_ERR_COND_EXEC:   return "IB_ERR_COND_EXEC";
    case XLAT12_IB_ERR_TOO_LONG:    return "IB_ERR_TOO_LONG";
    case XLAT12_IB_ERR_DRAW_SHAPE:  return "IB_ERR_DRAW_SHAPE";
    case XLAT12_IB_ERR_VERIFY:      return "IB_ERR_VERIFY";
    case XLAT12_IB_ERR_RING:        return "IB_ERR_RING";
    case XLAT12_IB_ERR_PAIR:        return "IB_ERR_PAIR";
    case XLAT12_IB_ERR_INTERP:      return "IB_ERR_INTERP";
    case XLAT12_IB_ERR_DESC:        return "IB_ERR_DESC";
    default: return xlat12_status_name((xlat12_status)s);
    }
}

uint32_t xlat12_ib_selftest(void)
{
    uint32_t bits = 0, aId = 0, aMv = 0, aRp = 0, gId = 0, gMv = 0, gRp = 0;
    for (uint32_t i = 0; i < xlat12_table_len(); i++) {
        uint32_t g10 = 0, g12 = 0, cls = 0; const char *nm = 0;
        if (!xlat12_table_entry(i, &g10, &g12, &cls, &nm) || g10 < 0x28000u || g10 >= 0x30000u) continue;
        if (!aId && cls == XLAT12_CLS_IDENTICAL)    { aId = g10; gId = g12; }
        if (!aMv && cls == XLAT12_CLS_MOVED)        { aMv = g10; gMv = g12; }
        if (!aRp && cls == XLAT12_CLS_FIELD_REPACK) { aRp = g10; gRp = g12; }
    }
    if (aId && aMv && aRp) {
        const uint32_t hdr = 0xC0016900u;          /* PKT3(SET_CONTEXT_REG, count 1) = offset + one value */
        const uint32_t valRp = 0x400c0041u;
        uint32_t in[9], o[64], n = 0;
        in[0] = hdr; in[1] = (aId - 0x28000u) >> 2; in[2] = 0x11111111u;
        in[3] = hdr; in[4] = (aMv - 0x28000u) >> 2; in[5] = 0x22222222u;
        in[6] = hdr; in[7] = (aRp - 0x28000u) >> 2; in[8] = valRp;
        xlat12_ctx ctx; xlat12_stats st;
        ctx.vs_mode = XLAT12_VS_UNKNOWN;
        if (xlat12_translate(&ctx, in, 9, o, 64, &n, &st) == XLAT12_OK) {
            for (uint32_t i = 0; i < n; ) {
                const uint32_t h = o[i];
                if (PT(h) != 3u) break;
                const uint32_t cnt = PC(h);
                if (PO(h) == OP_SET_CONTEXT_REG && i + 1u + cnt < n) {
                    for (uint32_t k = 0; k < cnt; k++) {
                        const uint32_t addr = 0x28000u + ((o[i + 1] + k) << 2), v = o[i + 2 + k];
                        if (addr == gId && v == 0x11111111u) bits |= 1u;
                        if (addr == gMv && v == 0x22222222u) bits |= 2u;
                        if (addr == gRp && v == xlat12_repack_value(aRp, valRp)) bits |= 4u;
                    }
                }
                i += cnt + 2u;
            }
        }
        {
            const uint32_t clr[2] = { 0xC0001200u, 0u };
            if (xlat12_translate(&ctx, clr, 2, o, 64, &n, &st) == XLAT12_ERR_MEMLOADED) bits |= 8u;
        }
    }
#ifdef XLAT12_APPLE_FIXTURES   /* control IB captured from Apple: absent from the public tree, bits 16/32/64 then stay 0 and the self-test FAILS (callers refuse) */
    {
        xlat12_ib_census c;
        xlat12_ib_census_run(kR30BlitIb, 128, &c);
        if (c.walk_len == 128u && c.ctxctl_proven == 1u && c.ends_on_nop_128 == 1u && c.cs_proven_regs == 32u &&
            c.dispatches == 1u && c.unlisted == 0u && c.reg_cls[XLAT12_CLS_UNKNOWN] == 0u) bits |= 16u;
    }
    {
        uint32_t b[128], kept = 0, blanked = 0;
        if (xlat12_ib_blank(kR30BlitIb, 128, b, &kept, &blanked) == 0u && kept == 9u &&
            b[0x64] == XLAT12_IB_NOP && b[0] == kR30BlitIb[0]) bits |= 32u;
    }
    {
        uint32_t t2[256], len = 0, eop = 0;
        xlat12_ctx cx; xlat12_stats xs;
        cx.vs_mode = XLAT12_VS_UNKNOWN;
        if (xlat12_ib_translate(&cx, kR30BlitIb, 128, t2, 256, &len, &xs, &eop) == 0u && len == 125u &&
            xlat12_ib_pad(t2, len, 128) == 0u && xlat12_ib_walk(t2, 128) == 128u) bits |= 64u;
    }
#endif
    return bits;
}


#include "xlat12_ib_draw.inc"

#include "xlat12_ib_draw_state.inc"

#include "xlat12_ib_descriptors.inc"

#include "xlat12_ib_descriptor_bind.inc"

#include "xlat12_ib_units.inc"

#include "xlat12_ib_draw_checks.inc"

#include "xlat12_ib_draw_region.inc"

#include "xlat12_ib_draw_ex.inc"

/* 0.0.224: Apple's encoder segments (xlat12_ib.h). A start is the EVENT_WRITE 0x16 head + ACQUIRE_MEM with EVENT_WRITE 0xE
 * eight dwords after the ACQUIRE_MEM; the per-draw trailer has the same head + ACQUIRE_MEM but a NOP there. */
static int seg_start_at(const uint32_t *in, uint32_t i, uint32_t n)
{
    return (uint64_t)i + 12u <= (uint64_t)n && in[i] == XLAT12_SEG_HEAD0 && in[i + 1u] == XLAT12_SEG_HEAD1 &&
           in[i + 2u] == XLAT12_SEG_ACQUIRE && in[i + 10u] == XLAT12_SEG_HEAD0 && in[i + 11u] == XLAT12_SEG_EVENT_E;
}

uint32_t xlat12_ib_segments(const uint32_t *in, uint32_t n, xlat12_ib_segment *seg, uint32_t max, uint32_t *total)
{
    uint32_t i = 0, ns = 0;
    if (total) *total = 0;
    if (!in || !seg || !seg_start_at(in, 0u, n)) return 0;
    while (i < n) {
        const uint32_t l = plen_at(in, i, n);
        if (!l) break;
        if (seg_start_at(in, i, n)) {
            if (ns > 0u && ns <= max) seg[ns - 1u].end = i;
            if (ns < max) { seg[ns].head = i; seg[ns].start = i + 2u; seg[ns].end = 0; seg[ns].draws = 0; seg[ns].draw_at = 0; }
            ns++;
        } else if (in[i] != XLAT12_IB_NOP && PT(in[i]) == 3u && is_draw(PO(in[i])) && ns > 0u && ns <= max) {
            seg[ns - 1u].draws++;
            seg[ns - 1u].draw_at = i;
        }
        i += l;
    }
    if (ns > 0u && ns <= max) seg[ns - 1u].end = i;
    if (total) *total = ns;
    return ns < max ? ns : max;
}

/* 0.0.354 : the search xlat12_ib_segments does NOT do. Contract and rationale in xlat12_ib.h. This is
 * deliberately a copy of the walk above rather than a flag on it: the caller of xlat12_ib_segments must keep getting 0
 * for a stream whose head is not first, because everything downstream of it assumes segment 0 starts the stream. */
uint32_t xlat12_ib_seg_probe(const uint32_t *in, uint32_t n, uint32_t *first_at,
                             uint32_t *first_raw, uint32_t *walked)
{
    uint32_t i = 0, ns = 0, k;
    if (first_at)  *first_at  = XLAT12_SEG_NONE;
    if (first_raw) *first_raw = XLAT12_SEG_NONE;
    if (walked)    *walked    = 0;
    if (!in) return 0;
    while (i < n) {
        const uint32_t l = plen_at(in, i, n);
        if (!l) break;
        if (seg_start_at(in, i, n)) {
            if (ns == 0u && first_at) *first_at = i;
            ns++;
        }
        i += l;
    }
    if (walked) *walked = i;
    if (first_raw)
        for (k = 0; k < n; k++)
            if (seg_start_at(in, k, n)) { *first_raw = k; break; }
    return ns;
}

#include "xlat12_ib_shader_profiles.inc"

#include "xlat12_ib_draw_selftest.inc"
