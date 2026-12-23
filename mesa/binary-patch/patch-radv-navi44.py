#!/usr/bin/env python3
"""Gives the RADV inside Navi48Metal.bundle the Navi 44 identification of ../radv-gfx1200-runtime.patch (#16, moka12579):
    d.dev.external_rev = 0x40 + d.dev.chip_rev;      (chip_rev is 1 in Mesa's gfx1201 table: 0x41; the copy kept Navi 48's 0x51)
The shipped library is a release build whose Mesa tree no longer exists, so it gets the change in place, as it got the BO-handle
race fix (archive/port-0.0.982/install/16-radv-bo-race). Only acd_device_initialize's GC 12.0.0 branch changes, which a Navi 48
card never enters. Its four 32-bit stores of 0xff (cu_bitmap, 40 bytes) become two 64-bit ones; the room holds the new store.
usage: patch-radv-navi44.py <in.dylib> <out.dylib>     Test: test-radv-navi44.py"""
import struct, sys

START, END = 0x2EF341, 0x2EF369            # the four stores
UUID = bytes.fromhex('2ABE168336A93ABF9DD52A116B67E2C1')
DEVICE_ID = 0x2EF2F9 + 0xF6752F            # &d.dev.device_id, from the store of 0x7590; external_rev is two words on
BITMAP = 0x1256860                         # &d.dev.cu_bitmap[0][0]; [1][0] is 16 bytes on
OLD = b''.join(b'\xc7\x05' + struct.pack('<iI', a - (START + 10 * (i + 1)), 0xFF)
               for i, a in enumerate((BITMAP + 4, BITMAP, BITMAP + 20, BITMAP + 16)))


def new_code():
    c = b'\x48\xb8' + struct.pack('<Q', 0x000000FF000000FF)                                 # movabsq $0xff000000ff, %rax
    for a in (BITMAP, BITMAP + 16):
        c += b'\x48\x89\x05' + struct.pack('<i', a - (START + len(c) + 7))                  # movq %rax, a(%rip)
    c += b'\xc7\x05' + struct.pack('<iI', DEVICE_ID + 8 - (START + len(c) + 10), 0x41)      # movl $0x41, external_rev(%rip)
    return c + b'\x66\x0f\x1f\x44\x00\x00'                                                  # 6-byte nop


def patch(b):
    new = new_code()
    assert len(new) == len(OLD) == END - START
    if b[:4] != b'\xcf\xfa\xed\xfe' or UUID not in b[:4096]:
        raise SystemExit('not the expected library (UUID)')
    if b[0x2EF2EF:0x2EF2F9] != b'\xc7\x05' + struct.pack('<iI', 0xF6752F, 0x7590) or b[END:END + 2] != b'\x48\xb8':
        raise SystemExit('not the expected library (code around the stores)')
    if b[START:END] == new:
        return b
    if b[START:END] != OLD:
        raise SystemExit('not the expected library (the stores)')
    return b[:START] + new + b[END:]


if __name__ == '__main__':
    src = open(sys.argv[1], 'rb').read()
    out = patch(src)
    open(sys.argv[2], 'wb').write(out)
    print('ok: %d bytes changed' % sum(x != y for x, y in zip(src, out)))
