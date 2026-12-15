// xlat12_ib_descriptors.inc — part of xlat12_ib.c: descriptor table ABI, resource formats and allocation
/* ---- M4-DESC-TABLE-IMPL (xlat12_ib.h XLAT12_EXTRA_TABLE_DESC, default off) ------------------------------------------------
 * The class-19 table ABIs, read out of our own gfx1201 objects (llvm-objdump --mcpu=gfx1201; ndw/fnv recomputed from each
 * object's .text and equal to the identity rows ws_D_GPUPass / UberCompositeFragment). Both programs load ONLY the table's
 * +0x00 (image heap base) and +0x10 (sampler heap base), each as a raw 64-bit address, and index them with sext32(idx << 5) /
 * sext32(samp << 4); with samp bit 31 set they replace S# word 1 with the raw next slot:
 *   GPUPass  +0x24 F4002080 F8000010 s_load_b64 s[2:3], s[0:1], 0x10    +0x2c F4002380 F8000000 s_load_b64 s[14:15], s[0:1], 0x0
 *            +0x34 84008408 s_lshl_b32 s0, s8, 4   +0x38 84048504 s_lshl_b32 s4, s4, 5   +0x3c/+0x40 s_ashr_i32 ...,31 (sext)
 *            +0x84 A9800002 / +0x88 A984040E s_add_nc_u64   +0x8c s_load_b128 (S#)   +0x94 s_load_b256 (T# s4)
 *            +0x9c 84048506 s_lshl_b32 s4, s6, 5   +0xa0 85069F08 s_lshr_b32 s6, s8, 31   +0xb8 98010901 s_cselect_b32 s1, s1, s9
 *            +0xd0 A980040E s_add_nc_u64   +0xd8 F4006000 s_load_b256 (T# s6)
 *   Uber     +0x24 / +0x2c the same two s_load_b64   +0x34 84068408 s_lshl_b32 s6, s8, 4   +0x38 84048504 s_lshl_b32 s4, s4, 5
 *            +0x54 85089F08 s_lshr_b32 s8, s8, 31   +0x78 s_load_b128 (S#)   +0x80 s_load_b256 (T# s4)   +0x94 980D090D s_cselect_b32 s13, s13, s9 */
/* build 0.0.447, notes S5-COVERAGE-PART2.md Q1/Q4 step 5 — TWO NEW FIELDS for the class-11 shape (AI:
 * TmuaXh_Isrc_Isrc, work/AI/TmuaXh_Isrc_Isrc.abi.json - "s4:s5 sampler-index table (class 11, apiSlot 0)"): a
 * program with a DIRECT sampler-index SGPR (every row so far) sets `samptbl = 0xff` (sentinel, "no class-11
 * pointer") and `nsamp` is unused; a class-11 program instead points s[samptbl:samptbl+1] at a TABLE of `nsamp`
 * 8-byte {idx, w1} entries (one per texture, entry i at samptbl_va + 8*i - S5-COVERAGE-PART2.md Q1's own
 * disassembly citation for AI: "+0x1c ... s[4:5], null" and "+0x2c ... s[4:5], 0x8"), each used exactly like the
 * existing direct sampler SGPR (same 0x7fffffff mask, same <<4 shift into the class-19 table's OWN sampler heap
 * at table+0x10 - NOT a heap the class-11 pointer itself owns). `samptbl != 0xff` is what tells d_table_desc to
 * take this path instead of reading a->samp directly; every EXISTING row's byte layout is unchanged (samptbl added
 * at the struct's tail, so every existing initializer list still zero-fills it to 0, which this file re-defines as
 * "not 0xff" - see the explicit { ..., 0xffu, 0u } trailer each existing row gets below, so a zero-initialized
 * struct can never be silently misread as class-11). No shipped row sets samptbl yet (AI's own identity has not
 * shipped - notes S5-COVERAGE-PART2.md Q4 step 5 / the brief for this build task: "No entry for AI yet ... make
 * the mechanism table-driven so AI's entry is one row later"), so this path is UNREACHABLE from any real program
 * today and OFF-identity holds trivially. XLAT12_TDESC_TABLE_MAX_SAMP (xlat12_ib.h) bounds nsamp exactly as
 * D_TBL_ABIS bounds ntex (2, AI's own count). */
/* build 0.0.470 (an internal design note sections 1-2 and its ADDENDUM) — THE TWO NEW SHAPES, by GROWING
 * this struct rather than adding a second path (the design's decision: a parallel path would need a parallel branch at
 * every reader of ps_table_abi1, and a missed branch is a fail-open):
 *   - NO SAMPLER (T, AP, AR, AV, AW, AX): `samp == 0xff && samptbl == 0xff && textbl1 == 0`. The program image_loads
 *     through the table's image heap only; it never loads table+0x10 and reads no S#. Zero samplers are translated,
 *     nothing is placed at the shadow table's +0x10, and only the table pair and the texture index are redirected.
 *   - CLASS 10 (AZ): `textbl1 != 0` names the FIRST user-data slot + 1 of a 64-bit pointer to Apple's texture-INDEX
 *     table (the texture analogue of class 11's sampler-index table). Texture i's index is ONE dword at byte offset
 *     `tent[i]` of that table (NOT 8*i: AZ's own entries sit at 0x00 / 0x18 / 0x48, its ABI JSON `texture_table` and
 *     its disassembly's three `s_load_b32 ..., s[4:5], <off>`). A class-10 row's `tex[]` is {0xff, 0xff, 0xff}: any
 *     loop that forgets the class-10 branch and puts tex[i] into a slot list refuses SLOT_UNSEEN (fail-closed).
 * `tex[3]` (was tex[2]) because a class-10 row carries three textures; `textbl1` uses 0 = none (zero-fill is safe by
 * construction, unlike samptbl's 0xff sentinel). Every row is checked by d_tbl_row_ok before anything is read. */
