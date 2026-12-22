// The third display's bring-up in HDMI mode (NVRAM navi48-hdmi3audio=1): the same lists and commands as in DVI mode except the encoder mode and the
// packet generator bits, accepted by the unchanged instance guard; with the switch off, bit for bit what they were.
#include "dcn/navi48_disp2.h"
#include "dcn/navi48_dmubcmd.h"
#include <cassert>
#include <cstdio>
#include <cstring>
int main() {
	for (uint32_t c = 0; c < 2; c++) {
		n48d2_monb_on_c = c; n48d2_step dvi[N48D2_MAX_STEPS + 2] = {}, hdmi[N48D2_MAX_STEPS + 2] = {}; uint32_t bad = 0;
		n48d2_monb_hdmi = 0; const uint32_t a = c ? n48d2_build_connect2c(dvi) : n48d2_build_connect2(dvi);
		n48d2_monb_hdmi = 1; const uint32_t b = c ? n48d2_build_connect2c(hdmi) : n48d2_build_connect2(hdmi);
		assert(b == a + 1 && n48d2_guard_list_g(&n48d1_geom_1080p60, N48D2_INST_MONB, dvi, a, &bad) == 0 && n48d2_guard_list_g(&n48d1_geom_1080p60, N48D2_INST_MONB, hdmi, b, &bad) == 0);
		unsigned mode = 0, extra = 0;
		for (uint32_t i = 0, j = 0; j < b; j++) {
			if (i < a && dvi[i].abs == hdmi[j].abs && dvi[i].mask == hdmi[j].mask) { if (dvi[i].val != hdmi[j].val) { assert(dvi[i].mask == 7 && dvi[i].val == 2 && hdmi[j].val == 3); mode++; } i++; }
			else { assert(hdmi[j].mask == 0x19 && hdmi[j].val == 0x19 && hdmi[j].abs == (c ? N48D2_DIG2_HDMI_CONTROL : N48D2_DIG3_HDMI_CONTROL)); extra++; }
		}
		assert(mode == 1 && extra == 1);
	}
	const n48dm_tpl *t[] = { n48dm_tpl_get(N48DM_TPL_PCLK_OTG2_ON), n48dm_tpl_get(N48DM_TPL_PHYD_ENABLE_DVI), n48dm_tpl_get(N48DM_TPL_DIGD_SETUP_DVI), &n48dm_tpls_c2[0], &n48dm_tpls_c2[1], &n48dm_tpls_c2[2] };
	for (auto *x : t) {
		uint32_t d[5]; memcpy(d, x->dw, sizeof d); n48dm_tpl_hdmi(d); unsigned diff = 0;
		for (int i = 0; i < 5; i++) if (d[i] != x->dw[i]) { diff++; assert((d[i] ^ x->dw[i]) == 0x10000u && (d[i] >> 16 & 255) == 3); }
		assert(diff == 1);
	}
	puts("hdmi3_mode_test: PASS");
}
