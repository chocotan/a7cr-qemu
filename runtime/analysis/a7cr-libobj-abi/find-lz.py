#!/usr/bin/env python3
"""Locate the A7CR libObj Lz77Decoder vtable entries by reloc, read-only.

A7M4 anchors (for method, not for values): decodeImpl prologue
`d10243ff` (sub sp,sp,#0x90), stream getter `f9400800 d65f03c0`
(ldr x0,[x0,#16]; ret), bitmap write-lock thunk starting `f9400802`
(ldr x2,[x0]) then `br x4`.

This script lists every .rela.dyn target whose addend lands on a function
with those prologues and prints the slot address, so the LZ vtable slot can be
matched against the RTTI name instead of guessed.
"""
import struct
import sys
from pathlib import Path

LIB = Path(sys.argv[1] if len(sys.argv) > 1 else
           '/home/choco/Downloads/20261009sony7c2/final/a7cr-qemu/'
           'runtime/analysis/menu-root/usr/lib/libObj.so')
data = LIB.read_bytes()
if data[:4] != b'\x7fELF':
    raise SystemExit('not an ELF')

phoff = struct.unpack_from('<Q', data, 32)[0]
phentsize, phnum = struct.unpack_from('<HH', data, 54)
segs = []
for i in range(phnum):
    p_type, _, p_off, p_va, _, p_filesz, _, _ = struct.unpack_from(
        '<IIQQQQQQ', data, phoff + i * phentsize)
    if p_type == 1:
        segs.append((p_va, p_filesz, p_off))


def offset(va):
    for start, size, off in segs:
        if start <= va < start + size:
            return off + (va - start)
    return None


def u32(va):
    off = offset(va)
    return None if off is None else struct.unpack_from('<I', data, off)[0]


# Dynamic section -> RELA table
dyn = None
for i in range(phnum):
    p_type, _, p_off, p_va, _, p_filesz, _, _ = struct.unpack_from(
        '<IIQQQQQQ', data, phoff + i * phentsize)
    if p_type == 2:
        dyn = p_off, p_filesz
rela_off = rela_size = None
off, size = dyn
for i in range(size // 16):
    tag, val = struct.unpack_from('<QQ', data, off + i * 16)
    if tag == 7:      # DT_RELA
        rela_va = val
    elif tag == 8:    # DT_RELASZ
        rela_size = val
    elif tag == 0:
        break
rela_off = offset(rela_va)

PATTERNS = {
    'LZ_DECODE_PROLOGUE': b'\xff\x43\x02\xd1',
    'STREAM_GETTER': bytes.fromhex('000840f9c0035fd6'),
    'BITMAP_WRITE_LOCK_HEAD': bytes.fromhex('020840f9'),
}

found = []
for i in range(rela_size // 24):
    r_offset, r_info, r_addend = struct.unpack_from('<QQq', data, rela_off + i * 24)
    kind = r_info & 0xffffffff
    if kind != 1027:   # R_AARCH64_RELATIVE
        continue
    if r_addend <= 0:
        continue
    target = offset(r_addend)
    if target is None or target + 8 > len(data):
        continue
    window = data[target:target + 8]
    for name, pattern in PATTERNS.items():
        if window.startswith(pattern):
            found.append((name, r_offset, r_addend))

for name, slot, target in sorted(found):
    print('%-24s slot=%#x -> %#x' % (name, slot, target))
print('total', len(found))