typedef struct { uint32_t ndw, fnv; uint8_t table, ntex, tex[3], samp, samptbl, nsamp, textbl1, tent[3]; } DTableAbi;
/* build 0.0.513 ( ORDER (1),): kDTableAbi's ROWS are GENERATED - xlat12_dtable_rows.inc, written by
 * tools/auto-ws/emit_ws.py --policy adopt (main's 38 rows in main's ORDER, so every D_TBL_ABI_*_INDEX below keeps its meaning,
 * then the rows the generator adds, appended). The per-row notes that sat between the rows until 0.0.512 follow VERBATIM, in
 * the rows' order; each names its own row(s). `tools/auto-ws/emit_ws.py --check src/xlat12` (tools/conductor/suites.sh) fails
 * the day a row here drifts from the generated set. */
    /* D4-PRIME-FIXES.md item 3(b)/item 4,  — ws_P_TimgXh_Ialp
     * (re/pc-26.6.2/xlat/windowserver-r2/work/P/TimgXh_Ialp.abi.json, CONFIRMED against the JSON's own `user_data`
     * array): class 19 table at s0:s1, ONE texture at s8:s9 (api_slot 3, "texture location 3"), ONE sampler at
     * s10:s11 (api_slot 0, "sampler location 0") - the SAME GPUPass table shape with a single image instead of two.
     * GATED (xlat12_table_abi_is_gated, below): unlike every other row here, the kext only lets a match against
     * THIS row stand when its own switch is ON - see this function's own comment and AppleHardwareHook.cpp's
     * gfxsrc_pgm_profile. */
    /* build 0.0.445,  — ws_U_TvcmXh_Isrc (re/pc-26.6.2/xlat/windowserver-r2/work/U/TvcmXh_Isrc.abi.json,
     * CONFIRMED against the JSON's own `user_data` array AND its compiled gfx1201 disassembly, `llvm-objdump
     * --mcpu=gfx1201` over the SAME work/U/TvcmXh_Isrc.pal.o): class 19 table at s0:s1 (api_slot 2, "descriptor
     * table"), TWO textures - s8:s9 (api_slot 0, "texture location 0 (attachment_0)") and s10:s11 (api_slot 3,
     * "texture location 3 (img_tex_0A)") - ONE sampler at s12:s13 (api_slot 0, "sampler location 0 (img_samp_0)").
     * Disassembly (CONFIRMED, byte offsets into the .pal.o's own .text): +0x24 F4002080/F8000000 s_load_b64
     * s[2:3],s[0:1],0x0 (image heap base, table+0x0) and +0x3C F4002000/F8000010 s_load_b64 s[0:1],s[0:1],0x10
     * (sampler heap base, table+0x10) - the SAME split GPUPass/Uber/P use; +0x2C 84088508 s_lshl_b32 s8,s8,5 +
     * 0x34 86099F08 s_ashr_i32 s9,s8,31 (sext32(tex0_idx<<5)) and +0x44 840A850A s_lshl_b32 s10,s10,5 + 0x50
     * 860B9F0A s_ashr_i32 s11,s10,31 (sext32(tex3_idx<<5), same shift, second texture) and +0x80 8408840C
     * s_lshl_b32 s8,s12,4 (sext32(samp_idx<<4)); +0x74 A9880802 / +0x90 A9880A02 s_add_nc_u64 (heap base + shifted
     * index); +0x78 F4006404/F8000000 s_load_b256 s[16:23] (T# for texture 0, read by +0x98 D3C00021 image_load -
     * UNFILTERED, no sampler) and +0xAC F4006404/F8000000 s_load_b256 s[16:23] (T# for texture 3, read by +0xC8
     * E7C6C021 image_sample together with +0xA4 F4004000/F8000000 s_load_b128 s[0:3], the S#). Sampler-override
     * bit 31 checked at +0xB4/+0xBC/+0xC4 (s_lshr_b32/s_cmp_lg_u32/s_cselect_b32) - the SAME generic override
     * d_table_desc already declines on (`sv >> 31`), nothing new. Cross-checked against
     * xlat12_shader_ids.h's own ws_U_TvcmXh_Isrc row (desc_slot 0, tex_slot 8, samp_slot 12 - the row's own
     * single-tex/single-samp fields, consistent with the first of the two textures here) and
     * xlat12_shader_desc.h's row (class 3 IMAGE, n_image 2 - exactly the one image_load + one image_sample found
     * above). GATED (xlat12_table_abi_is_gated, below): needs switch 43 ON, exactly as P. */
    /* build 0.0.445,  — ws_Y_TkfhBvcmXh_Isrc (re/pc-26.6.2/xlat/windowserver-r2/work/Y/TkfhBvcmXh_Isrc.abi.json):
     * BYTE-IDENTICAL `user_data` shape to U's above (same roles at the same slots: table s0:s1 api_slot 2, texture
     * s8:s9 api_slot 0, texture s10:s11 api_slot 3, sampler s12:s13 api_slot 0) - this IS's "Y carries SIX
     * class-1/2 user words" (s8,s9,s10,s11,s12,s13): TWO textures, not one, so DTableAbi's two-texture form is
     * needed here too. CONFIRMED against Y's own disassembly (work/Y/TkfhBvcmXh_Isrc.pal.o, llvm-objdump
     * --mcpu=gfx1201): the SAME table+0x0 image-heap / table+0x10 sampler-heap split, at +0x30 F4002000/F8000000
     * s_load_b64 s[0:1],s[0:1],0x0 and +0x28 F4002180/F8000010 s_load_b64 s[6:7],s[0:1],0x10 (Y loads the SAMPLER
     * heap base first, into different registers - instruction order and register choice differ from U's, the ABI
     * shape does not); +0x38 840E840C s_lshl_b32 s14,s12,4 (sampler) and +0x3C 840A850A s_lshl_b32 s10,s10,5
     * (texture 3) with their +0x40/+0x44 s_ashr_i32 sign-extends, then +0x8C 84068508 s_lshl_b32 s6,s8,5 (texture
     * 0) - the SAME sext32(idx<<5)/sext32(idx<<4) shifts as U; +0xB0 E7C6C021 image_sample (texture-3 T# s[16:23]
     * + S# s[24:27]) and +0xC4 D3C00021 image_load (texture-0 T# s[8:15], UNFILTERED) - the SAME one-sample-plus-
     * one-load shape as U, exactly matching xlat12_shader_desc.h's row (class 3 IMAGE, n_image 2). Sampler-
     * override bit 31 checked at +0x90/+0x98/+0xA4, the same generic mechanism. Cross-checked against
     * xlat12_shader_ids.h's own ws_Y_TkfhBvcmXh_Isrc row (desc_slot 0, tex_slot 8, samp_slot 12, matching). GATED,
     * as U and P. */
    /* build 0.0.447, notes S5-COVERAGE-PART2/MIB-A1-PATH Q4 step 2 — ws_AJ_TcimXh_Isrc, ws_AK_TsplXh_Isrc,
     * ws_AL_TimgXh_Isrc (re/pc-26.6.2/xlat/windowserver-r2/work/{AJ,AK,AL}, each program's own abi.json, each
     * CONFIRMED against its own JSON `args` array AND its own compiled gfx1201 .pal.o, `llvm-objdump --mcpu=gfx1201`): all three declare
     * the IDENTICAL shape — class 19 table at s0:s1, ONE texture at s8:s9 ("texture location 3 (img_tex_0A)"), ONE
     * sampler at s10:s11 ("sampler location 0 (img_samp_0)") — the SAME shape as ws_P_TimgXh_Ialp above but with
     * the table's own pointer pair back at s0:s1 (P's row already reads {8,10} too; these three are additive, not
     * a copy of P's identity). Disassembly (byte offsets into each .pal.o's own .text, all three IDENTICAL at
     * these offsets): +0x34 F4002080/F8000010 s_load_b64 s[2:3],s[0:1],0x10 (sampler-heap base) and +0x3C
     * F4002000/F8000000 s_load_b64 s[0:1],s[0:1],0x0 (image-heap base); +0x44 8404840A s_lshl_b32 s4,s10,4
     * (sext32(samp_idx<<4)) and +0x48 84068508 s_lshl_b32 s6,s8,5 (sext32(tex_idx<<5)); +0x80/+0x84 s_add_nc_u64
     * (heap base + shifted index); +0x88 F4004301/F8000000 s_load_b128 s[12:15] (S#) and +0x90
     * F4006000/F8000000 s_load_b256 s[0:7] (T#), read together by the single `image_sample` at +0xB8 (dmask 0xf,
     * 2D, d16) — ONE image_load/image_sample pair, matching xlat12_shader_desc.h's row (class 3 IMAGE, n_image 1).
     * Sampler-override bit 31 checked at +0x9C/+0xAC/+0xB4 (s_lshr_b32/s_cmp_lg_u32/s_cselect_b32), the SAME
     * generic override d_table_desc already declines on. ndw/fnv are the identity rows' own fields, cross-checked
     * by counting dwords to each program's own `s_endpgm` (AJ 0x148+4=332B=83dw; AK 0x15C+4=352B=88dw; AL
     * 0xC0+4=196B=49dw — all three match xlat12_shader_ids.h exactly), and tex_slot=8/samp_slot=10 match each
     * row's own trailing fields. GATED (xlat12_table_abi_is_gated, below): switch 43 ON, exactly as P/U/Y. */
    /* build 0.0.447, notes S5-COVERAGE-PART2/MIB-A1-PATH Q4 step 2 — ws_AE_downsample_4_frag_lph,
     * ws_AM_narrow_blur_11_frag_lph, ws_AD_narrow_blur_23_frag_lph (re/pc-26.6.2/xlat/windowserver-r2/work/{AE,AM,AD},
     * each program's own abi.json, each CONFIRMED against its own JSON `args` array AND its own compiled gfx1201 .pal.o): all three
     * declare a DIFFERENT shape from AJ/AK/AL and P — class 19 table at s0:s1, ONE texture at s4:s5 ("texture
     * location 3 (texture0)"), ONE sampler at s6:s7 ("sampler location 0 (sampler0)"); the two raw buffer
     * pointers each JSON also carries (s8:s9 "u", s10:s11 "edr_scale") are NOT table slots, exactly as
     * xlat12_abi_ptrs.h's existing ws_AM_narrow_blur_11_frag_lph row already treats them. Disassembly (AE/AM/AD,
     * byte offsets into each .pal.o's own .text — AE and AD's sampler/image heap loads are split further apart by
     * extra `s_load_b128/b256` for the two raw pointers, the ABI shape is identical): the sampler-heap base
     * (table+0x10) and image-heap base (table+0x0) are each loaded through a `s_load_b64 s[x:x+1], s[0:1], 0x10`
     * / `0x0` pair; `s_lshl_b32 sN, s6, 4` (sext32(samp_idx<<4), samp = s6) and `s_lshl_b32 sM, s4, 5`
     * (sext32(tex_idx<<5), tex = s4); a single `image_sample`/`image_sample_l` reads the resulting T#/S# pair —
     * ONE image op each, matching xlat12_shader_desc.h's row (class 3 IMAGE, n_image 1). Sampler-override bit 31
     * checked the same generic way (`s_lshr_b32`/`s_cmp_lg_u32`/`s_cselect_b32`) in all three. ndw/fnv are the
     * identity rows' own fields, cross-checked by counting dwords to each program's own `s_endpgm` (AE
     * 0x19C+4=416B=104dw; AM 0x234+4=568B=142dw; AD 0x318+4=796B=199dw — all three match xlat12_shader_ids.h
     * exactly), and tex_slot=4/samp_slot=6 match each row's own trailing fields. GATED, switch 43, as the others. */
    /* build 0.0.448 (S5-COVERAGE-PART2.md Q1, MIB-A1-PATH.md Q4 step 2) — ws_AI_TmuaXh_Isrc_Isrc, THE FIRST
     * CLASS-11 ROW (re/pc-26.6.2/xlat/windowserver-r2/work/AI/TmuaXh_Isrc_Isrc.abi.json, CONFIRMED against the
     * JSON's own `user_data` array AND against a fresh disassembly of the SAME .pal.o with this repo's own LLVM
     * (/opt/homebrew/opt/llvm/bin/llvm-objdump -d --mcpu=gfx1201), independent of the design doc's citation):
     * class 19 table at s0:s1 (api_slot 2, "descriptor table"); TWO textures by DIRECT SGPR, s10 (api_slot 3,
     * "texture location 3 (img_tex_0A)") and s12 (api_slot 4, "texture location 4 (img_tex_1A)") - the class-19
     * table's OWN image-index words, exactly like U/Y's two-texture rows, NOT indirected through the class-11
     * pointer; ONE class-11 sampler-index-table pointer at s4:s5 (api_slot 0, "sampler-index table"), samptbl = 4,
     * nsamp = 2 (the JSON's own `sampler_table.samplers`: location 0 at entry_offset 0, location 1 at entry_offset
     * 8). Disassembly (CONFIRMED, byte offsets into the .pal.o's own .text): +0x38 F4004502/F8000000
     * s_load_b128 s[20:23], s[4:5], 0x0 (BOTH 8-byte class-11 entries in one load: s[20:21] = entry 0, s[22:23] =
     * entry 1 - the compiler batched S5-COVERAGE-PART2.md Q1's two separate s_load_dwordx2 reads into one b128);
     * +0x44 F4002380/F8000000 s_load_b64 s[14:15], s[0:1], 0x0 (image-heap base, table+0x0) and +0x4C
     * F4002000/F8000010 s_load_b64 s[0:1], s[0:1], 0x10 (sampler-heap base, table+0x10) - the SAME split every
     * other row uses; +0x54 8404850A s_lshl_b32 s4, s10, 5 (sext32(tex0_idx<<5), tex0 = s10 DIRECT, not through the
     * class-11 pointer) and +0x58 840C850C s_lshl_b32 s12, s12, 5 (tex1 = s12 DIRECT, in place); +0xB0 84068414
     * s_lshl_b32 s6, s20, 4 and +0xB4 84108416 s_lshl_b32 s16, s22, 4 (sext32(entry_idx<<4), the class-11 entries'
     * own idx words, s20 and s22); +0xC0/+0xC4 s_add_nc_u64 (sampler-heap base + shifted entry idx) and
     * +0xC8/+0xCC s_add_nc_u64 (image-heap base + shifted tex idx); +0xD4/+0xDC s_load_b128 (S# for entry 0 and
     * entry 1) and +0xE8/+0xF0 s_load_b256 (T# for tex1/s12 and tex0/s10); +0x110 E7C6C021 image_sample reads T#
     * s[4:11] (tex0/s10) with S# s[24:27] (entry 0, overridden by s21 when s20 bit 31 is set - the SAME generic
     * bit-31 override xlat12_class11_entry_read already refuses on) and +0x134 E7C6C021 image_sample reads T#
     * s[12:19] (tex1/s12) with S# s[28:31] (entry 1) - entry 0 pairs with tex0/s10 (texcoord0A) and entry 1 with
     * tex1/s12 (texcoord1A), matching the ABI JSON's sampler_table (location 0 -> entry_offset 0, location 1 ->
     * entry_offset 8) and S5-COVERAGE-PART2.md Q1's own citation. ndw/fnv cross-checked against
     * xlat12_shader_ids.h's shipped ws_AI_TmuaXh_Isrc_Isrc row (119u, 0xae6c50d3u, matching exactly) and
     * independently by counting dwords to this .pal.o's own s_endpgm (byte
     * 0x1D8 + 4 = 0x1DC = 476 bytes = 119 dwords). `samp` is the DIRECT-SGPR sentinel (0xffu, unused: class11 !=
     * 0 makes d_table_desc read samptbl/nsamp instead, never a->samp). GATED (xlat12_table_abi_is_gated, below):
     * switch 43 ON, exactly as AJ/AK/AL/AE/AM/AD. */
    /* build 0.0.454 item 3 (S6 batch 1's PENDING rows, 8e4d4c8) — ws_O_TimgXh_Ialp, ws_Q_TimgXh_Isrc,
     * ws_R_TsplXh_Isrc, ws_S_TimgXhu_Idfr (re/pc-26.6.2/xlat/windowserver-r2/work/{O,Q,R,S}, each program's own
     * abi.json `user_data`, CONFIRMED: class 19 at sgprs [0,1] api_slot 2 "descriptor table"; class 1 at [8,9]
     * api_slot 3 "texture location 3 (img_tex_0A)"; class 2 at [10,11] api_slot 0 "sampler location 0
     * (img_samp_0)"; the class-3 buffers at [4,5]/[6,7] are raw pointers, xlat12_abi_ptrs.h's rows) - P/AJ/AK/AL's
     * shape. Disassembly CONFIRMED against each program's own .pal.o (`llvm-objdump -d --mcpu=gfx1201`, this
     * repo's /opt/homebrew/opt/llvm): O and Q, IDENTICAL at these offsets: +0x24 F4002080/F8000010 s_load_b64
     * s[2:3],s[0:1],0x10 (sampler-heap base, table+0x10), +0x2C F4002000/F8000000 s_load_b64 s[0:1],s[0:1],0x0
     * (image-heap base, table+0x0), +0x34 8404840A s_lshl_b32 s4,s10,4 (sext32(samp_idx<<4), samp = s10), +0x38
     * 84068508 s_lshl_b32 s6,s8,5 (sext32(tex_idx<<5), tex = s8), +0x78 F4004301 s_load_b128 s[12:15] (S#), +0x80
     * F4006000 s_load_b256 s[0:7] (T#), +0x98 E7C6C021 image_sample, bit-31 override +0x54 85089F0A s_lshr_b32
     * s8,s10,31 / +0x8C BF078108 s_cmp_lg_u32 / +0x94 980D0B0D s_cselect_b32 s13,s13,s11; s_endpgm at +0xBC (O,
     * 48 dw) and +0xCC (Q, 52 dw). R: the same instructions 0x10 later (+0x34/+0x3C s_load_b64 0x10/0x0, +0x44
     * 8404840A, +0x48 84068508, +0x88 s_load_b128, +0x90 s_load_b256, +0xB8 image_sample; s_endpgm +0x154, 86 dw).
     * S: +0x24/+0x2C s_load_b64 0x10/0x0, +0x34 840C840A s_lshl_b32 s12,s10,4, +0x38 84088508 s_lshl_b32 s8,s8,5,
     * +0x74 F4004001 s_load_b128 s[0:3], +0x7C F4006304 s_load_b256 s[12:19], +0xA0 image_sample; s_endpgm +0x150
     * (85 dw). ndw/fnv are the identity rows' own (xlat12_shader_ids.h, S6 batch 1), cross-checked by counting to
     * each s_endpgm. ONE image op each (xlat12_shader_desc.h class 3, n_image 1). GATED (switch 43), as P/AJ/AK/AL. */
    /* build 0.0.454 item 3 — ws_W_downsample_8_frag_lph, ws_X_narrow_blur_7_frag_lph (work/{W,X}, each
     * abi.json `user_data`, CONFIRMED: class 19 at [0,1] "descriptor table"; class 1 at [4,5] api_slot 3 "texture
     * location 3 (texture0)"; class 2 at [6,7] api_slot 0 "sampler location 0 (sampler0)"; class 3 at [8,9] "u"
     * and [10,11] "edr_scale", raw pointers) - AE/AM/AD's shape. Disassembly CONFIRMED (.pal.o, gfx1201): W +0x1C
     * F4002080/F8000010 s_load_b64 s[2:3],s[0:1],0x10, +0x24 F4002000/F8000000 s_load_b64 s[0:1],s[0:1],0x0, +0x2C
     * 840C8406 s_lshl_b32 s12,s6,4 (samp = s6), +0x30 84048504 s_lshl_b32 s4,s4,5 (tex = s4), +0x78 F4004001
     * s_load_b128 s[0:3] (S#), +0x80 F4006302 s_load_b256 s[12:19] (T#), 16 image_sample_l reading that one T#/S#
     * pair (+0xDC..+0x190), override +0x88 85049F06 / +0x94 BF078104 / +0xD0 98010701; s_endpgm +0x3D4 (246 dw).
     * X: +0x24 F4002300/F8000010 s_load_b64 s[12:13],s[0:1],0x10, +0x2C F4002380/F8000000 s_load_b64
     * s[14:15],s[0:1],0x0, +0x3C 84108406 s_lshl_b32 s16,s6,4, +0x40 84048504 s_lshl_b32 s4,s4,5, +0x88 F4004506
     * s_load_b128 s[20:23], +0x90 F4006302 s_load_b256 s[12:19], 4 image_sample (+0xD0..+0xF4) on that pair,
     * override +0x5C 85069F06 / +0x64 BF078106 / +0xC4 98150715; s_endpgm +0x1D4 (118 dw). GATED (switch 43). */
    /* build 0.0.455 item 4 — ws_AS_TbdsXh_Icir_Isrc, ws_AT_TbdsXh_Isup_Isrc, ws_AU_TcimXh_Isrc, ws_AY_TimgXh_
     * IsrcN3Oc3mtc3nlnlnl (an internal design note's reviewer ADDENDUM, S6 batches 2+3 commit 5636278,
     * itself filled from each program's own re-run ABI JSON and gfx1201 disassembly): all four fit TODAY'S
     * direct-sampler DTableAbi shape (no class-10/no-sampler code change needed) - table s0:s1, ONE OR TWO
     * textures by direct SGPR index, ONE direct sampler index; the extra class-3 buffer pointers each program's
     * JSON also carries (lod_bias / a second buffer / colorP for AY) are NOT table slots, exactly as every other
     * row here excludes its own raw-pointer arguments - xlat12_abi_ptrs.h's OWN rows for these four names (already
     * present, ws_AS_TbdsXh_Icir_Isrc/ws_AT_TbdsXh_Isup_Isrc/ws_AU_TcimXh_Isrc/ws_AY_TimgXh_IsrcN3Oc3mtc3nlnlnl,
     * ABI ptrs {0,4,6} / {0,4,6} / {0,4,6} / {0,4,6,10}) transcribe them. AS and AT declare the SAME two-texture
     * shape as ws_D_GPUPass/ws_U_TvcmXh_Isrc/ws_Y_TkfhBvcmXh_Isrc above (table s0, images s8 s10, sampler s12); AU
     * and AY declare the SAME one-texture shape as ws_AJ/ws_AK/ws_AL/ws_O/ws_Q/ws_R/ws_S above (table s0, image
     * s8, sampler s10 for AU; s8/s12 for AY - AY's own trailing fields, per the ADDENDUM table). ndw/fnv are the
     * identity rows' own fields (xlat12_shader_ids.h/xlat12_shader_desc.h, S6 batches 2+3), matching
     * xlat12_shader_desc.h's n_image count (2 for AS/AT, 1 for AU/AY) against the ADDENDUM's own ntex column.
     * AZ (TimgBdrkXhn_IsrcCrd, class 10) is DELIBERATELY NOT ADDED here: NO-SAMPLER-CLASS10.md section 2 says
     * class 10 needs a DTableAbi shape change (textbl1/tent, XLAT12_ABI_PTR_MAX growth) this build task does not
     * make; T/AP/AR/AV/AW/AX (the no-sampler shape) are likewise NOT ADDED - section 1's design (nosamp, omit
     * `sl[ns++] = a->samp`) is not built either. GATED (xlat12_table_abi_is_gated, below): switch 43 ON, exactly
     * as every other row past GPUPass/Uber. */
    /* build 0.0.470 (NO-SAMPLER-CLASS10.md section 1 + ADDENDUM) — THE NO-SAMPLER ROWS, indices 23-28. Each CONFIRMED
     * by this build against its own re/pc-26.6.2/xlat/windowserver-r2/work/<label>/<name>.abi.json `user_data` - class 19 at
     * sgprs [0,1] "descriptor table", class 3 at [4,5] "buffer location 1 (uniforms)", class 1 at [6,7] "texture location
     * 0 (attachment_0)", and NO class-2 or class-11 word - and against its own .pal.o (llvm-objdump -d --mcpu=gfx1201),
     * where the ONLY loads through s[0:1] are `s_load_b64 ..., s[0:1], 0x0` (F4002000 F8000000, the image-heap base) and
     * the T# `s_load_b256 ..., s[0:1], 0x0` after it; `s_lshl_b32 s2, s6, 5` (84028506) is the texture index; the one
     * image op is an `image_load` (D3C00021) and there is NO image_sample and NO table+0x10 load in any of the six:
     *   T  (Tc3sXhu_Idst)     +0x14 s_load_b64, +0x1C s_lshl, +0x70 image_load; s_endpgm +0x198 = 103 dw, FNV 0xdb5bb19d
     *   AP (Tc4pXh_Idst)      +0x00, +0x08, +0x2C;                           s_endpgm +0x0DC =  56 dw, FNV 0xdd2af62d
     *   AR (TcimBltnXh_Icir)  +0x30, +0x38, +0xBC;                           s_endpgm +0x224 = 138 dw, FNV 0xa5000f40
     *   AV (BdsoXh)           +0x20, +0x28, +0x5C;                           s_endpgm +0x14C =  84 dw, FNV 0x4c6d57de
     *   AW (BlsoXh)           +0x20, +0x28, +0x68;                           s_endpgm +0x15C =  88 dw, FNV 0x814caab6
     *   AX (BvcmXh)           +0x14, +0x1C, +0x58;                           s_endpgm +0x2A4 = 170 dw, FNV 0x0e3b2d5a
     * ndw/fnv recomputed by this build from each .pal.o's .text and equal to the ADDENDUM and to xlat12_shader_ids.h.
     * GATED by switch 43 (kDTblAbiGated) AND by the kext's switch 51 (xlat12_table_abi_new_shape answers 1 for them). */
    /* build 0.0.470 (NO-SAMPLER-CLASS10.md section 2 + ADDENDUM) — THE CLASS-10 ROW, index 29: ws_AZ_TimgBdrkXhn_IsrcCrd.
     * CONFIRMED against work/AZ/TimgBdrkXhn_IsrcCrd.abi.json: `user_data` class 19 [0,1], class 10 [4,5] api 0
     * "texture-index table", class 3 [6,7] / [8,9] / [10,11], class 2 [12,13] "sampler location 0 (img_samp_0)";
     * `texture_table` reg [4,5], textures at entry_offset 0 (location 0), 24 (location 3), 72 (location 9). Against its
     * .pal.o: +0x24 F4000382 `s_load_b32 s14, s[4:5], 0x18`, +0x2C F40003C2 `s_load_b32 s15, s[4:5], 0x48`, +0x5C F4000842
     * `s_load_b32 s33, s[4:5], 0x0` (ONE dword each - so tent = {0x00, 0x18, 0x48}), then +0xA8 840E850E / +0xAC 8410850F /
     * +0xE8 84088521 `s_lshl_b32 ..., 5` (each entry is an image-heap index, x32); +0x38 F4002180 `s_load_b64 s[6:7], s[0:1],
     * 0x10` and +0x40 F4002000 `s_load_b64 s[0:1], s[0:1], 0x0` (the usual two heaps); +0x58 8408840C `s_lshl_b32 s8, s12,
     * 4` and +0x7C 850C9F0C `s_lshr_b32 s12, s12, 31` (the direct sampler and its bit-31 override, as every direct row).
     * ndw/fnv: s_endpgm +0x2D0 = 181 dw, FNV 0xf27e9612 (this build, = ADDENDUM = xlat12_shader_ids.h). textbl1 = 4 + 1.
     * GATED by switch 43 AND switch 51. */
    /* build 0.0.470 (commit 5ec3a96's message; S6 batch 4) — ws_BA_TdfgXh_Isrc and ws_BB_TbvcXh_Isrc_Isrc, indices 30-31:
     * AI's OWN class-11 shape, NOT a new shape (switch 43 only). CONFIRMED against each abi.json: class 19 [0,1], class 11
     * [4,5] api 0 "sampler-index table" (`sampler_table` entries at entry_offset 0 and 8), class 3 [6,7] / [8,9], class 1
     * [10,11] "texture location 3" and [12,13] "texture location 4". Against each .pal.o: BA +0x20 F4002102 `s_load_b64 s[4:5],
     * s[4:5], 0x0` (entry 0), +0x3C 840A850A `s_lshl_b32 s10, s10, 5`, +0x54 840C850C `s_lshl_b32 s12, s12, 5`, +0x74 840E8404
     * `s_lshl_b32 s14, s4, 4` + +0x78 85049F04 (bit 31); BB +0x2C F4004502 `s_load_b128 s[20:23], s[4:5], 0x0` (both
     * entries), +0x9C 84008414 / +0xA0 840E8416 (entry idx x16), +0x48 840C850C / +0xD0 8404850A (tex s12 / s10 x32).
     * NOTE (CONFIRMED): BA's own compile reads only entry 0 - its second image_sample (+0x114) uses an INLINE S# (s[4:7] from
     * `s_mov_b32 s4, 0x80a49` / `s5, 0x7bff00` / s6 = s7 = 0) - so for BA the class-11 step also reads and translates
     * Apple's entry 1, which our program never uses: a malformed entry 1 refuses (fail-closed), never renders wrongly.
     * ndw/fnv: BA +0x1DC = 120 dw FNV 0x8e1812e4, BB +0x338 = 207 dw FNV 0x6be37df7 (this build, = 5ec3a96 = shader_ids). */
    /* build 0.0.470 (5ec3a96) — ws_BC_TimgXh_IsrcCcl, index 32: the direct-sampler one-texture shape (AJ/AK/AL/O/Q/R/S).
     * CONFIRMED against work/BC/TimgXh_IsrcCcl.abi.json (class 19 [0,1], class 3 [4,5] / [6,7], class 1 [8,9] "texture
     * location 3", class 2 [10,11] "sampler location 0") and its .pal.o: +0x24 F4002080 `s_load_b64 s[2:3], s[0:1], 0x10`,
     * +0x2C F4002000 `s_load_b64 s[0:1], s[0:1], 0x0`, +0x34 8406840A `s_lshl_b32 s6, s10, 4`, +0x38 84088508 `s_lshl_b32 s8,
     * s8, 5`, +0x8C 85089F0A `s_lshr_b32 s8, s10, 31`, one image_sample (+0xB0); s_endpgm +0xEC = 60 dw, FNV 0xd53dee91.
     * Switch 43 only (an existing shape). */
    /* build 0.0.484 (an internal design note Q4) — ws_BD_glass_background_lph and ws_BE_glass_background_lph, indices 33-34:
     * the FIRST no-sampler rows with TWO textures (the 0.0.470 no-sampler shape, which d_tbl_row_ok admits for ntex <= 2,
     * had only ever shipped ntex 1). CONFIRMED against each program's own ABI JSON (the GLASS v3 build,
     * work/{BD,BE}/glass_background_lph.abi.json, identical for the two) `user_data`: class 19 at sgprs [0,1] api_slot 2
     * "descriptor table" (u32 0x00102130); class 1 at [4,5] api_slot 3 "texture location 3 (source_texture)" (0x00103012);
     * class 1 at [6,7] api_slot 4 "texture location 4 (sdf_texture)" (0x00104013); class 3 at [8,9] "buffer location 1
     * (u)" and [10,11] "buffer location 6 (edr_scale)" (raw pointers, xlat12_abi_ptrs.h's rows); NO class 2, NO class 11,
     * NO class 10. CONFIRMED against each program's own .pal.o (/opt/homebrew/opt/llvm/bin/llvm-objdump -d --mcpu=gfx1201),
     * the SAME bytes at the same offsets in BD and BE: the ONLY load through s[0:1] is +0x20 F4002600 F8000000
     * `s_load_b64 s[24:25], s[0:1], 0x0` (the image-heap base, table+0x00) - there is NO table+0x10 (sampler-heap) load;
     * +0x28 84008506 `s_lshl_b32 s0, s6, 5` + +0x34 86019F00 `s_ashr_i32 s1, s0, 31` (sdf_texture's index, s6) and +0x64
     * F4006400 F8000000 `s_load_b256 s[16:23], s[0:1], 0x0` (its T#); +0x190 84008504 `s_lshl_b32 s0, s4, 5` + +0x1A0
     * 86019F00 (source_texture's index, s4), +0x1A8 A9980018 `s_add_nc_u64 s[24:25], s[24:25], s[0:1]` and +0x324
     * F400640C F8000000 `s_load_b256 s[16:23], s[24:25], 0x0` (its T#). Every sampler is IN-SHADER: +0x6C BE8100FF
     * 007BFF00 `s_mov_b32 s1, 0x7bff00` / +0x74 BE8000FF 00082A49 `s_mov_b32 s0, 0x82a49` feed +0x80 E7C6C021
     * `image_sample ... s[16:23], s[0:3]` (GLASS.md Q4's sampler risk is about these words' VALUES, not the table shape).
     * ndw/fnv/head recomputed by this build from each .pal.o's .text through the LAST s_endpgm (BD +0x13D8 + 4 = 5084 B =
     * 1271 dw, FNV-1a 0x3858ea3a; BE +0x13D0 + 4 = 5076 B = 1269 dw, FNV-1a 0x0ca63b3c; shared head 0xbe8e017e 0xbefe1d7e
     * 0xbe82017e 0xbefd000c), equal to GLASS.md Q1 and to the tools build's regenerated xlat12_shader_ids.h rows. Two rows
     * because Apple ships two compiles of the function (BD fp16 export, BE f32; GLASS.md Q4: "shipping both avoids
     * choosing"). GATED by switch 43 (kDTblAbiGated) AND by the kext's switch 51 (xlat12_table_abi_new_shape answers 1:
     * samp and samptbl 0xff, no class-10 pointer) - so glass's draws translate only with BOTH ON, exactly as T..AX. */
    /* build 0.0.491 (: auto-ws's emit mode found identity rows with a class-19 table and NO row here) —
     * ws_Z_TimgXh_Isrc, ws_AO_TmuaXh_IsrcCcl_Icir, ws_AN_TmuaXh_Isrc_Isrc, ws_AF_variable_blur_downsample_frag_lph,
     * indices 35-38. Z is frame a's foreground program (the clock, avatar and name): without its row the table step has
     * nothing to run for it and the frame cannot commit. Found by cross-checking EVERY xlat12_shader_ids.h row against its
     * program's ABI JSON (a class-19 `user_data` word) and this table; each row below is the SAME shape as a shipped row
     * and was re-derived from BOTH the program's own re/pc-26.6.2/xlat/windowserver-r2/work/<label>/ .abi.json
     * `user_data` AND its .pal.o (/opt/homebrew/opt/llvm/bin/llvm-objdump -d --mcpu=gfx1201); ndw/fnv recomputed from each
     * .pal.o's .text through the last s_endpgm, equal to the identity row. auto-ws's candidate rows
     * (re/auto/auto-ws/emit/auto/xlat12_dtable_rows.inc) agree for Z, AN and AF, whose auto-ws objects have the SAME
     * .text; auto-ws's AO object is a different compile (fast math,) - AO's row is the SHIPPED identity's.
     *   Z  (54 dw, s_endpgm +0xD4, FNV-1a 0xf91e4dee) - AL's shape: class 19 [0,1] "descriptor table", class 1 [8,9]
     *      "texture location 3 (img_tex_0A)", class 2 [10,11] "sampler location 0 (img_samp_0)" (class 3 at [4,5] and
     *      [6,7] are raw pointers, xlat12_abi_ptrs.h). +0x24 F4002080 F8000010 s_load_b64 s[2:3], s[0:1], 0x10 (sampler
     *      heap); +0x2C F4002000 F8000000 s_load_b64 s[0:1], s[0:1], 0x0 (image heap); +0x34 8404840A s_lshl_b32 s4, s10, 4;
     *      +0x38 84068508 s_lshl_b32 s6, s8, 5; +0x3C/+0x40 s_ashr_i32 ..., 31; +0x54 85089F0A s_lshr_b32 s8, s10, 31 and
     *      +0x94 980D0B0D s_cselect_b32 s13, s13, s11 (the bit-31 override d_table_desc declines); +0x78 F4004301 s_load_b128
     *      (S#), +0x80 F4006000 s_load_b256 (T#), +0x98 E7C6C021 image_sample.
     *   AO (168 dw, s_endpgm +0x29C, 0xb4fc3c24) - the SAME `user_data` as Z/AL/BC (texture s8, sampler s10). +0x3C F4002300
     *      F8000010 s_load_b64 s[12:13], s[0:1], 0x10; +0x44 F4002000 F8000000 s_load_b64 s[0:1], s[0:1], 0x0; +0x4C 840E840A
     *      s_lshl_b32 s14, s10, 4; +0x50 84088508 s_lshl_b32 s8, s8, 5; +0xC0 F4004506 s_load_b128 (S#); +0xC8 F4006300
     *      s_load_b256 (T#); +0xD0 85009F0A s_lshr_b32 s0, s10, 31; +0x110 98150B15 s_cselect_b32 s21, s21, s11; +0x114
     *      E7C6C021 image_sample.
     *   AN (122 dw, s_endpgm +0x1E4, 0x7b3a6dfe) - AI's class-11 shape, byte-identical ABI JSON `user_data` to AI's: class
     *      19 [0,1], class 11 [4,5] "sampler-index table" (sampler_table: 2 entries, entry_offset 0 and 8), class 1 [10,11]
     *      and [12,13]. The SAME instructions at the SAME offsets as AI's .pal.o through +0x134: +0x38 F4004502 s_load_b128
     *      s[20:23], s[4:5], 0x0 (both entries); +0x44 F4002380 s_load_b64 s[14:15], s[0:1], 0x0; +0x4C F4002000 F8000010
     *      s_load_b64 s[0:1], s[0:1], 0x10; +0x54 8404850A s_lshl_b32 s4, s10, 5; +0x58 840C850C s_lshl_b32 s12, s12, 5;
     *      +0xB0 84068414 / +0xB4 84108416 s_lshl_b32 (entry indices << 4); +0x110 / +0x134 E7C6C021 image_sample.
     *   AF (173 dw, s_endpgm +0x2B0, 0x1051f3f6) - AE's shape: class 19 [0,1], class 1 [4,5] "texture location 3
     *      (texture0)", class 2 [6,7] "sampler location 0 (sampler0)". +0x18 F4002000 F8000000 s_load_b64 s[0:1], s[0:1],
     *      0x0; +0x28 84028504 s_lshl_b32 s2, s4, 5; +0x34 86039F02 s_ashr_i32 s3, s2, 31; +0x6C A9800200 s_add_nc_u64;
     *      +0x74 F4006000 s_load_b256 s[0:7] (T#). UNLIKE AE THIS COMPILE NEVER READS ITS SAMPLER: its only S# is IN-SHADER
     *      (+0x40 BE8E0080 s_mov_b32 s14, 0; +0x44 BE8D00FF 007BFF00 s_mov_b32 s13, 0x7bff00; +0x54 BE8C00FF 00082A00
     *      s_mov_b32 s12, 0x82a00; +0x64 BE8F000E s_mov_b32 s15, s14) and there is NO table+0x10 load and no read of s6. The
     *      row still carries samp s6, as the JSON declares: the S# d_table_desc translates and places is then unused by the
     *      program (harmless), and a row that dropped it would disagree with the JSON test_kdtableabi_rows.py checks. The
     *      fail-open direction (R7) is the opposite one - a row claiming no sampler for a program that reads one.
     * GATED by switch 43 (kDTblAbiGated) exactly as every row from P on; none is a new shape (xlat12_table_abi_new_shape
     * answers 0: direct or class 11), so 43 alone admits them. 43 OFF: the kext zeroes ps_table_abi1 (gfxsrc_pgm_profile),
     * which is exactly the no-row state these four had before this build. */
