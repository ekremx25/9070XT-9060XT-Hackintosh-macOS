// xlat12_ib_draw.inc — part of xlat12_ib.c: draw policy, packet emitter and validation
/* =================================================================================================================
 * The milestone-2 DRAW policy (xlat12_ib.h).
 * ================================================================================================================= */

enum { OP_DRAW_POLICY_NONE = 0 };

/* SET opcode that addresses a gfx12 MMIO byte address, and the packet's dword base. 0 = not a SET-able block. */
static uint32_t d_set_op(uint32_t a)
{
    if (a >= 0x0b000u && a < 0x0c000u) return OP_SET_SH_REG;         /* dword base 0x2c00 */
    if (a >= 0x28000u && a < 0x2c000u) return OP_SET_CONTEXT_REG;    /* dword base 0xa000 */
    if (a >= 0x30000u && a < 0x40000u) return OP_SET_UCONFIG_REG;    /* dword base 0xc000 */
    return 0u;
}
static uint32_t d_base(uint32_t op)
{
    return op == OP_SET_SH_REG || op == OP_SET_SH_REG_INDEX ? 0x2c00u :
           op == OP_SET_CONTEXT_REG ? 0xa000u :
           op == OP_SET_UCONFIG_REG || op == OP_SET_UCONFIG_REG_INDEX ? 0xc000u : 0u;
}

typedef struct {
    uint32_t *out; uint32_t cap, n;
    int open; uint32_t op, flags, hdr, next_off, count;
} DEmit;

static void d_close(DEmit *e)
{
    if (!e->open) return;
    e->out[e->hdr] = (3u << 30) | (e->count << 16) | (e->op << 8) | e->flags;
    e->open = 0;
}

static uint32_t d_add(DEmit *e, uint32_t g12, uint32_t flags, uint32_t val)
{
    const uint32_t op = d_set_op(g12);
    if (!op) return XLAT12_ERR_RANGE;
    const uint32_t off = (g12 >> 2) - d_base(op);
    if (!(e->open && e->op == op && e->flags == flags && e->next_off == off)) {
        d_close(e);
        if (e->cap - e->n < 3u) return XLAT12_ERR_CAPACITY;
        e->hdr = e->n; e->out[e->n++] = 0u; e->out[e->n++] = off;
        e->open = 1; e->op = op; e->flags = flags; e->count = 0;
    } else if (e->cap - e->n < 1u) {
        return XLAT12_ERR_CAPACITY;
    }
    e->out[e->n++] = val;
    e->count++;
    e->next_off = off + 1u;
    return 0;
}

static uint32_t d_add_index(DEmit *e, uint32_t op_index, uint32_t idx, uint32_t g12, uint32_t flags, uint32_t val)
{
    const uint32_t want = op_index == OP_SET_SH_REG_INDEX ? OP_SET_SH_REG : OP_SET_UCONFIG_REG;
    if (d_set_op(g12) != want) return XLAT12_ERR_RANGE;
    d_close(e);
    if (e->cap - e->n < 3u) return XLAT12_ERR_CAPACITY;
    e->out[e->n++] = (3u << 30) | (1u << 16) | (op_index << 8) | flags;
    e->out[e->n++] = (idx << 28) | ((g12 >> 2) - d_base(op_index));
    e->out[e->n++] = val;
    return 0;
}

/* The zero-valued writes r44/r45 measured at addresses neither gfx10.3 source names (xlat12 class UNKNOWN). */
/* build 0.0.502: 0x28060 STAYS HERE, deliberately. gfx11.5 names that address DB_SPI_VRS_CENTER_LOCATION
 * (mesa gfx115.json, gc_11_5_0_offset.h:4003), but NO gfx10.3 source does (gfx103.json, gc_10_3_0_offset.h, mesa's gfx10.3
 * CLEAR_STATE list all leave it unnamed), so it is not re-classed as MOVED. Its gfx12 counterpart is instead written 0 once
 * by every translation with a ring (d_vrs_prefollow, else d_rings; XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION); a non-zero
 * 0x28060 still refuses here. */
static int d_unknown_zero_listed(uint32_t g10)
{
    static const uint32_t k[] = { 0x28060u, 0x283c0u, 0x283c4u, 0x283c8u, 0x286dcu, 0x3098cu, 0x30af0u, 0x30af4u,
                                  0x30b10u, 0x30b14u, 0x30b18u, 0x30b1cu, 0x30b30u, 0x30b34u, 0x30b38u, 0x30b3cu,
                                  0x30b90u, 0x30b94u, 0x30ba0u, 0x30ba4u,
                                  /* 0.0.306: the 24 further addresses a 12-frame census of REAL SecurityAgent
                                   * IBs found written, always with zero, and which neither source places. Named from Mesa's
                                   * own database where it names them at all:
                                   *   0x0b114 SPI_SHADER_PGM_CHKSUM_VS, 0x0b1c0 SPI_SHADER_REQ_CTRL_VS,
                                   *   0x0b1c4-0x0b1d4 SPI_SHADER_USER_ACCUM_VS_0..3   (gfx12 has no VS stage at all)
                                   *   0x0b888 COMPUTE_REQ_CTRL, 0x0b890-0x0b89c COMPUTE_USER_ACCUM_0..3,
                                   *   0x0b8a8 COMPUTE_SHADER_CHKSUM
                                   * and two where gfx12 has REUSED the address for something else, so dropping the zero is
                                   * not merely tidy, it is what stops us writing a gfx12 register Apple never addressed:
                                   *   0x0b0c4 unnamed on gfx10.3 -> gfx12 SPI_SHADER_GS_OUT_CONFIG_PS (d_synth emits ours)
                                   *   0x0b88c unnamed on gfx10.3 -> gfx12 COMPUTE_STATIC_THREAD_MGMT_SE8
                                   * A non-zero write to any of them still REFUSES, which is the safe direction. */
                                  0x0b0c4u, 0x0b114u, 0x0b1c0u, 0x0b1c4u, 0x0b1c8u, 0x0b1ccu, 0x0b1d0u, 0x0b1d4u,
                                  0x0b888u, 0x0b88cu, 0x0b890u, 0x0b894u, 0x0b898u, 0x0b89cu, 0x0b8a8u,
                                  0x28018u, 0x28058u, 0x2805cu, 0x283a0u, 0x283a4u, 0x283a8u, 0x283acu, 0x283b0u,
                                  0x28834u };
    for (uint32_t i = 0; i < sizeof k / sizeof k[0]; i++) if (k[i] == g10) return 1;
    return 0;
}

/* 0.0.306 — REGISTERS WE DROP ON PURPOSE, because the gfx12 part does not have the gfx10.3 register at that
 * address. This is NOT the `absent` class (gfx12 has no such register anywhere): here the ADDRESS still exists on gfx12 and
 * means SOMETHING ELSE, or means nothing. Passing the value through at the same address - which is exactly what `identical`
 * does for most of a frame - would write Apple's gfx10.3 value into a gfx12 register Apple never intended to touch.
 * Each entry is CONFIRMED from Mesa's own register databases, re/graphics/src/mesa/src/amd/registers/{gfx103,gfx12}.json:
 *
 *   0x2803c  gfx10.3 DB_RESERVED_REG_2  ->  gfx12 DB_STENCIL_WRITE_BASE_HI
 *            A 12-frame census of real SecurityAgent IBs found it written 10 times with 0x10000000. Reserved on gfx10.3,
 *            so the value means nothing; on gfx12 it is the HIGH BITS OF THE STENCIL WRITE BASE. Writing it through would
 *            corrupt the depth/stencil target of every frame, and would present as a mysterious rendering or hang bug
 *            nowhere near its cause. ***DO NOT "RESTORE THIS AS A HARMLESS RESERVED REGISTER".***
 * It holds ONE address, and that is the whole finding. The census also flagged 0x0b004 (RSRC4_PS) and 0x0b404 (RSRC4_HS)
 * as untranslatable, and they ARE - gfx12 names nothing at either address (RSRC4_PS moved to 0x0b01c, which on gfx10.3 was
 * RSRC3_PS) - but `d_reg`'s own switch has dropped both since 0.0.217 (`case 0xb004u: case 0xb404u:` -> dropped_legacy).
 * They only looked open because the census tool classifies with the TABLE alone. Adding them here would be dead code and
 * would double-count, so it is not done; the test asserts the existing path drops them.
 */
