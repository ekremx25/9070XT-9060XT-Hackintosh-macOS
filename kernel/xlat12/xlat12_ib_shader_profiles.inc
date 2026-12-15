// xlat12_ib_shader_profiles.inc — part of xlat12_ib.c: shader identities, ABI lookups and draw profiles
uint32_t xlat12_ib_shader_fnv(const uint32_t *d, uint32_t n)
{
    uint32_t h = 2166136261u;
    for (uint32_t k = 0; d && k < n; k++) { h ^= d[k]; h *= 16777619u; }
    return h;
}
uint32_t xlat12_shader_id_count(void) { return XLAT12_SHADER_ID_COUNT; }
/* build 0.0.504: for the kext's once-per-boot idcap line (xlat12_readset.h is private to this file). */
uint32_t xlat12_readset_count(void) { return XLAT12_READSET_COUNT; }
uint32_t xlat12_readset_ptr_max(void) { return XLAT12_READSET_PTR_MAX; }
uint32_t xlat12_shader_id_max_ndw(void) { return XLAT12_SHADER_ID_MAX_NDW; }

/* 0.0.307: which identities a caller that can read only `cap` dwords is unable to match. Before this, the one
 * caller compared the table's GLOBAL maximum against its buffer and, if the maximum was larger, stopped matching
 * EVERYTHING - silently, with no error, so the suite would simply report every program as "NOT ours". Adding one long
 * program to the table would have done that to the programs that already worked. The cap is now per entry and the caller
 * names what it cannot reach. Returns the count of over-cap entries; for i < that count fills *name and *ndw. */
uint32_t xlat12_shader_id_over_cap(uint32_t cap, uint32_t i, const char **name, uint32_t *ndw)
{
    uint32_t n = 0;
    for (uint32_t k = 0; k < XLAT12_SHADER_ID_COUNT; k++) {
        if (kXlat12ShaderIds[k].ndw <= cap) continue;
        if (n == i) {
            if (name) *name = kXlat12ShaderIds[k].name;
            if (ndw) *ndw = kXlat12ShaderIds[k].ndw;
        }
        n++;
    }
    return n;
}
const char *xlat12_shader_id_name(int id)
{
    return (id >= 0 && (uint32_t)id < XLAT12_SHADER_ID_COUNT) ? kXlat12ShaderIds[id].name : "none";
}
/* 0.0.434 (an internal design note Part 1): see xlat12_ib.h. */
int xlat12_shader_id_row(uint32_t i, uint32_t *stage, uint32_t *ndw, uint32_t head[4])
{
    if (i >= XLAT12_SHADER_ID_COUNT || !stage || !ndw || !head) return 0;
    const xlat12_shader_id *s = &kXlat12ShaderIds[i];
    *stage = s->stage;
    *ndw = s->ndw;
    head[0] = s->head[0]; head[1] = s->head[1]; head[2] = s->head[2]; head[3] = s->head[3];
    return 1;
}
int xlat12_shader_id_match(uint32_t stage, const uint32_t *code, uint32_t n)
{
    for (uint32_t k = 0; code && n >= 4u && k < XLAT12_SHADER_ID_COUNT; k++) {
        const xlat12_shader_id *s = &kXlat12ShaderIds[k];
        if (s->stage != stage || s->ndw > n || s->ndw < 4u) continue;
        if (code[0] != s->head[0] || code[1] != s->head[1] || code[2] != s->head[2] || code[3] != s->head[3]) continue;
        if (code[s->ndw - 1u] != 0xBFB00000u) continue;                       /* gfx12 s_endpgm */
        if (xlat12_ib_shader_fnv(code, s->ndw) == s->fnv) return (int)k;
    }
    return -1;
}
uint32_t xlat12_ib_ps_user_data(const uint32_t *in, uint32_t n, uint32_t *vals, uint32_t *mask)
{
    if (!in || !vals || !mask) return 0;
    for (uint32_t k = 0; k < XLAT12_PS_USER_DATA_SLOTS; k++) vals[k] = 0;
    *mask = 0;
    uint32_t seen = 0;
    for (uint32_t i = 0; i + 1u < n; ) {
        const uint32_t h = in[i];
        if ((h >> 30) != 3u) { i++; continue; }                      /* TYPE2 NOP (and anything else) is one dword */
        const uint32_t len = ((h >> 16) & 0x3FFFu) + 2u;
        if (i + len > n) break;
        const uint32_t op = (h >> 8) & 0xFFu;
        if ((op == OP_SET_SH_REG || op == OP_SET_SH_REG_INDEX) && !(PF(h) & 2u) && len >= 3u) {
            const uint32_t off = in[i + 1] & 0xFFFFu;               /* dwords from the 0x2c00 SH base */
            for (uint32_t q = 0; q + 2u < len; q++) {
                const uint32_t slot = off + q;
                if (slot >= XLAT12_PS_USER_DATA_OFF && slot < XLAT12_PS_USER_DATA_OFF + XLAT12_PS_USER_DATA_SLOTS) {
                    const uint32_t k = slot - XLAT12_PS_USER_DATA_OFF;
                    if (!((*mask >> k) & 1u)) seen++;
                    *mask |= 1u << k;
                    vals[k] = in[i + 2u + q];
                }
            }
        }
        i += len;
    }
    return seen;
}