static const DTableAbi kDTableAbi[] = {
#include "xlat12_dtable_rows.inc"
#ifdef XLAT12_TEST_EXTRA_TBL_ROW
    /* build 0.0.471 item 3 — THE B7b TEST'S OWN ROW, TEST-ONLY. Never present in the kext build: the kext's
     * Makefile never defines XLAT12_TEST_EXTRA_TBL_ROW, so kDTableAbi has exactly 39 rows there (38 until 0.0.513, 34 until 0.0.491,
     * 32 until 0.0.484). This
     * row clones ws_AZ_TimgBdrkXhn_IsrcCrd's class-10 shape field for field (table s0, class-10 pointer s4 with
     * entries at +0x00/+0x18/+0x48, direct sampler s12) EXCEPT its `fnv` (0xffffffffu, chosen not to collide with any
     * row xlat12_abi_ptrs.h declares - re-censused: no kXlat12AbiPtrs row anywhere carries it) so xlat12_abi_ptr_row
     * finds NO row for it and d_tbl_abi_declares (its own comment) answers 0 for every slot, including textbl1 - 1u.
     * The row's OWN shape (d_tbl_row_ok) still passes: this isolates the entry-table-slot guard
     * (`class10 && !d_tbl_abi_declares(a, a->textbl1 - 1u)`) from every other rung a malformed row could fail. */
    { 181u, 0xffffffffu, 0u, 3u, { 0xffu, 0xffu, 0xffu }, 12u, 0xffu, 0u, 5u, { 0x00u, 0x18u, 0x48u } },   /* TEST ONLY: clones AZ, no ABI-pointer row */
#endif
};
#define D_TBL_ABIS (sizeof kDTableAbi / sizeof kDTableAbi[0])
/* The 1-based indices of the GATED rows above, exactly as d_table_abi_of below returns them (array position + 1) -
 * the ONLY thing xlat12_table_abi_is_gated needs to know. build 0.0.445: generalised from "P's index alone"
 * to a small list (P, U, Y) - P's OWN index and behaviour are UNCHANGED (still 3, still gated, still admitted only
 * with switch 43 ON), so this is byte-identical for P and additive for U/Y. build 0.0.447: additive again for
 * AJ/AK/AL/AE/AM/AD (indices 6-11) - P/U/Y's own indices and behaviour are UNCHANGED. If kDTableAbi's order ever
 * changes, these constants move with it; nothing outside this file may assume an index without going through
 * xlat12_table_abi_is_gated. */