static int d_drop_reused_addr(uint32_t g10)
{
    return g10 == 0x2803cu;
}

/* build 0.0.451 item 8 (reviewer-confirmed via decide43's hardware capture): every *_SW_MODE field the
 * GENERATED repack functions (xlat12_repack.h, src/xlat12/gen/gen_tables.py) touch, remapped BY NAME through
 * kXlat12SwModeG10ToG12 (xlat12_desc.h) - the SAME table the T#/S# descriptor path already uses - instead of the
 * generator's plain per-field bit copy. CONFIRMED the generator has NO enum awareness anywhere (src/xlat12/gen/
 * gen_tables.py has no reference to SW_MODE, FORMAT or any enum name at all: every field, everywhere, is copied by
 * bit position and width alone), so a register field literally named SW_MODE/COLOR_SW_MODE is copied exactly like
 * a plain counter or offset would be - correct for those, wrong for an enum whose gfx12 numbering differs from
 * gfx10's (mode 22 ADDR_SW_4KB_D_X must become 2 ADDR3_4KB_2D, not the low 3 bits of 22, which is 6). THE FIX
 * belongs here, in the hand-written per-register override switch in d_reg (below) - the file's own established
 * rule for exactly this situation: every other register needing logic beyond a straight field copy (0xb028's
 * ps_rsrc1, 0x28c44's binner_cntl0, ...) is already special-cased in that SAME switch, never by editing the
 * generator (which has no way to know which fields are enums) or by hand-editing xlat12_repack.h (marked
 * GENERATED - do not edit). `naive12` is what xlat12_repack_value already computed for every OTHER field in the
 * register (trusted unchanged - only SW_MODE itself needs renaming, and every other field's width/position was
 * already correct); `inLo` is the gfx10 SW_MODE field's own bit position (5 bits wide on every register that has
 * one); `outLo`/`outW` are the gfx12 field's. Returns 0 (the caller refuses XLAT12_IB_ERR_SWMODE) when the gfx10
 * mode has no gfx12 counterpart - the SAME refusal-direction choice xlat12_desc.h already makes. */
static int d_swmode_repack(uint32_t v10, uint32_t naive12, uint32_t inLo, uint32_t outLo, uint32_t outW, uint32_t *out12)
{
    const uint32_t g10Mode = (v10 >> inLo) & 0x1Fu;
    uint32_t g12Mode = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < XLAT12_SWMODE_MAP_COUNT; i++)
        if (kXlat12SwModeG10ToG12[i][0] == g10Mode) { g12Mode = kXlat12SwModeG10ToG12[i][1]; break; }
    if (g12Mode == 0xFFFFFFFFu) return 0;
    const uint32_t outMask = ((1u << outW) - 1u) << outLo;
    *out12 = (naive12 & ~outMask) | ((g12Mode << outLo) & outMask);
    return 1;
}

/* build 0.0.499: THE SCISSOR BOTTOM-RIGHT RULE, applied to the gfx12 value d_reg's table row
 * has just produced (the repack for PA_SC_WINDOW/GENERIC/VPORT_n_SCISSOR_BR, the unchanged MOVED value for
 * PA_SC_SCREEN_SCISSOR_BR). gfx10.3's BR is exclusive and gfx12's INCLUSIVE (xlat12_scissor.h, with the mesa quotes),
 * so BR_X/BR_Y -1; a BR component of 0 REFUSES XLAT12_ERR_SCISSOR (fail-closed). Any other register: 0, unchanged.
 * Through 0.0.498 the value was copied unchanged and a translated draw could write one column/row beyond its colour
 * target - in RUN I into WindowServer's sampler heap. */
static uint32_t d_scissor(xlat12_draw_stats *ds, uint32_t g10, uint32_t *v12, int *emit)
{
    uint32_t s12 = *v12;
    const uint32_t sr = xlat12_scissor_br_g12(g10, *v12, &s12);
    if (sr == XLAT12_SCISSOR_EMPTY) { *emit = 0; ds->err_reg = g10; ds->scissor_refused++; return XLAT12_ERR_SCISSOR; }
    if (sr == XLAT12_SCISSOR_ADJUSTED) { *v12 = s12; ds->scissor_adjusted++; }
    return 0;
}

/* One gfx10 register write under the draw policy. *emit = 1 with (*g12, *v12) to write; *stages = 1 when it was
 * VGT_SHADER_STAGES_EN (the caller then emits the synthesized NGG block). */