/* (xlat12_ib.h): a lookup by the identity's own (stage, ndw, fnv); no row is UNPROVEN, and UNPROVEN is not free. */
uint32_t xlat12_shader_id_desc_class(int id)
{
    if (id < 0 || (uint32_t)id >= XLAT12_SHADER_ID_COUNT) return XLAT12_DESCCLS_UNPROVEN;
    const xlat12_shader_id *s = &kXlat12ShaderIds[id];
    for (uint32_t i = 0; i < XLAT12_SHADER_DESC_COUNT; i++)
        if (kXlat12ShaderDesc[i].stage == s->stage && kXlat12ShaderDesc[i].ndw == s->ndw && kXlat12ShaderDesc[i].fnv == s->fnv)
            return kXlat12ShaderDesc[i].cls;
    return XLAT12_DESCCLS_UNPROVEN;
}

int xlat12_shader_id_desc_inline(int id, uint32_t *tex, uint32_t *samp)
{
    if (id < 0 || (uint32_t)id >= XLAT12_SHADER_ID_COUNT) return 0;
    const xlat12_shader_id *s = &kXlat12ShaderIds[id];
    if (s->stage != 0u) return 0;
    for (uint32_t i = 0; i < XLAT12_SHADER_DESC_COUNT; i++)
        if (kXlat12ShaderDesc[i].stage == s->stage && kXlat12ShaderDesc[i].ndw == s->ndw && kXlat12ShaderDesc[i].fnv == s->fnv) {
            if (kXlat12ShaderDesc[i].cls != XLAT12_DESCCLS_IMAGE || kXlat12ShaderDesc[i].inl_tex == 0xffu) return 0;
            if (tex) *tex = kXlat12ShaderDesc[i].inl_tex;
            if (samp) *samp = kXlat12ShaderDesc[i].inl_samp;
            return 1;
        }
    return 0;
}

/*: a fragment profile's inline slots (+1 encoded, 0 = none) from its identity's annotation. */
static void d_inline_fill(int id, xlat12_draw_profile *out)
{
    uint32_t t = 0xffu, sm = 0xffu;
    out->ps_inline_tex1 = 0u; out->ps_inline_samp1 = 0u;
    if (xlat12_shader_id_desc_inline(id, &t, &sm)) {
        out->ps_inline_tex1 = t + 1u;
        out->ps_inline_samp1 = sm == 0xffu ? 0u : sm + 1u;
    }
}

/* M4-DESC-TABLE-IMPL: the table ABI of a fragment identity, by the identity's own (ndw, fnv), and only for a row the machine-code
 * annotation classes IMAGE (xlat12_shader_desc.h). 0 = none. */
static uint32_t d_table_abi_of(int id)
{
    if (id < 0 || (uint32_t)id >= XLAT12_SHADER_ID_COUNT) return 0u;
    const xlat12_shader_id *s = &kXlat12ShaderIds[id];
    if (s->stage != 0u || xlat12_shader_id_desc_class(id) != XLAT12_DESCCLS_IMAGE) return 0u;
    for (uint32_t i = 0; i < D_TBL_ABIS; i++)
        if (kDTableAbi[i].ndw == s->ndw && kDTableAbi[i].fnv == s->fnv) return i + 1u;
    return 0u;
}