#define D_TBL_ABI_P_INDEX 3u
#define D_TBL_ABI_U_INDEX 4u
#define D_TBL_ABI_Y_INDEX 5u
#define D_TBL_ABI_AJ_INDEX 6u
#define D_TBL_ABI_AK_INDEX 7u
#define D_TBL_ABI_AL_INDEX 8u
#define D_TBL_ABI_AE_INDEX 9u
#define D_TBL_ABI_AM_INDEX 10u
#define D_TBL_ABI_AD_INDEX 11u
/* build 0.0.448: AI's row (the first class-11 entry) is index 12 - additive, P/U/Y/AJ/AK/AL/AE/AM/AD's own
 * indices and behaviour are UNCHANGED. */
#define D_TBL_ABI_AI_INDEX 12u
/* build 0.0.454 item 3: S6 batch 1's six rows, indices 13-18 - additive, every earlier index UNCHANGED. */
#define D_TBL_ABI_O_INDEX 13u
#define D_TBL_ABI_Q_INDEX 14u
#define D_TBL_ABI_R_INDEX 15u
#define D_TBL_ABI_S_INDEX 16u
#define D_TBL_ABI_W_INDEX 17u
#define D_TBL_ABI_X_INDEX 18u
/* build 0.0.455 item 4: AS/AT/AU/AY, indices 19-22 - additive, every earlier index UNCHANGED. */
#define D_TBL_ABI_AS_INDEX 19u
#define D_TBL_ABI_AT_INDEX 20u
#define D_TBL_ABI_AU_INDEX 21u
#define D_TBL_ABI_AY_INDEX 22u
/* build 0.0.470: the no-sampler rows (23-28), the class-10 row (29), BA/BB (class 11, 30-31) and BC (32) - additive,
 * every earlier index UNCHANGED. */