static uint32_t d_reg(const xlat12_draw_profile *pf, const xlat12_draw_extra *ex, xlat12_draw_stats *ds, uint32_t g10,
                      uint32_t val, uint32_t *g12, uint32_t *v12, int *emit, int *stages)
{
    *emit = 0; *stages = 0; *g12 = 0; *v12 = val;
    ds->regs_in++;
    /* legacy-VS slot -> gfx12 NGG slot (radeonsi gfx12: si_state_shaders.cpp:1142 PGM_LO_ES 0xb224, :1147/:1153
     * RSRC1/2_GS; si_descriptors.c:2174 USER_DATA_GS_0 0xb230) */
    switch (g10) {
    /* 0.0.265: with a relocated vertex program these slots are OVERRIDDEN to name our own mapping, not re-homed.
     * The kext reconstructs the VA as ((hi & 0xFF) << 40) | (lo << 8), so lo = va >> 8 and hi = va >> 40. */
    /* 0.0.311: the PER-PROGRAM address the resolver gave for the vertex stage bound right now wins over the
     * segment-wide one, because one segment can bind several vertex programs and only some of them are relocated. */
    case 0xb120u: { const uint64_t r = pf->vs_pgm_va ? pf->vs_pgm_va : (ex ? ex->vs_pgm_va : 0ull);
        *g12 = 0xb224u;                                                                     /* PGM_LO_VS -> PGM_LO_ES */
        if (r) { *v12 = (uint32_t)(r >> 8); ds->vs_pgm_lo = *v12; ds->overridden++; }
        else { ds->vs_pgm_lo = val; ds->rehomed++; }
        *emit = 1; return 0; }
    case 0xb124u: { const uint64_t r = pf->vs_pgm_va ? pf->vs_pgm_va : (ex ? ex->vs_pgm_va : 0ull);
        *g12 = 0xb218u;                                                                     /* PGM_HI_VS -> PGM_HI_ES */
        if (r) { *v12 = (uint32_t)(r >> 40); ds->vs_pgm_hi = *v12; ds->overridden++; }
        else { ds->vs_pgm_hi = val; ds->rehomed++; }
        *emit = 1; return 0; }
    case 0xb128u: *g12 = 0xb228u; *v12 = pf->vs_rsrc1_gs; ds->rehomed++; *emit = 1; return 0; /* RSRC1_VS -> RSRC1_GS */
    case 0xb12cu: {                                                                            /* RSRC2_VS -> RSRC2_GS */
        const uint32_t usg = (val >> 1) & 0x1Fu, msb = val & (1u << 27);
        uint32_t u = usg | (msb ? 32u : 0u);
        ds->vs_user_sgpr = u;   /* Apple's, kept: USER_DATA_GS_0..u-1 -> s8.. behind the merged stage's system SGPRs (0.0.219,) */
        *g12 = 0xb22cu; *v12 = pf->vs_rsrc2_gs | ((u & 0x1Fu) << 1) | ((u & 0x20u) ? (1u << 27) : 0u);
        ds->rehomed++; *emit = 1; return 0; }
    /* RSRC4_VS / RSRC3_VS / LATE_ALLOC_VS: gfx10 VS-slot CU_EN / late-alloc words, dropped. NOT "replaced by RSRC4_GS" (the
     * 0.0.213 comment, review report 8): gfx12 RSRC4_GS has no CU field; the GS/ES CU mask is RSRC3_GS 0xb21c (gc_12_0_0_sh_mask.h
     * :26734-26735), written by d_rings when the caller asks (0.0.217, review report 9). */
    case 0xb104u: case 0xb118u: case 0xb11cu:
    case 0xb004u: case 0xb404u:                 /* gfx10 RSRC4_PS / RSRC4_HS CU_EN: no gfx12 field; RSRC4_PS synthesized */
        ds->dropped_legacy++; return 0;
    case 0xb028u: *g12 = 0xb028u; *v12 = pf->ps_rsrc1; ds->overridden++; *emit = 1; return 0;
    case 0xb02cu: {
        const uint32_t usg = (val >> 1) & 0x1Fu, msb = val & (1u << 27);
        *g12 = 0xb02cu; *v12 = pf->ps_rsrc2 | (usg << 1) | msb;
        ds->ps_user_sgpr = usg | (msb ? 32u : 0u); ds->overridden++; *emit = 1; return 0; }
    case 0x286ccu: *g12 = 0x2865cu; *v12 = pf->ps_input_ena;  ds->overridden++; *emit = 1; return 0;
    case 0x286d0u: *g12 = 0x28660u; *v12 = pf->ps_input_addr; ds->overridden++; *emit = 1; return 0;
    case 0x3096cu: *g12 = 0x3096cu; *v12 = pf->ge_cntl;       ds->overridden++; *emit = 1; return 0;
    /* 0.0.214: Apple's gfx10 binning and NGG subgroup words replaced by radeonsi's gfx12 values for a VS draw
     * (si_state_binning.c:396-406 gfx12 disable path; si_state_shaders.cpp:1189 PRIM_AMP_FACTOR(1)) */
    case 0x28c44u: *g12 = 0x28c44u; *v12 = pf->binner_cntl0;    ds->overridden++; *emit = 1; return 0;
    case 0x28b4cu: *g12 = 0x28b4cu; *v12 = pf->ngg_subgrp_cntl; ds->overridden++; *emit = 1; return 0;
    /* 0.0.215 (review report 8,): Apple's legacy-VS VGT_GS_OUT_PRIM_TYPE (0 POINTLIST, r44 [032d]) is not what
     * gfx12 NGG rasterizes a triangle draw with; radeonsi writes uconfig 0x30998 for every NGG draw, TRISTRIP (2) for
     * triangles (si_state_draw.cpp:1084-1087; gfx12.json enum VGT_GS_OUTPRIM_TYPE). */
    case 0x28a6cu: *g12 = 0x30998u;   /* 0.0.224: XLAT12_EXTRA_APPLE_OUTPRIM keeps Apple's value (ablation) */
        *v12 = (ex && (ex->flags & XLAT12_EXTRA_APPLE_OUTPRIM)) ? val : pf->gs_out_prim_type; ds->overridden++; *emit = 1; return 0;
    /* 0.0.216: SPI_SHADER_IDX_FORMAT (gfx10 0x28708 -> gfx12 0x28648). Apple's legacy VS writes 0 = NONE (r48
     * [2a5], [333]); every NGG draw needs IDX0_EXPORT_FORMAT 1COMP for the SQ_EXP_PRIM (20) export (radv_shader.c:1917,
     * radeonsi gfx12 preamble si_state.c:5079). */
    case 0x28708u: *g12 = 0x28648u;   /* 0.0.224: XLAT12_EXTRA_APPLE_IDXFMT keeps Apple's value (ablation) */
        *v12 = (ex && (ex->flags & XLAT12_EXTRA_APPLE_IDXFMT)) ? val : pf->spi_shader_idx_format; ds->overridden++; *emit = 1; return 0;
    case 0x286c4u: ds->dropped_absent++; return 0;   /* SPI_VS_OUT_CONFIG: gfx12 carries it in SPI_SHADER_GS_OUT_CONFIG_PS */
    case 0x28b54u:                                   /* VGT_SHADER_STAGES_EN: only a plain VS pipeline is translated */
        if ((val & 0x3FFFu) != 0u) { ds->err_reg = g10; return XLAT12_ERR_LEGACY_VS; }
        *g12 = 0x28a98u; *v12 = pf->vs_stages_en; ds->overridden++; *emit = 1; *stages = 1; return 0;
    /* build 0.0.451 item 8: CB_COLORn_ATTRIB3's COLOR_SW_MODE [18:14] (5 bits) -> gfx12 [17:15] (3 bits) -
     * confirmed via decide43's capture (630 draws into the Family A blur surfaces 0x400034000/0x4000ac000, mode
     * 22 ADDR_SW_4KB_D_X, landed on gfx12 raw value 6 instead of 2 ADDR3_4KB_2D). xlat12_tables.h's own
     * gfx10->gfx12 address pairs, unchanged - only the VALUE construction differs from the generic FIELD_REPACK
     * path above (every field of this register OTHER than SW_MODE keeps xlat12_repack_value's own, already-
     * correct, field-by-field copy). */
    case 0x28ee0u: case 0x28ee4u: case 0x28ee8u: case 0x28eecu:
    case 0x28ef0u: case 0x28ef4u: case 0x28ef8u: case 0x28efcu: {
        static const uint32_t kAttrib3G10[8] = { 0x28ee0u, 0x28ee4u, 0x28ee8u, 0x28eecu, 0x28ef0u, 0x28ef4u, 0x28ef8u, 0x28efcu };
        static const uint32_t kAttrib3G12[8] = { 0x28c7cu, 0x28ca0u, 0x28cc4u, 0x28ce8u, 0x28d0cu, 0x28d30u, 0x28d54u, 0x28d78u };
        uint32_t idx = 0; for (uint32_t z = 1; z < 8u; z++) if (kAttrib3G10[z] == g10) idx = z;
        const uint32_t naive = xlat12_repack_value(g10, val);
        uint32_t fixed = 0;
        if (!d_swmode_repack(val, naive, 14u, 15u, 3u, &fixed)) { ds->err_reg = g10; ds->err_op = (val >> 14) & 0x1Fu; return XLAT12_IB_ERR_SWMODE; }
        *g12 = kAttrib3G12[idx]; *v12 = fixed; ds->overridden++; *emit = 1; return 0; }
    /* DB_Z_INFO / DB_STENCIL_INFO's SW_MODE [8:4] (5 bits) -> gfx12 [8:4] (5 bits, width UNCHANGED - the SAME
     * naive-copy bug as CB_COLORn_ATTRIB3, without a truncation artifact: gfx10's raw enum number was passing
     * straight through unremapped, e.g. mode 22 stayed 22 instead of becoming 2). SUSPECTED, not independently
     * measured on hardware the way CB_COLORn_ATTRIB3's was (decide43 did not capture a depth/stencil-bound draw
     * into a 4KB_D_X target) - fixed on the SAME structural grounds: the generator has no enum awareness for THIS
     * field either, and repack_DB_Z_INFO/repack_DB_STENCIL_INFO (xlat12_repack.h) copy it exactly like every other
     * plain bitfield. */
    case 0x28040u: case 0x28044u: {
        const uint32_t naive = xlat12_repack_value(g10, val);
        uint32_t fixed = 0;
        if (!d_swmode_repack(val, naive, 4u, 4u, 5u, &fixed)) { ds->err_reg = g10; ds->err_op = (val >> 4) & 0x1Fu; return XLAT12_IB_ERR_SWMODE; }
        *g12 = (g10 == 0x28040u) ? 0x28018u : 0x2801cu; *v12 = fixed; ds->overridden++; *emit = 1; return 0; }
    default: break;
    }
    if (d_drop_reused_addr(g10)) { ds->dropped_reused++; return 0; }   /* 0.0.306: see d_drop_reused_addr */
    /* 0.0.306: the window is 0..31, not 0..11. Every graphics stage has THIRTY-TWO user-data registers
     * (gfx10.3 and gfx12 both name SPI_SHADER_USER_DATA_*_31), and a 12-frame census of real SecurityAgent IBs found Apple
     * writing 0xffffffff across the whole window - a reset of the SGPR slots - which made 64 registers look untranslatable
     * when the only thing missing was the bound. GS_0..31 is 0xb230..0xb2ac on BOTH parts, so the +0x100 re-home holds for
     * the upper half exactly as for the lower. */
    if (g10 >= 0xb130u && g10 <= 0xb1acu) {           /* USER_DATA_VS_0..31 -> USER_DATA_GS_0..31 */
        *g12 = g10 + 0x100u; ds->rehomed++; *emit = 1; return 0;
    }
    if (g10 >= 0xb430u && g10 <= 0xb4acu) {           /* USER_DATA_HS_0..31: identical address on gfx12 */
        *g12 = g10; *emit = 1; return 0;
    }
    if (g10 >= 0xb900u && g10 <= 0xb93cu) {           /* COMPUTE_USER_DATA_0..15: identical address on gfx12 */
        *g12 = g10; *emit = 1; return 0;
    }
    /* 0.0.227: SPI_SHADER_USER_DATA_PS_0..11 are the same registers on both parts - gfx10.3 regSPI_SHADER_USER_DATA_PS_0
     * 0x2c0c (gc_10_3_0_offset.h) and gfx12 0x19ac + GC base 0x1260 = 0x2c0c (gc_12_0_0_offset.h:7717-7736), i.e. bytes 0xb030 + 4k.
     * The table names only _0, _8 and _9, so a fragment stage with a descriptor table and two resource indices (SkyLight's
     * SimpleTextureFragment: PS_0/1 the class-19 table, PS_4 the texture index, PS_6 the sampler index) refused at _1 (census1). */
    if (g10 >= 0xb030u && g10 <= 0xb0acu) {   /* 0.0.306: PS_0..31, was PS_0..11 */
        *g12 = g10; *emit = 1; return 0;
    }
    if (g10 == 0xb020u) ds->ps_pgm_lo = val;
    if (g10 == 0xb024u) ds->ps_pgm_hi = val;
    if (d_unknown_zero_listed(g10)) {
        if (val != 0u) { ds->err_reg = g10; return XLAT12_ERR_UNKNOWN_REG; }
        ds->dropped_unknown_zero++; return 0;
    }
    uint32_t t12 = 0, cls = XLAT12_CLS_UNKNOWN;
    if (!xlat12_lookup(g10, &t12, &cls)) { ds->err_reg = g10; return XLAT12_ERR_UNKNOWN_REG; }
    switch (cls) {
    /* build 0.0.499: both classes a scissor BR row has (MOVED screen, FIELD_REPACK window/generic/viewport) pass
     * through d_scissor, which leaves every non-scissor register untouched. */
    case XLAT12_CLS_IDENTICAL: case XLAT12_CLS_MOVED:
        *g12 = t12; *emit = 1; return d_scissor(ds, g10, v12, emit);
    case XLAT12_CLS_FIELD_REPACK:
        *g12 = t12; *v12 = xlat12_repack_value(g10, val); *emit = 1; return d_scissor(ds, g10, v12, emit);
    /* 0.0.389 (notes 880 H6, 881): a gfx10.3 address gfx12 REUSES for a different register - xlat12_reused.h.
     * Dropping it (the ABSENT behaviour through 0.0.388) left that gfx12 register holding whatever its context
     * slot last held, and gfx12 has no CLEAR_STATE to have reset it. */
    case XLAT12_CLS_REUSED:
        *g12 = t12; *v12 = xlat12_repack_value(g10, val); *emit = 1;
        ds->reused_regs++;
        if (val != 0u) ds->reused_nonzero++;
        return 0;
    case XLAT12_CLS_ABSENT:
        ds->dropped_absent++; return 0;
    default:
        ds->err_reg = g10; return cls == XLAT12_CLS_LEGACY_VS ? XLAT12_ERR_VS_MODE_UNKNOWN : XLAT12_ERR_UNKNOWN_REG;
    }
}

