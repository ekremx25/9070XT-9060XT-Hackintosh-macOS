#!/usr/bin/env python3
"""Runs the GC 12.0.0 branch of acd_device_initialize from the library before and after patch-radv-navi44.py (Unicorn) and compares
the card description it makes: external_rev must be the only difference.   usage: test-radv-navi44.py <original.dylib>"""
import importlib.util, os, struct, sys
from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_HOOK_CODE
from unicorn.x86_const import *

spec = importlib.util.spec_from_file_location('p', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'patch-radv-navi44.py'))
p = importlib.util.module_from_spec(spec); spec.loader.exec_module(p)
D, SIZE, BEGIN, END, MEMCPY, GB = p.BITMAP, 0xE90, 0x2EF285, 0x2EF3CE, 0x8203A2, 0x0C0C0C0C


def run(lib, fill):
    u = Uc(UC_ARCH_X86, UC_MODE_64)
    u.mem_map(0, 0x1400000); u.mem_write(0, lib[:0x11AF000])
    u.mem_map(0x7000000, 0x100000)
    d = 0x2EF28F + struct.unpack('<i', lib[0x2EF28B:0x2EF28F])[0]            # leaq d(%rip), %rdi
    gb = 0x2EF2E9 + struct.unpack('<i', lib[0x2EF2E5:0x2EF2E9])[0]
    base = bytearray(fill(i) for i in range(SIZE))
    struct.pack_into('<III', base, p.DEVICE_ID - d, 0x7550, 1, 0x51)         # Mesa's gfx1201: chip_rev 1, external_rev 0x51
    u.mem_write(0x7010000, bytes(base)); u.mem_write(gb, struct.pack('<I', GB))
    u.mem_write(d - 64, b'\x5a' * (SIZE + 128))                              # guard bytes on both sides
    def step(uc, addr, size, _):
        if addr == MEMCPY:
            di, si, n, sp = (uc.reg_read(r) for r in (UC_X86_REG_RDI, UC_X86_REG_RSI, UC_X86_REG_RDX, UC_X86_REG_RSP))
            uc.mem_write(di, bytes(uc.mem_read(si, n)))
            uc.reg_write(UC_X86_REG_RSP, sp + 8); uc.reg_write(UC_X86_REG_RIP, struct.unpack('<Q', uc.mem_read(sp, 8))[0])
    u.hook_add(UC_HOOK_CODE, step)
    u.reg_write(UC_X86_REG_R13, 0x7010000); u.reg_write(UC_X86_REG_R15, 0)
    u.reg_write(UC_X86_REG_RBP, 0x7080000); u.reg_write(UC_X86_REG_RSP, 0x7070000); u.mem_write(0x7080000 - 0x30, struct.pack('<Q', 0x7090000))
    u.emu_start(BEGIN, END)
    regs = {r: u.reg_read(r) for r in (UC_X86_REG_RAX, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RSP, UC_X86_REG_RBP)}
    return d, bytes(u.mem_read(d - 64, SIZE + 128)), regs


old = open(sys.argv[1], 'rb').read(); new = p.patch(old)
assert p.patch(new) == new
for fill in (lambda i: 0, lambda i: 0xFF, lambda i: (i * 37 + 11) & 255):
    d, a, ra = run(old, fill); _, b, rb = run(new, fill)
    off = p.DEVICE_ID - d + 64
    dev = lambda m: struct.unpack_from('<III', m, off)
    assert dev(a) == (0x7590, 1, 0x51) and dev(b) == (0x7590, 1, 0x41), (dev(a), dev(b))
    assert [i for i in range(len(a)) if a[i] != b[i]] == [off + 8] and ra == rb
    bm = p.BITMAP - d + 64
    assert struct.unpack_from('<8I', b, bm) == (0xFF, 0xFF, 0, 0, 0xFF, 0xFF, 0, 0)
for bad in (old[:0x2EF2F0] + b'\0' + old[0x2EF2F1:], old[:p.START + 3] + b'\1' + old[p.START + 4:], b'\0' * len(old)):
    try: p.patch(bad)
    except SystemExit: pass
    else: raise AssertionError('a wrong library was accepted')
print('OK: external_rev 0x51 -> 0x41 is the only difference (3 base tables, registers equal); wrong libraries refused')