#define D_TBL_ABI_T_INDEX 23u
#define D_TBL_ABI_AP_INDEX 24u
#define D_TBL_ABI_AR_INDEX 25u
#define D_TBL_ABI_AV_INDEX 26u
#define D_TBL_ABI_AW_INDEX 27u
#define D_TBL_ABI_AX_INDEX 28u
#define D_TBL_ABI_AZ_INDEX 29u
#define D_TBL_ABI_BA_INDEX 30u
#define D_TBL_ABI_BB_INDEX 31u
#define D_TBL_ABI_BC_INDEX 32u
/* build 0.0.484: glass BD/BE (the no-sampler shape with two textures), indices 33-34 - additive, every earlier index
 * UNCHANGED (the XLAT12_TEST_EXTRA_TBL_ROW row stays last, at xlat12_table_abi_count(), which its own test reads). */
#define D_TBL_ABI_BD_INDEX 33u
#define D_TBL_ABI_BE_INDEX 34u
/* build 0.0.491: Z, AO, AN, AF (the identity rows with a class-19 table and no row), indices 35-38 -
 * additive, every earlier index UNCHANGED (the XLAT12_TEST_EXTRA_TBL_ROW row stays last). */
#define D_TBL_ABI_Z_INDEX 35u
#define D_TBL_ABI_AO_INDEX 36u
#define D_TBL_ABI_AN_INDEX 37u
#define D_TBL_ABI_AF_INDEX 38u
/* build 0.0.513: ws_M_TextureCopy (42/0x1ddbfcad), the one row the generator ADDS (xlat12_dtable_rows.inc
 * appends it after main's 38), index 39 - additive, every earlier index UNCHANGED (the XLAT12_TEST_EXTRA_TBL_ROW row stays
 * last). Its ABI JSON (windowserver-r2/work/M/TextureCopy.abi.json) declares class 19 s0:s1 and class 1 s4 and NO sampler, so
 * it is a NO-SAMPLER shape: xlat12_table_abi_new_shape answers 1 and the kext's switch 51 gates it. THE RULE (test N4 in
 * tests/test_xlat12_ib.c, and before it every build since 0.0.470): every row past GPUPass/Uber is in kDTblAbiGated, so
 * switch 43 gates it too - 43 alone never admits a new shape and 51 alone admits nothing. */