/* The NGG state a legacy-VS stream never programs (radeonsi gfx12, si_state_shaders.cpp:1229-1235 and :1288-1291). */
static uint32_t d_synth(const xlat12_draw_profile *pf, const xlat12_draw_extra *ex, DEmit *e, xlat12_draw_stats *ds)
{
    uint32_t s;
    d_close(e);
    if ((s = d_add(e, 0x287fcu, 0u, pf->ge_max_output)) != 0u) return s;      /* GE_MAX_OUTPUT_PER_SUBGROUP */
    d_close(e);
    if ((s = d_add(e, 0xb01cu, 0u, pf->rsrc4_ps)) != 0u) return s;           /* SPI_SHADER_PGM_RSRC4_PS (gfx12) */
    d_close(e);
    if ((s = d_add(e, 0xb0c4u, 0u, pf->gs_out_config_ps)) != 0u) return s;   /* SPI_SHADER_GS_OUT_CONFIG_PS */
    d_close(e);
    if ((s = d_add(e, 0xb220u, 0u, pf->rsrc4_gs)) != 0u) return s;           /* SPI_SHADER_PGM_RSRC4_GS (gfx12) */
    d_close(e);
    if ((s = d_add(e, 0x3096cu, 0u, pf->ge_cntl)) != 0u) return s;           /* GE_CNTL */
    d_close(e);
    /* 0.0.214: radeonsi gfx12_emit_shader_ngg also writes these for a VS (si_state_shaders.cpp:874-877,
     * :1188 vgt_gs_max_vert_out 1, :1172 VGT_GS_INSTANCE_CNT with gs_num_invocations 0 for a non-GS pipeline) */
    if ((s = d_add(e, 0x28b38u, 0u, pf->gs_max_vert_out)) != 0u) return s;   /* VGT_GS_MAX_VERT_OUT */
    if ((s = d_add(e, 0x28b3cu, 0u, pf->gs_instance_cnt)) != 0u) return s;   /* VGT_GS_INSTANCE_CNT (contiguous) */
    d_close(e);
    if ((s = d_add(e, 0x28b4cu, 0u, pf->ngg_subgrp_cntl)) != 0u) return s;   /* GE_NGG_SUBGRP_CNTL */
    d_close(e);
    /*: XLAT12_EXTRA_SYNTH_IDXPRIM, DEFAULT OFF - the two NGG words found written by NEITHER
     * half of a compositor frame before the render half's first draw. d_reg overrides them only when Apple writes them, so
     * without this their value is whatever the last EXECUTED submission left. With it they are the SAME values the
     * override writes (pf->spi_shader_idx_format, pf->gs_out_prim_type), emitted after every VGT_SHADER_STAGES_EN like the
     * rest of this block. xlat12_ib.h has the values' provenance. */
    if (ex && (ex->flags & XLAT12_EXTRA_SYNTH_IDXPRIM)) {
        if ((s = d_add(e, 0x28648u, 0u, pf->spi_shader_idx_format)) != 0u) return s;   /* SPI_SHADER_IDX_FORMAT (gfx12) */
        d_close(e);
        if ((s = d_add(e, 0x30998u, 0u, pf->gs_out_prim_type)) != 0u) return s;        /* VGT_GS_OUT_PRIM_TYPE (gfx12 uconfig) */
        d_close(e);
        ds->synth_idxprim++;
    }
    ds->synth_blocks++;
    return 0;
}

/* 0.0.217 (review report 9): the gfx12 NGG rings and the GS/ES CU mask (xlat12_ib.h). Values: Mesa
 * ac_emit_cp_gfx11_ge_rings (ac_cmdbuf_cp.c:300-326) with the Navi48 sizes (ac_gpu_info.c:1710-1758); every word checked
 * against gc_12_0_0_sh_mask.h. d_add merges contiguous addresses into one SET packet whose count is the number of
 * values (Mesa PKT3(op, num, 0)), so each ring group is ONE packet with header count 4. */
