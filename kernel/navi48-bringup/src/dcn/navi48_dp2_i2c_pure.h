// d30: which I2C-over-AUX phases the second DisplayPort display's monitor may be asked for (pure; host test tests/dp2_i2c_test.cpp).
//   0x6e / 0x6f   DDC/CI (the monitor's own controls: brightness, contrast, input ...): everything.
//   0xa0 / 0xa1   the EDID EEPROM: reads, and the write that sets the read offset (at most one byte). Never data: a written EDID breaks a monitor.
//   0x60          the E-DDC segment pointer: at most one byte.
// Any other address is refused.
#pragma once
#include "../Navi48AuxOwner.h"
#define N48_DP2_I2C_FUNCTION "navi48.dp2-i2c.v1"      // the display nub: (Request *, Reply *) = one phase; (NULL, uint32_t *) = is it offered (1)
namespace n48dp2i2c {
constexpr uint32_t kSubAddress = 2u;                   // kIOI2CUseSubAddressCommFlag
inline bool write_ok(uint32_t address, uint32_t bytes, bool sub) {
	if (address == 0x6eu) return true;
	return (address == 0xa0u || address == 0x60u) && bytes + (sub ? 1u : 0u) <= 1u;
}
inline bool allowed(const n48auxowner::Request &q) {
	const bool sub = (q.flags & kSubAddress) != 0u;
	if (q.sendType && !write_ok(q.sendAddress, q.sendBytes, sub)) return false;
	if (q.replyType) {
		if (q.replyAddress != 0x6fu && q.replyAddress != 0xa1u) return false;
		if (sub && !write_ok(q.replyAddress & ~1u, 0u, true)) return false;      // the reply's sub-address is a one-byte write
	}
	return q.sendType || q.replyType;
}
}