#define D_TBL_ABI_M_INDEX 39u
/* Every kDTableAbi row switch 43 gates. A row NOT in this list (GPUPass, UberCompositeFragment) stays unconditional.
 * build 0.0.470: EVERY new row is in this list - including the no-sampler and class-10 rows, which the kext ALSO
 * gates by switch 51 (xlat12_table_abi_new_shape, derived from the row's own fields, never from this list). So 43 alone
 * never admits a new shape and 51 alone admits nothing. */
static const uint32_t kDTblAbiGated[] = { D_TBL_ABI_P_INDEX, D_TBL_ABI_U_INDEX, D_TBL_ABI_Y_INDEX,
    D_TBL_ABI_AJ_INDEX, D_TBL_ABI_AK_INDEX, D_TBL_ABI_AL_INDEX, D_TBL_ABI_AE_INDEX, D_TBL_ABI_AM_INDEX, D_TBL_ABI_AD_INDEX,
    D_TBL_ABI_AI_INDEX, D_TBL_ABI_O_INDEX, D_TBL_ABI_Q_INDEX, D_TBL_ABI_R_INDEX, D_TBL_ABI_S_INDEX, D_TBL_ABI_W_INDEX,
    D_TBL_ABI_AS_INDEX, D_TBL_ABI_AT_INDEX, D_TBL_ABI_AU_INDEX, D_TBL_ABI_AY_INDEX,
    D_TBL_ABI_X_INDEX,
    D_TBL_ABI_T_INDEX, D_TBL_ABI_AP_INDEX, D_TBL_ABI_AR_INDEX, D_TBL_ABI_AV_INDEX, D_TBL_ABI_AW_INDEX, D_TBL_ABI_AX_INDEX,
    D_TBL_ABI_AZ_INDEX, D_TBL_ABI_BA_INDEX, D_TBL_ABI_BB_INDEX, D_TBL_ABI_BC_INDEX,
    D_TBL_ABI_BD_INDEX, D_TBL_ABI_BE_INDEX,
    D_TBL_ABI_Z_INDEX, D_TBL_ABI_AO_INDEX, D_TBL_ABI_AN_INDEX, D_TBL_ABI_AF_INDEX,
    D_TBL_ABI_M_INDEX };
#define D_TBL_ABI_GATED_N (sizeof kDTblAbiGated / sizeof kDTblAbiGated[0])
#define D_TBL_RUNS 8u
#define D_TBL_NOP_HDR 0xC0001000u   /* PACKET3(NOP, count): count [29:16] = body dwords - 1 */
typedef struct {
    uint32_t run_at[D_TBL_RUNS], run_len[D_TBL_RUNS], nrun;   /* the pad runs this translation emitted before a draw */
    uint32_t patched, ppos[D_PS_UDN];                          /* user-data writes redirected, and where they sit */
    uint32_t inv_done;                                         /* M4-DESC-KEXT-PORT: the XLAT12_EXTRA_DESC_INV packet is placed */
    /* build 0.0.453 item 5: computed ONCE, at the top of xlat12_ib_translate_draw_ex (xlat12_ib_head_acquire_mem_covers
     * over THIS translation's own `in`/`n`), read only under XLAT12_EXTRA_DESC_INV_APPLE_HEAD. */
    uint32_t head_inv_ok;
    /* build 0.0.454 item 1 (XLAT12_EXTRA_TABLE_REUSE, switch 48): the translation's ONE reusable shadow - the
     * last fresh placement of a direct-sampler row. `tva` is APPLE'S table VA the placement redirected away from
     * (the export a reusing draw names); `tidx`/`sidx` Apple's index of each record the shadow holds (`tn`/`sn` of
     * `tcap`/`scap`); `A` the shadow table's dword (T# k at A+8+8k, S# q at A+8+8*tcap+4q); `mask` the user-data
     * slots whose CURRENT redirect (ppos above) was written by THIS shadow - a later fresh placement replaces the
     * whole record (or clears `valid`), so a bit here never names another placement's redirect. Written and read only
     * under the flag; zero otherwise. */
    struct { uint64_t tva; uint32_t tidx[4], sidx[2], A, mask; uint8_t valid, tn, tcap, sn, scap, table, samp, pad; } sh;
} DTable;
#define D_SH_TMAX 4u   /* the shadow's T# records at most (its tidx[]) */
#define D_SH_SMAX 2u   /* the shadow's S# records at most (its sidx[]) */
/* M4-DESC-KEXT-PORT (xlat12_ib.h XLAT12_EXTRA_DESC_INV): the upstream gfx12 per-job cache invalidate, byte for byte
 * (gfx_v12_0.c:5129-5149): PACKET3(ACQUIRE_MEM 0x58, 6), CP_COHER_CNTL 0, SIZE, SIZE_HI, BASE, BASE_HI, POLL_INTERVAL, GCR_CNTL. */
static const uint32_t kDescInv[XLAT12_DESC_INV_DWORDS] = {
    0xC0065800u, 0x00000000u, 0xFFFFFFFFu, 0x00FFFFFFu, 0x00000000u, 0x00000000u, 0x0000000Au, XLAT12_DESC_INV_GCR
};

int xlat12_desc_has_dcc(const uint32_t in[8])
{
    if (!in) return 0;
    return ((in[6] >> 21) & 1u) && (in[7] || (in[6] >> 24));   /* COMPRESSION_EN and a META_DATA_ADDRESS */
}

/* build 0.0.488 (xlat12_ib.h XLAT12_EXTRA_DCC_STRIP): 1 when `w` (Apple's marker already checked) is of the
 * DCC-DESC.md accept shape. Every clause is a refusal-direction test: a record failing any one is left untouched. */
static int d_dcc_strip_shape(const uint32_t w[8])
{
    if (!xlat12_desc_has_dcc(w)) return 0;              /* COMPRESSION_EN 1 and a non-zero metadata address */
    if ((w[3] >> 28) != 9u) return 0;                   /* TYPE 2D, the only type observed */
    if ((w[5] >> 4) & 0xFu) return 0;                   /* MAX_MIP: mip-chain DCC is out of scope */
    if ((w[3] >> 16) & 0xFu) return 0;                  /* LAST_LEVEL */
    if ((w[3] >> 12) & 0xFu) return 0;                  /* BASE_LEVEL */
    if ((w[6] >> 23) & 1u) return 0;                    /* COLOR_TRANSFORM */
    if ((w[6] >> 20) & 1u) return 0;                    /* WRITE_COMPRESS_ENABLE: a read-only view only */
    if ((w[6] >> 10) & 1u) return 0;                    /* ITERATE_256 (with metadata:'s rule keeps it, and refuses) */
    if (((w[6] >> 15) & 3u) != 2u) return 0;            /* MAX_UNCOMPRESSED_BLOCK_SIZE 256B, the one value mapped */
    return 1;
}

uint32_t xlat12_table_img_desc_ex(const uint32_t in[8], uint32_t out[8], uint32_t *dropped, uint32_t flags)
{
    uint32_t w[8], d = 0, st;
    if (dropped) *dropped = 0;
    if (!in || !out) return 0x100u | XLAT12_DESC_ERR_ARG;
    for (uint32_t k = 0; k < 8u; k++) w[k] = in[k];
    if (!(w[2] >> 31)) return XLAT12_TDESC_NOT_APPLE;              /* gfx10 RESOURCE_LEVEL "must be 1": Apple's marker */
    /* build 0.0.488 (switch 60): the DCC strip, by meaning (xlat12_ib.h XLAT12_EXTRA_DCC_STRIP). Before every other
     * rule, on Apple's own bits: the shape test reads the record as Apple wrote it. COMPRESSION_EN (bit 21) is kept. */
    if ((flags & XLAT12_EXTRA_DCC_STRIP) && d_dcc_strip_shape(w)) {
        w[7] = 0u;                                                  /* META_DATA_ADDRESS (the rest of it) */
        w[6] &= ~((0xFFu << 24) | (1u << 22) | (1u << 19));         /* META_DATA_ADDRESS_LO, ALPHA_IS_ON_MSB, META_PIPE_ALIGNED */
        w[6] = (w[6] & ~(3u << 15)) | (1u << 15);                   /* MAX_UNCOMPRESSED_BLOCK_SIZE 256B: gfx10 2 -> gfx12 1 */
        d |= 4u;
    }
    if (w[6] & (3u << 8)) { w[6] &= ~(3u << 8); d |= 1u; }         /* LLC_NOALLOC: a MALL hint, no gfx12 field (M4-DESC-TABLE.md 3) */
    if (xlat12_iterate256_droppable(w)) { w[6] &= ~(1u << 10); d |= 2u; }   /*'s rule, unchanged */
    st = xlat12_img_desc_g10_to_g12(w, out);
    if (st) return 0x100u | st;
    if (dropped) *dropped = d;
    return 0;
}