static uint32_t d_rings(const xlat12_draw_extra *ex, DEmit *e, xlat12_draw_stats *ds,
                        const uint32_t ptr_pos[4], uint32_t ptr_seen, uint32_t vrs_written)
{
    uint32_t s;
    const uint32_t n0 = e->n;
    d_close(e);
    if (ex->ring_va) {
        const uint64_t a = ex->ring_va;
        if ((s = d_add(e, 0x31110u, 0u, 0x12355123u)) != 0u) return s;                          /* SPI_GS_THROTTLE_CNTL1 */
        if ((s = d_add(e, 0x31114u, 0u, 0x0001544Du)) != 0u) return s;                          /* SPI_GS_THROTTLE_CNTL2 */
        if ((s = d_add(e, 0x31118u, 0u, (uint32_t)(a >> 16))) != 0u) return s;                  /* SPI_ATTRIBUTE_RING_BASE */
        if ((s = d_add(e, 0x3111cu, 0u, 0x00020015u)) != 0u) return s;   /* SPI_ATTRIBUTE_RING_SIZE MEM_SIZE 0x15 | L1_POLICY */
        d_close(e);
        if ((s = d_add(e, 0x309a0u, 0u, (uint32_t)((a + XLAT12_GE_RING_POS_OFF) >> 16))) != 0u) return s;  /* GE_POS_RING_BASE */
        if ((s = d_add(e, 0x309a4u, 0u, 0x00002000u)) != 0u) return s;                          /* GE_POS_RING_SIZE */
        if ((s = d_add(e, 0x309a8u, 0u, (uint32_t)((a + XLAT12_GE_RING_PRIM_OFF) >> 16))) != 0u) return s; /* GE_PRIM_RING_BASE */
        if ((s = d_add(e, 0x309acu, 0u, 0x0C6E07FEu)) != 0u) return s;   /* GE_PRIM_RING_SIZE 0x7FE | device | 3 | 3 | FORCE_SE | NOFILL */
        d_close(e);
    }
    if (ex->rsrc3_gs) {
        if ((s = d_add(e, 0xb21cu, 0u, ex->rsrc3_gs)) != 0u) return s;                          /* SPI_SHADER_PGM_RSRC3_GS */
        d_close(e);
    }
    if (ex->ring_va) {   /* 0.0.219 (review report 10, ): the merged GS stage's s0:s1 source, xlat12_ib.h */
        /* (emitted before the preamble delta; see below for the 0.0.220 raster/CB block, which comes last)
         * 0.0.226: the ring-offsets table VA when the caller gives one (0 otherwise, as 0.0.219-0.0.225)
         *
         *: ALL THREE STAGE PAIRS, not just GS. RADV's gfx12 branch is radv_queue.c:564-570 - and it IS the branch
         * that governs gfx1201: ac_gpu_info.c:752 identifies GFX1201 under FAMILY_NV4 with GFX ip ver_minor 0, and
         * :766-768 then sets gfx_level = GFX12 (GFX12_1 needs ver_minor 1), so `gfx_level >= GFX12` takes :564 and the
         * gfx11 branch at :571 is never reached. radeon_emit_64bit_pointer (radv_cs.h:107 ->
         * ac_cmdbuf.h:365-370) is one SET_SH_REG of 2 values at the LO register, which is exactly what two contiguous
         * d_add calls plus d_close produce here. The three destinations, CONFIRMED against the gfx12 header in this
         * tree (re/m2/linux/.../asic_reg/gc/gc_12_0_0_offset.h; byte = (dw + 0x1260) * 4, the same mapping the existing
         * 0xb210 = dw 0x2c84 comment uses):
         *     regSPI_SHADER_USER_DATA_PS_0 0x19ac -> 0xb030   (:7717)   PS   s[0:1]
         *     regSPI_SHADER_PGM_LO_HS      0x1aa4 -> 0xb410   (:7903)   HS   s[0:1]
         *     regSPI_SHADER_PGM_LO_GS      0x1a24 -> 0xb210   (:7799)   GS   s[0:1]
         * The gfx11 offsets would be WRONG here: gfx11 uses R_00B420 for the HS pair, and on gfx12 0xb420 is
         * regSPI_SHADER_PGM_RSRC4_HS (0x1aa8, :7911) - writing the VA there would corrupt RSRC4, not a pointer.
         * These "PGM_LO" names do NOT clobber a program address on gfx12: the merged stages' real program addresses are
         * regSPI_SHADER_PGM_LO_ES 0x1a29 -> 0xb224 (:7809) and regSPI_SHADER_PGM_LO_LS 0x1aa9 -> 0xb424 (:7913), which
         * is what radv_shader.c:2128 / :2179 select for GFX12; 0xb210 / 0xb410 are free and hold s[0:1] instead.
         * FALSIFIERS for the next arm: the fault stays at 0xa7005... -> the pointers were not the cause, chase the
         * 0xE000 stride; the fault MOVES to 0x23f0a800a0 +/- -> the pointers are fixed and the next defect is
         * downstream; the fault becomes CPF/CPC -> the IB is malformed and's execution claim is wrong. */
        const uint32_t g0 = e->n;
        if ((s = d_add(e, 0xb210u, 0u, (uint32_t)ex->gs_sgpr0_va)) != 0u) return s;            /* SPI_SHADER_PGM_LO_GS (dw 0x2c84) */
        if ((s = d_add(e, 0xb214u, 0u, (uint32_t)(ex->gs_sgpr0_va >> 32))) != 0u) return s;    /* SPI_SHADER_PGM_HI_GS (dw 0x2c85) */
        d_close(e);
        ds->gs_sgpr0_dwords = e->n - g0;
        ds->ring_ptr_stages |= 4u;
        /*: HS gets the SAME pointer, IN PLACE - over the value the stream itself wrote - and NOTHING is appended.
         * WHY NOTHING IS APPENDED. Two more SET_SH_REG-of-2 packets grow the extra block by 8 dwords. That was written
         * and MEASURED: the real captured compositor segments in tests/fixture_census1_suite.h (1022 and 1038 dwords)
         * translate to `extra 77 dw, pad 1 dw` - ONE spare dword - and with the grown block every one of them refused
         * XLAT12_IB_ERR_TOO_LONG. A frame that cannot translate cannot commit, so growth here would cost a whole run.
         * WHAT THE HS PAIR ACTUALLY IS, AND WHY THE ZERO-CHECK IS WHAT MAKES THE WRITE SAFE. This is NOT
         * SPI_SHADER_USER_DATA_ADDR_LO/HI_HS - that register is gfx10 0xb408 and is absent from xlat12_tables.h
         * entirely. The only route to gfx12 0xb410/0xb414 is xlat12_tables.h:124,126: gfx10 0xb420/0xb424 =
         * SPI_SHADER_PGM_LO/HI_HS, moved unchanged - Apple's OWN merged-HS program address, not a spare slot. When
         * the stream's own dwords there are both zero it is unused this draw and ours to fill; when either is
         * non-zero Apple has a real program address there, and the zero-check below refuses to write over it.
         * WHY PS IS *NOT* WRITTEN, against's proposal. On gfx12 RADV also puts the pointer in
         * SPI_SHADER_USER_DATA_PS_0/1 (0xb030/0xb034), but Apple's fragment ABI is not RADV's: in the captured textured
         * segments 5 and 6 of fixture_census1_suite.h, 0xb034 carries the class-19 descriptor TABLE (value 4) and
         * 0xb040 / 0xb048 the texture and sampler indices. Overwriting the PS pair was written and MEASURED here and it
         * destroys that binding - the test "textured segment N keeps the class-19 table and the texture and sampler
         * indices" fails. So the PS destination stays Apple's, and ring_ptr_stages records that bit 1 is never set.
         * The positions come from the caller's DPair, recorded by d_ptr_note at every SET_SH_REG(_INDEX) emit, so they
         * name the LAST write to each register in this region; `ptr_seen` bit k = ptr_pos[k] is valid (k = PS lo, PS hi,
         * HS lo, HS hi). A pair the stream never wrote is NOT written at all, and ring_ptr_stages says so. */
        if (ptr_pos && (ptr_seen & 0xCu) == 0xCu && ptr_pos[2] < g0 && ptr_pos[3] < g0) {
            if (e->out[ptr_pos[2]] == 0u && e->out[ptr_pos[3]] == 0u) {
                e->out[ptr_pos[2]] = (uint32_t)ex->gs_sgpr0_va;             /* SPI_SHADER_PGM_LO_HS (dw 0x2d04) */
                e->out[ptr_pos[3]] = (uint32_t)(ex->gs_sgpr0_va >> 32);     /* SPI_SHADER_PGM_HI_HS (dw 0x2d05) */
                ds->ring_ptr_stages |= 2u;
            } else {
                ds->ring_ptr_stages |= 8u;   /* fix: Apple's own HS program address was already there - refuse, do not clobber */
            }
        }
    }
    if (ex->flags & XLAT12_EXTRA_PREAMBLE) {   /* 0.0.218: the gfx12 preamble delta, xlat12_ib.h */
        static const struct { uint32_t a, v; } pre[] = {
            { 0xb0c0u, 0x00000007u },                                                      /* SPI_SHADER_REQ_CTRL_PS (ac_cmdbuf.c:661) */
            { 0xb0c8u, 0u }, { 0xb0ccu, 0u }, { 0xb0d0u, 0u }, { 0xb0d4u, 0u },            /* USER_ACCUM_PS_0-3 (:664-667) */
            { 0xb2c8u, 0u }, { 0xb2ccu, 0u }, { 0xb2d0u, 0u }, { 0xb2d4u, 0u },            /* USER_ACCUM_ESGS_0-3 (:674-677) */
            { 0xb4c8u, 0u }, { 0xb4ccu, 0u }, { 0xb4d0u, 0u }, { 0xb4d4u, 0u },            /* USER_ACCUM_LSHS_0-3 (:684-687) */
            { 0x2882cu, 0u },                                                              /* PA_SU_PRIM_FILTER_CNTL */
            { 0x28a50u, 0u }, { 0x28a70u, 0u }, { 0x28a80u, 0u },                          /* GE_SE/IA/WD_ENHANCE (:759-761) */
            { 0x28c4cu, 0x00800000u },                                                     /* PA_SC_BINNER_CNTL_2 ENABLE_PING_PONG_BIN_ORDER */
            { 0x30950u, 0x7F9A80E1u },                                                     /* GE_GS_THROTTLE */
            { 0x30980u, 0u },                                                              /* GE_USER_VGPR_EN */
            { 0x31128u, 0x00008A4Du }, { 0x3112cu, 0x00401123u },                          /* SPI_GRP_LAUNCH_GUARANTEE_ENABLE/CTRL */
        };
        const uint32_t p0 = e->n;
        for (uint32_t k = 0; k < sizeof pre / sizeof pre[0]; k++)
            if ((s = d_add(e, pre[k].a, 0u, pre[k].v)) != 0u) return s;
        d_close(e);
        ds->preamble_dwords = e->n - p0;
    }
    if (ex->flags & XLAT12_EXTRA_RASTER) {   /* 0.0.220: the raster/CB delta's extra-block writes, xlat12_ib.h */
        const uint32_t r0 = e->n;
        d_close(e);
        if ((s = d_add(e, 0x283d0u, 0u, 0u)) != 0u) return s;                                   /* PA_SC_VRS_OVERRIDE_CNTL */
        if ((s = d_add(e, 0x283e0u, 0u, 0u)) != 0u) return s;                                   /* PA_SC_VRS_INFO */
        if ((s = d_add(e, 0x28bc0u, 0u, 0u)) != 0u) return s;                                   /* PA_SC_HISZ_RENDER_OVERRIDE */
        if ((s = d_add(e, 0x28f00u, 0u, XLAT12_CB_MEM0_INFO)) != 0u) return s;                  /* CB_MEM0_INFO */
        d_close(e);
        ds->raster_dwords = e->n - r0;
    }
    /* build 0.0.502 (xlat12_ib.h XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION): mesa's gfx12 preamble value
     * (ac_cmdbuf.c:702), with the RING - not under XLAT12_EXTRA_RASTER, which is a switch (27, off by default). Every
     * translation the kext's armed policy makes carries ring_va (gfxsrc_policy counts segsWithout, which must be 0: RUN J
     * translated 3,624 segments WITH a ring and 0 without), so every armed translation gets it; a caller with no ring
     * (host suites, the kext's own suite path) gets no gfx12 NGG state from this block at all, and none of this either.
     * THE FALLBACK: when region 0 already wrote it in front of the stream's DB_SHADER_CONTROL (d_vrs_prefollow, 1 dword),
     * `vrs_written` is 1 and nothing is added here. Region 0 only (this function's one call site), so either way it
     * precedes the translation's first draw; no stream write can reach 0x28068 afterwards (no table row lands there), and
     * inside a unit d_unit_blockreg refuses any that would. */
    if (ex->ring_va && !vrs_written) {
        d_close(e);
        if ((s = d_add(e, XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION, 0u, 0u)) != 0u) return s;   /* DB_SPI_VRS_CENTER_LOCATION = 0 */
        d_close(e);
    }
    ds->ring_dwords = e->n - n0;
    return 0;
}