/* D4-PRIME-FIXES.md item 3(b)/item 4, ; generalised build 0.0.445 from "P's index
 * alone" to the small kDTblAbiGated list — see xlat12_ib.h's own comment. Pure; no state, no switch read - the
 * switch itself lives in the kext, which is the only thing that may decide what OFF means for hardware output.
 * P's own answer is UNCHANGED (still 1 for index 3, checked first in the list); U and Y (indices 4 and 5) are
 * ADDITIVE. */
int xlat12_table_abi_is_gated(uint32_t abi1)
{
    for (uint32_t i = 0; i < D_TBL_ABI_GATED_N; i++) if (kDTblAbiGated[i] == abi1) return 1;
    return 0;
}

/* build 0.0.470 (NO-SAMPLER-CLASS10.md section 3) — see xlat12_ib.h. DERIVED from the row's own fields (the same
 * predicates d_table_desc branches on), never from a hand list, so a future no-sampler or class-10 row is gated by the
 * kext's switch 51 the moment it exists. Pure; 0 for abi1 0 or out of range. */
int xlat12_table_abi_new_shape(uint32_t abi1)
{
    if (!abi1 || abi1 > D_TBL_ABIS) return 0;
    const DTableAbi *a = &kDTableAbi[abi1 - 1u];
    return d_tbl_c10(a) || d_tbl_nosamp(a);
}

/* build 0.0.470 — see xlat12_ib.h: the row count, a row's own shape check and its placement `need`, for tests
 * (the SAME d_tbl_row_ok / d_tbl_need d_table_desc calls). */
uint32_t xlat12_table_abi_count(void) { return (uint32_t)D_TBL_ABIS; }
int xlat12_table_abi_row_ok(uint32_t abi1)
{
    if (!abi1 || abi1 > D_TBL_ABIS) return 0;
    return d_tbl_row_ok(&kDTableAbi[abi1 - 1u]);
}
uint32_t xlat12_table_abi_need(uint32_t abi1)
{
    if (!abi1 || abi1 > D_TBL_ABIS) return 0u;
    return d_tbl_need(&kDTableAbi[abi1 - 1u]);
}
/* build 0.0.484 — see xlat12_ib.h: the row d_table_abi_of would pick for an identity with this (ndw, fnv), found the
 * SAME way (first row whose ndw and fnv both match), without needing that identity to be in xlat12_shader_ids.h. */
uint32_t xlat12_table_abi_find(uint32_t ndw, uint32_t fnv)
{
    for (uint32_t i = 0; i < D_TBL_ABIS; i++)
        if (kDTableAbi[i].ndw == ndw && kDTableAbi[i].fnv == fnv) return i + 1u;
    return 0u;
}

/* 0.0.391: the VERTEX ABI-pointer row of a vertex identity, by that identity's own (ndw, fnv)
 * AT STAGE 1. index + 1 into kXlat12AbiPtrs, 0 = none. This is the call site found missing: without it the three
 * vertex rows are data nothing reads, and ViewportToNDC's three buffer pointers are carried and never checked. */
static uint32_t d_vs_abi_ptr_of(int id)
{
    if (id < 0 || (uint32_t)id >= XLAT12_SHADER_ID_COUNT) return 0u;
    const xlat12_shader_id *s = &kXlat12ShaderIds[id];
    if (s->stage != 1u) return 0u;
    for (uint32_t i = 0; i < XLAT12_ABI_PTR_ROWS; i++)
        if (kXlat12AbiPtrs[i].ndw == s->ndw && kXlat12AbiPtrs[i].fnv == s->fnv && kXlat12AbiPtrs[i].stage == 1u)
            return i + 1u;
    return 0u;
}