uint32_t xlat12_table_img_desc(const uint32_t in[8], uint32_t out[8], uint32_t *dropped)
{
    return xlat12_table_img_desc_ex(in, out, dropped, 0u);
}

/* 0.0.390 ( part 5 (i)): the exported input list, emptied. Called at the head of EVERY per-draw table step. */
static void d_in_clear(xlat12_draw_stats *ds)
{
    for (uint32_t z = 0; z < XLAT12_DRAW_IN_MAX; z++) { ds->in_va[z] = 0ull; ds->in_mode[z] = 0u; ds->in_proven[z] = 0u; }
    for (uint32_t z = 0; z < XLAT12_DRAW_IN_MAX; z++) ds->in_idx[z] = 0u;   /* build 0.0.553: cleared with in_va */
    ds->in_admit = 0u;   /* build 0.0.554: cleared with in_proven, the mask of inputs the stale-admit callback admitted */
    for (uint32_t z = 0; z < XLAT12_ABI_PTR_MAX; z++) { ds->in_ptr[z] = 0ull; ds->in_vptr[z] = 0ull; }
    ds->in_n = 0u; ds->in_over = 0u; ds->in_tbl_va = 0ull; ds->in_img_va = 0ull; ds->in_samp_va = 0ull; ds->in_abi = 0u;
    ds->in_nptr = 0u; ds->in_ptr_known = 0u;
    ds->in_ptr_inherit = 0u;                       /* 0.0.391 */
    ds->in_nvptr = 0u; ds->in_vptr_known = 0u;     /* 0.0.391 */
}

static uint32_t d_tbl_fail(xlat12_draw_stats *ds, uint32_t draw_at, uint32_t code)
{
    ds->err_reg = 0; ds->err_in_dword = draw_at; ds->err_op = code;
    return XLAT12_IB_ERR_DESC;
}

/* A snapshot: ndw (<= 8) dwords read twice through the caller; 0 with *code on a failed read or a difference. */
static int d_tbl_read(const xlat12_draw_extra *ex, uint64_t va, uint32_t ndw, uint32_t *w, uint32_t *code)
{
    uint32_t b[8];
    if (!ex->desc_read(ex->desc_ctx, va, ndw, w) || !ex->desc_read(ex->desc_ctx, va, ndw, b)) { *code = XLAT12_TDESC_READ; return 0; }
    for (uint32_t k = 0; k < ndw; k++) if (w[k] != b[k]) { *code = XLAT12_TDESC_UNSTABLE; return 0; }
    return 1;
}

static uint64_t d_tbl_off(uint32_t v, uint32_t sh) { return (uint64_t)(int64_t)(int32_t)(v << sh); }   /* s_lshl + s_ashr 31 */

/* build 0.0.448 (review addition item 8) — a class-11 row's OWN shape, checked BEFORE any placement:
 * `nsamp` must be nonzero (a row with samptbl set but nothing to place would still redirect the class-11 SGPR
 * pair at a table it wrote no entries into) and must equal `ntex` (S5-COVERAGE-PART2.md Q1: entry i sits at
 * samptbl_va + 8*i, one per texture, by construction - a mismatched count places the wrong number of entries for
 * the images it pairs them with). Pure and exported so a test can drive it directly, exactly like
 * xlat12_class11_entry_read below: d_table_desc calls this SAME function, never a reimplementation. */
int xlat12_class11_row_ok(uint32_t ntex, uint32_t nsamp)
{
    return nsamp != 0u && nsamp == ntex;
}

/* build 0.0.447 (S5-COVERAGE-PART2.md Q1) — see xlat12_ib.h's own comment. d_table_desc's class-11 path below
 * calls this SAME function; nothing here is a reimplementation for tests to drift from. */
uint32_t xlat12_class11_entry_read(const xlat12_draw_extra *ex, uint64_t samptbl_va, uint32_t i, uint32_t *idx)
{
    uint32_t ent[2], code = 0;
    if (!d_tbl_read(ex, samptbl_va + 8ull * i, 2u, ent, &code)) return code;
    if (ent[0] >> 31) return XLAT12_TDESC_SAMP_OVERRIDE;
    if (idx) *idx = ent[0];
    return 0;
}

/* build 0.0.470 (NO-SAMPLER-CLASS10.md section 2) — see xlat12_ib.h's own comment. d_table_desc's class-10 path calls
 * this SAME function. ONE dword at textbl_va + byte offset `off`, read TWICE (d_tbl_read: READ / UNSTABLE). No bit-31
 * rule: a class-10 entry is an image-heap index the program shifts by 5 and sign-extends (AZ's `s_lshl_b32 ..., 5`, no
 * s_lshr 31 on it), exactly like a direct texture index, which carries no override either. */
uint32_t xlat12_class10_entry_read(const xlat12_draw_extra *ex, uint64_t textbl_va, uint32_t off, uint32_t *idx)
{
    uint32_t w = 0, code = 0;
    if (!ex || !ex->desc_read) return XLAT12_TDESC_READ;
    if (!d_tbl_read(ex, textbl_va + (uint64_t)off, 1u, &w, &code)) return code;
    if (idx) *idx = w;
    return 0;
}

/* build 0.0.470 — THE SHAPE OF A ROW, from its own fields (never from a hand list). */
static int d_tbl_c10(const DTableAbi *a) { return a->textbl1 != 0u; }
static int d_tbl_c11(const DTableAbi *a) { return a->samptbl != 0xffu; }
static int d_tbl_nosamp(const DTableAbi *a) { return a->samp == 0xffu && a->samptbl == 0xffu && a->textbl1 == 0u; }

/* build 0.0.470 (NO-SAMPLER-CLASS10.md section 2, "Row check (TOO_MANY)") — a row's OWN shape, checked before
 * anything is read, so a malformed row is a build-time defect refused TOO_MANY, never placed. Every row: table pair in
 * range, 1 <= ntex. CLASS 10: not also class 11, no nsamp, ntex <= 3, the textbl pair in range, a DIRECT sampler in
 * range (AZ's shape; a class-10 no-sampler row was never designed), tex = {0xff,0xff,0xff}, tent 8-aligned and strictly
 * increasing over ntex and zero beyond. EVERY OTHER ROW (direct, no-sampler, class 11): ntex <= 2 (tex[2] is class 10's
 * alone), each tex slot in range, tent all zero; class 11 keeps 0.0.447/0.0.448's own rules (nsamp <= the cap and
 * xlat12_class11_row_ok, the samptbl pair in range); a no-sampler row has nsamp 0; a direct row a sampler slot in range.
 * Every row shipped before 0.0.470 passes (test_xlat12_ib.c N4 asserts it for every row), so this changes no answer
 * for them. */
static int d_tbl_row_ok(const DTableAbi *a)
{
    if (a->table + 1u >= D_PS_UDN || a->ntex < 1u) return 0;
    if (d_tbl_c10(a)) {
        if (d_tbl_c11(a) || a->nsamp || a->ntex > 3u) return 0;
        if (a->textbl1 >= D_PS_UDN) return 0;   /* the pair (textbl1 - 1, textbl1) must both be PS slots */
        if (a->samp >= D_PS_UDN) return 0;
        for (uint32_t i = 0; i < 3u; i++) if (a->tex[i] != 0xffu) return 0;
        for (uint32_t i = 0; i < 3u; i++) {
            if (i >= a->ntex) { if (a->tent[i]) return 0; continue; }
            if (a->tent[i] & 7u) return 0;
            if (i && a->tent[i] <= a->tent[i - 1u]) return 0;
        }
        return 1;
    }
    if (a->ntex > 2u) return 0;
    for (uint32_t i = 0; i < a->ntex; i++) if (a->tex[i] >= D_PS_UDN) return 0;
    for (uint32_t i = 0; i < 3u; i++) if (a->tent[i]) return 0;
    if (d_tbl_c11(a))
        return a->nsamp <= XLAT12_TDESC_TABLE_MAX_SAMP && xlat12_class11_row_ok(a->ntex, a->nsamp) && a->samptbl + 1u < D_PS_UDN;
    if (d_tbl_nosamp(a)) return a->nsamp == 0u;
    return a->samp < D_PS_UDN;
}

/* build 0.0.470 — the S# records a row places: class 11 one per entry (0.0.447), the no-sampler shape NONE, every
 * other row (direct, class 10) exactly one. */
static uint32_t d_tbl_nsamp_eff(const DTableAbi *a)
{
    if (d_tbl_c11(a)) return a->nsamp < 2u ? a->nsamp : 2u;
    return d_tbl_nosamp(a) ? 0u : 1u;
}

/* build 0.0.470 — THE ONE `need` (dwords a fresh placement's body must hold, before alignment and the optional
 * invalidate): [table 8][T# 8 x ntex][S# 4 x nsampEff], then class 11's [entries {k,0} x nsamp] (0.0.447) or class 10's
 * entry region [tent[ntex-1]/4 + 2 dwords, zero, entry i = {i,0} at +tent[i]/4] (NO-SAMPLER-CLASS10.md section 2: AZ
 * 8 + 24 + 4 + 20 = 56). The no-sampler shape: 8 + 8*ntex (T: 16). d_table_desc and xlat12_table_abi_need both call
 * this, so a test of the export is a test of the placement. */
static uint32_t d_tbl_need(const DTableAbi *a)
{
    uint32_t need = 8u + 8u * a->ntex + 4u * d_tbl_nsamp_eff(a);
    if (d_tbl_c11(a)) need += 2u * a->nsamp;
    if (d_tbl_c10(a)) need += (uint32_t)a->tent[a->ntex - 1u] / 4u + 2u;
    return need;
}