/* 0.0.389 (notes 880 H6, 881): the gfx12-ONLY SC register that has no gfx10.3 source at all, emitted beside the
 * PA_SC_HIZ_INFO the REUSED row produces. Mesa writes PA_SC_HISZ_CONTROL for EVERY gfx12 pixel shader, not only a
 * depth one: radv_shader.c `regs->ps.pa_sc_hisz_control = S_028BBC_ROUND(2); /+ required minimum value +/` and
 * radeonsi si_state_shaders.cpp `shader->ps.pa_sc_hisz_control = S_028BBC_ROUND(2);` - both unconditional inside
 * their `gfx_level >= GFX12` branch, with CONSERVATIVE_Z_EXPORT added ONLY when the fragment shader declares a
 * depth layout. gfx12.json PA_SC_HISZ_CONTROL fields are ROUND [0:2] and CONSERVATIVE_Z_EXPORT [3:4], so a
 * colour-only pass is exactly ROUND(2) = 0x2. It is unreachable from the table (no gfx10.3 register has this
 * address) and is therefore listed in d_policy_g12, like every other synthesized gfx12 destination.
 * It is emitted ONCE per stream write of the reused pair, in its own SET_CONTEXT_REG packet (ctx 0x2ef is not
 * contiguous with 0x2e5/0x2e6), and NOT under any flag: it is part of the same defined-SC-state change. */
static int d_hisz_follow(uint32_t g12, uint32_t *f12, uint32_t *fv)
{
    /* Hung off the SECOND of the reused pair (PA_SC_HIS_INFO), not the first. ctx 0x2ef is contiguous with
     * neither, so the packet costs 3 dwords wherever it goes; hanging it off PA_SC_HIZ_INFO would additionally
     * SPLIT the stream's own 0x2e5+0x2e6 run into two packets and cost 3 more. */
    if (g12 != 0x28b98u) return 0;                 /* gfx12 PA_SC_HIS_INFO, from xlat12_reused.h */
    *f12 = XLAT12_G12_PA_SC_HISZ_CONTROL; *fv = XLAT12_PA_SC_HISZ_CONTROL; return 1;
}

/* 0.0.220: XLAT12_EXTRA_RASTER's follow-on write after one of the stream's own writes, xlat12_ib.h */
static int d_follow(uint32_t g10, uint32_t val, uint32_t *g12, uint32_t *v12)
{
    if (g10 == 0x28c6cu) { *g12 = 0x28c68u; *v12 = (val >> 26) & 0xFu; return 1; }       /* CB_COLOR0_VIEW -> VIEW2 MIP_LEVEL */
    if (g10 == 0x28c74u) { *g12 = 0x28c70u; *v12 = XLAT12_CB0_FDCC_CONTROL; return 1; }  /* CB_COLOR0_ATTRIB -> FDCC_CONTROL */
    return 0;
}