/* D4' (an internal design note item 2) — THE xlat12_readset.h ROW of an identity, by that identity's own (ndw, fnv)
 * AT ITS OWN STAGE. index + 1 into kXlat12Readset, 0 = none (UNKNOWN, never "declares no pointers" -
 * xlat12_readset.h's own banner). Exactly the d_table_abi_of / d_vs_abi_ptr_of pattern, for either stage: the row's
 * OWN `stage` field (0 = fragment, 1 = vertex) is asked rather than assumed. proof_depth1_data_only /
 * proof_images_inline are NOT consulted here: this only finds the row; the caller (d_readset_accum, below) is where
 * admission is decided, so the decision stays in ONE place. */
static uint32_t d_readset_of(int id, uint32_t stage)
{
    if (id < 0 || (uint32_t)id >= XLAT12_SHADER_ID_COUNT) return 0u;
    const xlat12_shader_id *s = &kXlat12ShaderIds[id];
    if (s->stage != stage) return 0u;
    for (uint32_t i = 0; i < XLAT12_READSET_COUNT; i++)
        if (kXlat12Readset[i].ndw == s->ndw && kXlat12Readset[i].fnv == s->fnv && kXlat12Readset[i].stage == stage)
            return i + 1u;
    return 0u;
}

int xlat12_shader_id_desc_table(int id, uint32_t *table, uint32_t *ntex, uint32_t tex[2], uint32_t *samp)
{
    const uint32_t k = d_table_abi_of(id);
    if (!k) return 0;
    const DTableAbi *a = &kDTableAbi[k - 1u];
    /* build 0.0.470: a CLASS-10 row's texture indices are not user-data slots at all (they live in Apple's entry
     * table) and it has THREE, which this API's tex[2] cannot carry - a caller walking tex[t] for t < ntex would read
     * past its array. So this function does not describe a class-10 row: 0, exactly as for a program with no row. */
    if (d_tbl_c10(a)) return 0;
    if (table) *table = a->table;
    if (ntex) *ntex = a->ntex;
    if (tex) { tex[0] = a->tex[0]; tex[1] = a->tex[1]; }
    if (samp) *samp = a->samp;
    return 1;
}

int xlat12_shader_id_desc_free(int id)
{
    const uint32_t c = xlat12_shader_id_desc_class(id);
    return c == XLAT12_DESCCLS_NONE || c == XLAT12_DESCCLS_RING;
}

const char *xlat12_desc_class_name(uint32_t cls)
{
    static const char *const n[] = { "UNPROVEN", "NONE", "RING", "IMAGE", "BUFFER" };
    return cls < 5u ? n[cls] : "?";
}

int xlat12_shader_id_sampling(int id, uint32_t *desc, uint32_t *tex, uint32_t *samp)
{
    if (id < 0 || (uint32_t)id >= XLAT12_SHADER_ID_COUNT) return 0;
    const xlat12_shader_id *s = &kXlat12ShaderIds[id];
    if (s->stage != 0u || s->tex_slot == 0xffu || s->samp_slot == 0xffu || s->desc_slot == 0xffu) return 0;
    if (desc) *desc = s->desc_slot;
    if (tex) *tex = s->tex_slot;
    if (samp) *samp = s->samp_slot;
    return 1;
}

/* 0.0.309: fill ONE stage's fields from one identity, for the per-stage resolver
 * (xlat12_draw_extra.pgm_profile). `io` is the caller's two-element cache - io[0] vertex, io[1] fragment - kept across
 * calls because SPI_SHADER_GS_OUT_CONFIG_PS is the one field that depends on BOTH stages; this function updates the
 * entry for the stage it filled and recomputes that field from both. Calling it for a vertex identity and then a
 * fragment one, starting from the m2tri profile with io = {0,0}, produces exactly what xlat12_ib_profile_for(vs, ps)
 * produces - which the test asserts over every identity pair, so the two cannot drift apart. */