/* build 0.0.470 (NO-SAMPLER-CLASS10.md section 2, "Apple's entry-table page must be named") — 1 when this row's
 * ABI-pointer row exists and declares `slot` as the first slot of one of its pointers. d_table_desc requires it for a
 * class-10 row's textbl slot and a class-11 row's samptbl slot (AI retroactively): the entry table is a page the program
 * reads, and the ABI-pointer export is the only place it is named. */
static int d_tbl_abi_declares(const DTableAbi *a, uint32_t slot)
{
    const xlat12_abi_ptrs *ap = xlat12_abi_ptr_row(a->ndw, a->fnv);
    uint32_t over = 0u;
    const uint32_t np = xlat12_abi_ptr_n(ap, &over);
    if (!ap || over) return 0;
    for (uint32_t q = 0; q < np; q++) if (ap->slot[q] == slot) return 1;
    return 0;
}

/* build 0.0.454 item 1 (XLAT12_EXTRA_TABLE_REUSE, switch 48; xlat12_ib.h's own comment on the flag). 1 when
 * user-data slot k still holds the reusable shadow's redirect: the shadow wrote it (sh.mask) and no later write
 * reached the slot (ud_pos is still the redirect's own position, ppos). */
static int d_sh_holds(const DTable *tb, const DPair *p, uint32_t k)
{
    return k < D_PS_UDN && tb->sh.valid && ((tb->sh.mask >> k) & 1u) && ((p->ud_seen >> k) & 1u) && p->ud_pos[k] == tb->ppos[k];
}

/* 1 when slot k is one of row a's OWN table / texture / sampler slots and still holds the shadow's redirect. */
static int d_sh_row_holds(const DTableAbi *a, const DTable *tb, const DPair *p, uint32_t k)
{
    int row = (k == a->table || k == a->table + 1u || k == a->samp);
    /* build 0.0.470: widened to tex[3]. Reached only for a row d_sh_reuse_ok admitted (never a new shape); a
     * class-10 row's tex[] is 0xff, which no slot k < D_PS_UDN ever equals. */
    for (uint32_t i = 0; i < a->ntex && i < 3u; i++) if (k == a->tex[i]) row = 1;
    return row && d_sh_holds(tb, p, k);
}

/* May the draw whose in-force row is `a` keep the reusable shadow? The flag, a live shadow, a direct-sampler row
 * naming the SAME table and sampler slots, the table pair still holding the shadow's redirect, and every texture /
 * sampler slot either still holding it or written in THIS region. A slot written only in an EARLIER region (not by
 * us) answers 0: the draw takes the fresh path, which refuses it exactly as before (SLOT_SHARED, or REDIRECTED). */
static int d_sh_reuse_ok(const xlat12_draw_extra *ex, const DTableAbi *a, const DPair *p, const DTable *tb, uint32_t region_from)
{
    if (!ex || !(ex->flags & XLAT12_EXTRA_TABLE_REUSE) || !tb->sh.valid || a->samptbl != 0xffu || a->ntex > 2u) return 0;
    /* build 0.0.470 (NO-SAMPLER-CLASS10.md section 6): the two new shapes never reuse a shadow (and never record one:
     * their placement sets sh.valid 0, below). Explicit, not left to the ntex/samp checks that happen to exclude them. */
    if (d_tbl_nosamp(a) || d_tbl_c10(a)) return 0;
    if (a->table != tb->sh.table || a->samp != tb->sh.samp) return 0;
    if (!d_sh_holds(tb, p, a->table) || !d_sh_holds(tb, p, a->table + 1u)) return 0;
    uint32_t sl[3], ns = 0;
    sl[ns++] = a->samp;
    for (uint32_t i = 0; i < a->ntex; i++) {
        if (a->tex[i] == a->table || a->tex[i] == a->table + 1u || a->tex[i] == a->samp) return 0;   /* malformed row */
        sl[ns++] = a->tex[i];
    }
    for (uint32_t i = 0; i < ns; i++) {
        const uint32_t k = sl[i];
        if (d_sh_holds(tb, p, k)) continue;
        if (k >= D_PS_UDN || !((p->ud_seen >> k) & 1u) || p->ud_pos[k] < region_from) return 0;
    }
    return 1;
}

/* 1 when an un-redirected PS slot k this translation wrote still carries exactly that write as far as the
 * re-emission carry can tell: no redirect of ours sits there and the carry (Apple's last raw value for the slot,
 * cleared whole by a non-proven CONTEXT_CONTROL) equals the output dword at the slot's last write. Such a declared
 * ABI-pointer slot is not re-emitted by a REUSING draw and is exported as known by it. Needs the carry. */
static int d_sh_abi_known(const xlat12_draw_extra *ex, const DTable *tb, const DPair *p, const uint32_t *out, uint32_t k)
{
    if (!ex || !(ex->flags & XLAT12_EXTRA_UD_REEMIT) || !ex->ud_carry || k >= D_PS_UDN) return 0;
    if (!((p->ud_seen >> k) & 1u)) return 0;
    if (((tb->patched >> k) & 1u) && p->ud_pos[k] == tb->ppos[k]) return 0;
    if (!((ex->ud_carry->ps_ok >> k) & 1u)) return 0;
    return ex->ud_carry->ps_val[k] == out[p->ud_pos[k]];
}

/* build 0.0.455 item 1 (XLAT12_EXTRA_VS_KNOWN, switch 52; 's known-slot rule; xlat12_ib.h's own
 * comment on the flag). 1 when a VERTEX user-data slot k this translation SAW still carries exactly the write the
 * carry last recorded for it: vs_ok set, vs_val[k] == out[pos[k]]. Mirrors d_sh_abi_known's PS test, but takes the
 * raw (seen, pos) pair rather than a DPair so d_readset_stage - which only ever holds that pair, generically for
 * both stages - can call it too. UNLIKE d_sh_abi_known, no "redirect of ours" exclusion is needed: DTable's own
 * redirect bookkeeping (`patched`/`ppos`) is PS-only (d_table_desc never redirects a vertex slot), so there is no
 * such redirect for a vertex slot to be confused with. */
static int d_vs_slot_known(const xlat12_draw_extra *ex, uint32_t seen, const uint32_t *pos, const uint32_t *out, uint32_t k)
{
    if (!ex || !(ex->flags & XLAT12_EXTRA_VS_KNOWN) || !ex->ud_carry || k >= D_VS_UDN) return 0;
    if (!((seen >> k) & 1u)) return 0;
    if (!((ex->ud_carry->vs_ok >> k) & 1u)) return 0;
    return ex->ud_carry->vs_val[k] == out[pos[k]];
}

/* build 0.0.480 (XLAT12_EXTRA_UNIT) — the unit's own state, or NULL when the flag is off: every unit site tests it. */
#define D_NOINLINE __attribute__((noinline))
static xlat12_unit *d_unit_of(const xlat12_draw_extra *ex)
{
    return (ex && (ex->flags & XLAT12_EXTRA_UNIT)) ? ex->unit : 0;
}

/* P3: open the next deferred block for the placement d_table_desc is about to build, and record everything its
 * placement will need: the storage layout [8][T# x tcap][S# x scap][entries ext_len] (for a reuse-capable direct row
 * under switch 48 the full D_SH_TMAX / D_SH_SMAX capacity, since the room it will have is not known yet - d_unit_finish
 * places only what is used), its alignment, and the OUTPUT dwords its VA must be written to once placed (the table
 * pointer pair, and the class-10 texture-entry or class-11 sampler-entry pointer pair). Returns the zeroed storage, or
 * NULL when the pending list is full or the layout does not fit a slot (d_table_desc then refuses TOO_MANY: never
 * truncated, never overwritten). *tcap / *scap are the layout d_table_desc writes. */
static D_NOINLINE uint32_t *d_unit_pend(xlat12_unit *U, const DTableAbi *a, const DPair *p, int grow, uint32_t nsampEff,
                                        uint32_t need, uint32_t alignMask, uint32_t draw_at, uint32_t *tcap, uint32_t *scap)
{
    const uint32_t cap = (U->pend_cap && U->pend_cap < XLAT12_UNIT_PEND_MAX) ? U->pend_cap : XLAT12_UNIT_PEND_MAX;
    if (U->npend >= cap) return 0;
    const int c10 = d_tbl_c10(a), c11 = d_tbl_c11(a);
    if (grow) { *tcap = D_SH_TMAX; *scap = D_SH_SMAX; }
    const uint32_t sStore = (c10 || c11 || d_tbl_nosamp(a)) ? nsampEff : *scap;
    const uint32_t ext = need - (8u + 8u * a->ntex + 4u * nsampEff);
    if (8u + 8u * *tcap + 4u * sStore + ext > XLAT12_UNIT_PEND_DW) return 0;
    xlat12_unit_pend *b = &U->pend[U->npend];
    b->off = U->npend * XLAT12_UNIT_PEND_DW;
    b->kind = c10 ? 10u : c11 ? 11u : 0u;
    b->tcap = *tcap; b->tn = a->ntex; b->scap = sStore; b->sn = nsampEff; b->nsamp_eff = nsampEff; b->ext_len = ext;
    b->align_mask = alignMask; b->draw_at = draw_at;
    b->tpos[0] = p->ud_pos[a->table]; b->tpos[1] = p->ud_pos[a->table + 1u];
    b->epos[0] = 0xFFFFFFFFu; b->epos[1] = 0xFFFFFFFFu;
    if (c10) { b->epos[0] = p->ud_pos[a->textbl1 - 1u]; b->epos[1] = p->ud_pos[a->textbl1]; }
    else if (c11) { b->epos[0] = p->ud_pos[a->samptbl]; b->epos[1] = p->ud_pos[a->samptbl + 1u]; }
    b->placed_len = 0u;
    uint32_t *B = &U->dw[b->off];
    for (uint32_t k = 0; k < XLAT12_UNIT_PEND_DW; k++) B[k] = 0u;
    U->npend++;
    return B;
}