const xlat12_draw_profile *xlat12_ib_m2tri_profile(void)
{
    /* 0.0.222: VS RSRC1_GS 0x020F0000. The merged NGG stage runs in CU mode (WGP_MODE 0): radeonsi compiles every
     * shader with wgp_mode false (gfx/si_shader_llvm.c:174), RADV's radv_should_use_wgp_mode returns false for NGG above gfx10
     * ("can hang ... chips that disable exactly 1 CU per SA for GS" - our RSRC3_GS 0xfffffdfd does), and air-gfx.py now compiles
     * the stage with +cumode, whose register note is 0x020F0000 with byte-identical code. Before 0.0.222: 0x0A0F0000 (WGP_MODE 1).
     * re/graphics/g2/tri/m2tri/manifest.json (the compiler's pair): VS .registers RSRC1_GS 0x0A0F0000 (pre-cumode),
     * RSRC2_GS 0; PS .registers RSRC1_PS 0x020F0000, RSRC2_PS 0, SPI_PS_INPUT_ENA 1, SPI_PS_INPUT_ADDR 1.
     * 0.0.215 (review report 8,): the manifest's "0x28B54": "0x00400000" is LLVM's PAL fragment (the wave-size
     * contribution only), NEVER a pipeline register value. gfx12 VGT_SHADER_STAGES_EN for a wave32 passthrough VS
     * that sends no GS_ALLOC_REQ is PRIMGEN_PASSTHRU_NO_MSG | GS_W32_EN = 0x04400000 (si_state_shaders.cpp:1332-1339;
     * the pairing ac_nir_lower_ngg.c:1604-1617), and VGT_GS_OUT_PRIM_TYPE is TRISTRIP 2.
     * Synthesized, radeonsi gfx12 for a passthrough VS (workgroup 128,
     * triangles, no parameter exports, PS without interpolants): GE_CNTL = PRIMS_PER_SUBGRP 128 | VERTS_PER_SUBGRP 128
     * | PRIM_GRP_SIZE 256 | DIS_PG_SIZE_ADJUST_FOR_STRIP; GE_MAX_OUTPUT_PER_SUBGROUP 128; RSRC4_GS = LATE_ALLOC_GS 127
     * | GLG_FORCE_DISABLE | WAVE_LIMIT 0x3ff; RSRC4_PS = WAVE_LIMIT 0x3ff | LDS_GROUP_SIZE 1; GS_OUT_CONFIG_PS =
     * NO_PC_EXPORT. ISA heads: the first four dwords of each packed record's blob B (sha256 10a69d35.., 27089d1c..).
     * 0.0.219 (review report 10): m2_tri_vs rebuilt on the gfx12 merged NGG layout (eight system SGPRs s0..s7,
     * user data from s8): its head reads merged_wave_info from s3 into s0, `s_bfe_u32 s0, s3, 0x80008` (llvm-objdump). */
    static const xlat12_draw_profile p = {
        0x020F0000u, 0x00000000u, 0x04400000u,   /* 0.0.222: RSRC1_GS WGP_MODE clear - CU mode, as both Mesa drivers on gfx12 NGG */
        0x020F0000u, 0x00000000u, 0x00000001u, 0x00000001u,
        0xA0010080u, 0x00000080u, 0x007F0BFFu, 0x000007FFu, 0x00000400u,
        0x19FC0123u, 0x00000001u, 0x00000001u, 0x00000000u,
        0x00000002u,
        0x00000001u,
        /* 0.0.223 (review report 11): both vertex heads now open with the EXEC = ~0 prologue every Mesa compiler emits for
         * merged/NGG stages (llvm.amdgcn.init.exec(-1) -> s_mov_b32 exec_lo, -1). Taken from the built objects with llvm-objdump:
         * m2_tri_vs.pal.o +0x00 BEFE00C1 D71F0001 020100C1 9300FF03 (packed sha256 efa5d224..), m2_tri_vs_rec.pal.o +0x00 BEFE00C1
         * 7E0E0300 D71F0000 020100C1. The 0.0.219-0.0.222 heads (d71f0001.. / 7e0e0300 d71f0000..) are no longer accepted, nor is
         * the absolute instrument, whose head was the old m2_tri_vs's. */
        { 0xbefe00c1u, 0xd71f0001u, 0x020100c1u, 0x9300ff03u },   /* s_mov_b32 exec_lo, -1 ; v_mbcnt_lo v1, -1, 0 ; s_bfe s0, s3 */
        { 0xa400fff2u, 0x3e800000u, 0xa401f280u, 0xbf87051au },
        { 0xbefe00c1u, 0x7e0e0300u, 0xd71f0000u, 0x020100c1u },   /* s_mov_b32 exec_lo, -1 ; v_mov v7, v0 ; v_mbcnt_lo v0, -1, 0 */
        0ull,   /* 0.0.311: vs_pgm_va - the tri suite relocates nothing, so its output is byte-identical to 0.0.310 */
        0u,     /* 0.0.313: vs_drops_params - tri's stages export what their fragment stages read */
        0u, 0u, /*: ps_inline_tex1 / _samp1 - tri's fragment stages take no inline record */
        0u,     /* M4-DESC-TABLE-IMPL: ps_table_abi1 - tri's fragment stages read no class-19 table */
        0u,     /* 0.0.391: vs_abi_ptr1 - tri's vertex stages have no ABI pointer row */
        XLAT12_PS_ID_NONE, /* 0.0.398: the base profile carries no RESOLVED fragment identity, so the
                            * fill-colour retarget can never fire on it; a resolver's per-program answer sets it */
        0u, 0u  /* D4' (D4-PRIME.md item 2): ps_readset1 / vs_readset1 - tri's stages have no read-set row */
    };
    return &p;
}

/* The gfx12 destinations the draw policy itself writes (re-homed, overridden, synthesized). */
static int d_policy_g12(uint32_t a)
{
    return a == 0xb210u || a == 0xb214u ||                                                   /* 0.0.219 merged GS s0:s1 */
           a == 0xb410u || a == 0xb414u ||   /* merged HS s0:s1 (gfx12 regSPI_SHADER_PGM_LO/HI_HS; the PS pair
                                              * 0xb030/0xb034 is already inside the USER_DATA_PS window below) */
           /* 0.0.306: the user-data windows are 0..31, not 0..11 - see d_reg. The verifier's own bound was
            * the second place the 0..11 assumption lived, and it caught the widened writes before any test did. */
           (a >= 0xb030u && a <= 0xb0acu) ||   /* SPI_SHADER_USER_DATA_PS_0..31, the same registers on both parts */
           (a >= 0xb430u && a <= 0xb4acu) ||   /* SPI_SHADER_USER_DATA_HS_0..31, identical on gfx12 */
           (a >= 0xb900u && a <= 0xb93cu) ||   /* COMPUTE_USER_DATA_0..15, identical on gfx12 */
           a == 0x28c68u || a == 0x28c70u || a == 0x283d0u || a == 0x283e0u || a == 0x28bc0u || a == 0x28f00u ||   /* 0.0.220 */
           a == XLAT12_G12_PA_SC_HISZ_CONTROL ||   /* 0.0.389: synthesized beside PA_SC_HIZ_INFO, see d_hisz_follow */
           a == XLAT12_G12_DB_SPI_VRS_CENTER_LOCATION ||   /* 0.0.502: the last packet of every d_rings block */
           a == 0xb224u || a == 0xb218u || a == 0xb228u || a == 0xb22cu || (a >= 0xb230u && a <= 0xb2acu) ||
           a == 0x28c44u || a == 0x28b4cu || a == 0x28b38u || a == 0x28b3cu ||
           a == 0xb028u || a == 0xb02cu || a == 0x2865cu || a == 0x28660u || a == 0x3096cu || a == 0x28a98u ||
           a == 0x287fcu || a == 0xb01cu || a == 0xb0c4u || a == 0xb220u || a == 0x30998u || a == 0x28648u ||
           (a >= 0x31110u && a <= 0x3111cu) || (a >= 0x309a0u && a <= 0x309acu) || a == 0xb21cu ||  /* 0.0.217 d_rings */
           a == 0xb0c0u || (a >= 0xb0c8u && a <= 0xb0d4u) || (a >= 0xb2c8u && a <= 0xb2d4u) || (a >= 0xb4c8u && a <= 0xb4d4u) ||
           a == 0x2882cu || a == 0x28a50u || a == 0x28a70u || a == 0x28a80u || a == 0x28c4cu || a == 0x30950u ||
           a == 0x30980u || a == 0x31128u || a == 0x3112cu;                                         /* 0.0.218 preamble delta */
}

/* 1 when `a` is the gfx12 destination of some identical / moved / field_repack table entry. */
static int d_table_g12(uint32_t a)
{
    for (uint32_t i = 0; i < xlat12_table_len(); i++) {
        uint32_t g10 = 0, g12 = 0, cls = 0; const char *nm = 0;
        if (!xlat12_table_entry(i, &g10, &g12, &cls, &nm)) continue;
        if (g12 == a && (cls == XLAT12_CLS_IDENTICAL || cls == XLAT12_CLS_MOVED || cls == XLAT12_CLS_FIELD_REPACK ||
                         cls == XLAT12_CLS_REUSED))
            return 1;
    }
    return 0;
}