uint32_t xlat12_ib_profile_stage(int id, xlat12_draw_profile *out, uint32_t io[2])
{
    if (!out || !io || id < 0 || (uint32_t)id >= XLAT12_SHADER_ID_COUNT) return XLAT12_ERR_ARG;
    const xlat12_shader_id *e = &kXlat12ShaderIds[id];
    if (e->stage == 1u) {
        out->vs_rsrc1_gs = e->w[0]; out->vs_rsrc2_gs = e->w[1];
        for (uint32_t k = 0; k < 4u; k++) out->vs_isa_head[k] = e->head[k];
        out->vs_abi_ptr1 = d_vs_abi_ptr_of(id);   /* 0.0.391 */
        out->vs_readset1 = d_readset_of(id, 1u);  /* D4' (D4-PRIME.md item 2) */
        io[0] = e->io;
    } else {
        out->ps_rsrc1 = e->w[0]; out->ps_rsrc2 = e->w[1]; out->ps_input_ena = e->w[2]; out->ps_input_addr = e->w[3];
        for (uint32_t k = 0; k < 4u; k++) out->ps_isa_head[k] = e->head[k];
        io[1] = e->io;
        d_inline_fill(id, out);   /* */
        out->ps_table_abi1 = d_table_abi_of(id);   /* M4-DESC-TABLE-IMPL */
        out->ps_id = (uint32_t)id;   /* 0.0.398: the identity the fill-colour retarget gates on */
        out->ps_readset1 = d_readset_of(id, 0u);   /* D4' (D4-PRIME.md item 2) */
    }
    out->gs_out_config_ps = (io[0] ? ((io[0] - 1u) & 0x1Fu) : 0x400u) | ((io[1] & 0x3Fu) << 11);
    return 0;
}

uint32_t xlat12_ib_profile_for(int vs_id, int ps_id, xlat12_draw_profile *out)
{
    if (!out || vs_id < 0 || ps_id < 0 || (uint32_t)vs_id >= XLAT12_SHADER_ID_COUNT || (uint32_t)ps_id >= XLAT12_SHADER_ID_COUNT)
        return XLAT12_ERR_ARG;
    const xlat12_shader_id *v = &kXlat12ShaderIds[vs_id], *p = &kXlat12ShaderIds[ps_id];
    if (v->stage != 1u || p->stage != 0u) return XLAT12_ERR_ARG;
    const uint32_t *src = (const uint32_t *)xlat12_ib_m2tri_profile();
    uint32_t *dst = (uint32_t *)out;
    for (uint32_t k = 0; k < sizeof *out / sizeof(uint32_t); k++) dst[k] = src[k];
    out->vs_rsrc1_gs = v->w[0]; out->vs_rsrc2_gs = v->w[1];
    out->ps_rsrc1 = p->w[0]; out->ps_rsrc2 = p->w[1]; out->ps_input_ena = p->w[2]; out->ps_input_addr = p->w[3];
    for (uint32_t k = 0; k < 4u; k++) { out->vs_isa_head[k] = v->head[k]; out->ps_isa_head[k] = p->head[k]; }
    /* 0.0.226: SPI_SHADER_GS_OUT_CONFIG_PS from the records (xlat12_ib.h); m2tri gives 0x400, the profile's constant */
    out->gs_out_config_ps = (v->io ? ((v->io - 1u) & 0x1Fu) : 0x400u) | ((p->io & 0x3Fu) << 11);
    d_inline_fill(ps_id, out);   /*, as profile_stage does, so the two stay identical */
    out->ps_table_abi1 = d_table_abi_of(ps_id);   /* M4-DESC-TABLE-IMPL, likewise */
    out->vs_abi_ptr1 = d_vs_abi_ptr_of(vs_id);    /* 0.0.391, likewise */
    out->ps_id = (uint32_t)ps_id;                 /* 0.0.398, likewise */
    out->ps_readset1 = d_readset_of(ps_id, 0u);   /* D4' (D4-PRIME.md item 2), likewise */
    out->vs_readset1 = d_readset_of(vs_id, 1u);   /* D4' (D4-PRIME.md item 2), likewise */
    return 0;
}

void xlat12_attr_ring_descriptor(uint64_t va, uint32_t size, uint32_t desc[4])
{
    if (!desc) return;
    desc[0] = (uint32_t)va;
    desc[1] = ((uint32_t)(va >> 32) & 0xFFFFu) | (3u << 30);
    desc[2] = size;
    desc[3] = XLAT12_ATTR_DESC_WORD3;
}