/* build 0.0.540 item 5 (xlat12_ib.h XLAT12_EXTRA_TBLCACHE; switch 97) — THE SAME QUESTION FROM A SORTED CACHE, built once.
 * d_tc_state: 0 unbuilt, 1 being built (by the one thread whose compare-and-swap claimed it), 2 built (d_tc_g12[0..d_tc_n) sorted,
 * published by the release store the readers' acquire load pairs with), 3 the table outgrew XLAT12_TC_CAP (never built: every ask
 * answers from the linear walk). No allocation, no lock, no wait: a translation that finds it unbuilt claims and builds it (668 rows,
 * once per boot) or, if another thread holds the claim, answers from the walk. */
static uint32_t d_tc_g12[XLAT12_TC_CAP];
static uint32_t d_tc_n;
static uint32_t d_tc_state;
static int d_tc_cls(uint32_t cls)
{
    return cls == XLAT12_CLS_IDENTICAL || cls == XLAT12_CLS_MOVED || cls == XLAT12_CLS_FIELD_REPACK || cls == XLAT12_CLS_REUSED;
}
static void d_tc_build(void)
{
    uint32_t want = 0u;
    if (!__atomic_compare_exchange_n(&d_tc_state, &want, 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    uint32_t nc = 0u;
    for (uint32_t i = 0; i < xlat12_table_len(); i++) {
        uint32_t g10 = 0, g12 = 0, cls = 0; const char *nm = 0;
        if (!xlat12_table_entry(i, &g10, &g12, &cls, &nm) || !d_tc_cls(cls)) continue;
        if (nc >= XLAT12_TC_CAP) { __atomic_store_n(&d_tc_state, 3u, __ATOMIC_RELEASE); return; }
        d_tc_g12[nc++] = g12;
    }
    for (uint32_t i = 1; i < nc; i++) {   /* insertion sort, once */
        const uint32_t v = d_tc_g12[i];
        uint32_t j = i;
        while (j && d_tc_g12[j - 1u] > v) { d_tc_g12[j] = d_tc_g12[j - 1u]; j--; }
        d_tc_g12[j] = v;
    }
    d_tc_n = nc;
    __atomic_store_n(&d_tc_state, 2u, __ATOMIC_RELEASE);
}
static int d_table_g12_tc(uint32_t a)
{
    uint32_t st = __atomic_load_n(&d_tc_state, __ATOMIC_ACQUIRE);
    if (st == 0u) { d_tc_build(); st = __atomic_load_n(&d_tc_state, __ATOMIC_ACQUIRE); }
    if (st != 2u) return d_table_g12(a);
    uint32_t lo = 0u, hi = d_tc_n;
    while (lo < hi) {
        const uint32_t m = lo + ((hi - lo) >> 1);
        if (d_tc_g12[m] == a) return 1;
        if (d_tc_g12[m] < a) lo = m + 1u; else hi = m;
    }
    return 0;
}
uint32_t xlat12_ib_tblcache_answer(uint32_t a, int *linear, int *cached)
{
    if (linear) *linear = d_table_g12(a);
    if (cached) *cached = d_table_g12_tc(a);
    return __atomic_load_n(&d_tc_state, __ATOMIC_ACQUIRE);
}

/* build 0.0.535: xlat12_ib_draw_verify's walk, with `fill` 1 admitting exactly the NCLEAR fill packet
 * (xlat12_ib_nclear_pkt_ok) - only the translation that carries XLAT12_EXTRA_NCLEAR asks with 1.
 * build 0.0.540 item 5: `tc` 1 (only the translation that carries XLAT12_EXTRA_TBLCACHE) asks d_table_g12's question of its
 * cache; 0 asks d_table_g12 itself, as 0.0.539. */
static uint32_t d_verify(const uint32_t *out, uint32_t n, uint32_t fill, uint32_t tc, uint32_t *bad_addr, uint32_t *bad_op);
uint32_t xlat12_ib_draw_verify(const uint32_t *out, uint32_t n, uint32_t *bad_addr, uint32_t *bad_op)
{
    return d_verify(out, n, 0u, 0u, bad_addr, bad_op);
}
uint32_t xlat12_ib_draw_verify_ex(const uint32_t *out, uint32_t n, uint32_t flags, uint32_t *bad_addr, uint32_t *bad_op)
{
    return d_verify(out, n, (flags & XLAT12_EXTRA_NCLEAR) ? 1u : 0u, (flags & XLAT12_EXTRA_TBLCACHE) ? 1u : 0u, bad_addr, bad_op);
}
static uint32_t d_verify(const uint32_t *out, uint32_t n, uint32_t fill, uint32_t tc, uint32_t *bad_addr, uint32_t *bad_op)
{
    uint32_t i = 0;
    if (bad_addr) *bad_addr = 0;
    if (bad_op) *bad_op = 0xFFFFFFFFu;
    if (!out) return XLAT12_ERR_ARG;
    while (i < n) {
        const uint32_t h = out[i], l = plen_at(out, i, n);
        if (!l) { if (bad_op) *bad_op = h; return XLAT12_IB_ERR_VERIFY; }
        if (h == XLAT12_IB_NOP || PT(h) == 2u || PO(h) == OP_NOP) { i += l; continue; }
        const uint32_t op = PO(h);
        int ok = 0;
        if (op == OP_CONTEXT_CONTROL) ok = ctxctl_is_proven(&out[i], l);
        else if (op == OP_WRITE_DATA || op == OP_WAIT_REG_MEM || op == OP_COPY_DATA) ok = operand_ok(&out[i], l);
        else if (op == OP_DISPATCH_DIRECT) ok = 0;
        else if (op == OP_DMA_DATA) ok = fill && xlat12_ib_nclear_pkt_ok(&out[i], l);   /* build 0.0.535 */
        else if (is_passthrough(op)) ok = 1;
        else if (is_set(op)) {
            ok = 1;
            const uint32_t base = d_base(op), off = out[i + 1] & 0xFFFFu;
            if ((op == OP_SET_SH_REG_INDEX || op == OP_SET_UCONFIG_REG_INDEX) && (out[i + 1] & 0x0FFF0000u)) ok = 0;
            for (uint32_t k = 0; ok && k + 2u < l; k++) {
                const uint32_t a = (base + off + k) << 2;
                if (d_set_op(a) != (op == OP_SET_SH_REG_INDEX ? OP_SET_SH_REG :
                                    op == OP_SET_UCONFIG_REG_INDEX ? OP_SET_UCONFIG_REG : op) ||
                    !(d_policy_g12(a) || (tc ? d_table_g12_tc(a) : d_table_g12(a)))) {
                    ok = 0;
                    if (bad_addr) *bad_addr = a;
                }
            }
        }
        if (!ok) { if (bad_op) *bad_op = op; return XLAT12_IB_ERR_VERIFY; }
        i += l;
    }
    return 0;
}

int xlat12_ib_find_set(const uint32_t *buf, uint32_t n, uint32_t addr, uint32_t *val)
{
    int found = 0;
    uint32_t i = 0;
    while (buf && i < n) {
        const uint32_t h = buf[i], l = plen_at(buf, i, n);
        if (!l) break;
        if (h != XLAT12_IB_NOP && PT(h) == 3u && is_set(PO(h))) {
            const uint32_t base = d_base(PO(h)), off = buf[i + 1] & 0xFFFFu;
            for (uint32_t k = 0; k + 2u < l; k++)
                if (((base + off + k) << 2) == addr) { if (val) *val = buf[i + 2u + k]; found = 1; }
        }
        i += l;
    }
    return found;
}

uint32_t xlat12_ib_translate_draw(const xlat12_draw_profile *pf, const uint32_t *in, uint32_t n, uint32_t *out,
                                  uint32_t *out_len, xlat12_draw_stats *ds)
{
    return xlat12_ib_translate_draw_ex(pf, 0, in, n, out, out_len, ds);
}
