#!/usr/bin/env python3
"""Find every reference to a VA inside an AArch64 shared object.

Read-only. This is the evidence gatherer for the A7CR offset report: for a
given target VA it reports

  * adrp+add / adrp+ldr pairs in .text that materialise the address
    (function-pointer arguments, e.g. a pthread entry)
  * R_AARCH64_RELATIVE entries in .rela.dyn whose addend is the target
    (data tables / vtables pointing at the code)
  * the raw pointer value anywhere in the file image, with its VA

The caller's function start is reported as the nearest preceding
`stp x29, x30, [sp, #imm]!` or `sub sp, sp, #imm`, plus the disassembly window
so the call site can be read directly.

Usage:
  TMPDIR=<project dir> python3 a7cr_appfw_xref.py <elf> <hex-va> [<hex-va> ...]
  TMPDIR=<project dir> python3 a7cr_appfw_xref.py <elf> --plt-callers <symbol>

The --plt-callers mode resolves an imported symbol's PLT stub and lists every
`bl <stub>` site in .text, with the enclosing function start. That is more
reliable than the adrp+add scan for finding a thread entry passed to
pthread_create (its address is often materialised by adrp+add, but the caller of
a named runtime function is unambiguous).
"""

import struct
import sys

from elftools.elf.elffile import ELFFile

R_AARCH64_RELATIVE = 1027
PAGE = 0x1000


def load(path):
    with open(path, "rb") as fh:
        elf = ELFFile(fh)
        segs = [(s["p_offset"], s["p_vaddr"], s["p_filesz"]) for s in elf.iter_segments()
                if s["p_type"] == "PT_LOAD"]
        secs = {s.name: (s["sh_addr"], s["sh_offset"], s["sh_size"])
                for s in elf.iter_sections()}
        symbols = {}
        symtab = elf.get_section_by_name(".symtab")
        if symtab is not None:
            for s in symtab.iter_symbols():
                if s.name:
                    symbols[s["st_value"]] = s.name
        plt = []
        rela_plt = elf.get_section_by_name(".rela.plt")
        if rela_plt is not None:
            dynsym = elf.get_section_by_name(".dynsym")
            for r in rela_plt.iter_relocations():
                nm = dynsym.get_symbol(r["r_info_sym"]).name
                plt.append((r["r_offset"], nm))
        dynsym_tbl = elf.get_section_by_name(".dynsym")
        dyn_names = [s.name for s in dynsym_tbl.iter_symbols()]
        rela_dyn = elf.get_section_by_name(".rela.dyn")
        rela_off = secs[".rela.dyn"][1]
        rela = list(rela_dyn.iter_relocations())
    with open(path, "rb") as fh:
        data = fh.read()
    return data, segs, secs, plt, rela, rela_off, dyn_names


def va_to_foff(segs, va):
    for poff, vaddr, filesz in segs:
        if vaddr <= va < vaddr + filesz:
            return poff + (va - vaddr)
    return None


def foff_to_va(segs, foff):
    for poff, vaddr, filesz in segs:
        if poff <= foff < poff + filesz:
            return vaddr + (foff - poff)
    return None


def sec_of(secs, va):
    for name, (addr, _o, size) in secs.items():
        if size and addr <= va < addr + size:
            return name
    return None


def decode_adrp(w, pc):
    """Decode ADRP at address pc -> page base VA."""
    if (w & 0x9F00001F) != 0x90000000:
        return None
    immlo = (w >> 29) & 0x3
    immhi = (w >> 5) & 0x7FFFF
    imm = (immhi << 2) | immlo
    if imm & (1 << 20):
        imm -= 1 << 21
    rd = w & 0x1F
    return rd, ((pc & ~PAGE) + (imm << 12)) & 0xFFFFFFFFFFFF


def decode_add_imm(w):
    """ADD (immediate) 64-bit -> (rd, rn, imm12, shift)."""
    if (w & 0x7F000000) != 0x11000000:
        return None
    rd, rn = w & 0x1F, (w >> 5) & 0x1F
    imm = (w >> 10) & 0xFFF
    sh = (w >> 22) & 0x3
    return rd, rn, imm, sh


def decode_ldr_imm(w):
    """LDR (immediate, unsigned offset, 64-bit) -> (rt, rn, imm12)."""
    if (w & 0xFFC00000) != 0xF9400000:
        return None
    rt, rn = w & 0x1F, (w >> 5) & 0x1F
    return rt, rn, ((w >> 10) & 0xFFF) * 8


def find_func_start(data, segs, secs, va):
    """Earliest plausible function start at or before va, scanning back up to
    0x1000 bytes and stopping at the .text section start.

    Earliest, not nearest: a `sub sp, sp, #imm` that opens a frame is followed
    immediately by `stp x29, x30, [sp, #imm]!`, so nearest-match would report the
    stp and miss the real entry. Verified on A7M4, where this returns 0x183dfe8
    for the uxengine_init2 call site 0x183dffc, matching the published value.
    """
    text_va = secs[".text"][0]
    off = va_to_foff(segs, va)
    found = None
    for back in range(0, 0x1000, 4):
        o = off - back
        if o < 0:
            break
        v = foff_to_va(segs, o)
        if v is None or v < text_va:
            break
        w = struct.unpack_from("<I", data, o)[0]
        if (w & 0xFFC07FFF) == 0xA9807BFD:           # stp x29,x30,[sp,#imm]!
            found = (v, o, "stp x29,x30,[sp,#imm]!")
        elif (w & 0xFF8003FF) == 0xD10003FF:         # sub sp, sp, #imm
            found = (v, o, "sub sp,sp,#imm")
    return found if found else (None, None, None)


def disasm(data, segs, secs, va, count=14):
    """Return raw words + a tiny mnemonic hint; the report quotes objdump."""
    out = []
    off = va_to_foff(segs, va)
    for i in range(count):
        o = off + i * 4
        if o + 4 > len(data):
            break
        w = struct.unpack_from("<I", data, o)[0]
        out.append((va + i * 4, w))
    return out


def xrefs(path, target_va):
    data, segs, secs, plt, rela, rela_off, _ = load(path)
    res = {"path": path, "target_va": target_va,
           "target_file_offset": va_to_foff(segs, target_va),
           "target_section": sec_of(secs, target_va),
           "adrp_pairs": [], "rela": [], "raw_pointers": []}

    text_va, text_off, text_size = secs[".text"]
    target_page = target_va & ~PAGE
    lo12 = target_va & 0xFFF
    # collect adrp instructions that load the target page
    adrp_at = {}
    for o in range(text_off, text_off + text_size - 8, 4):
        w = struct.unpack_from("<I", data, o)[0]
        d = decode_adrp(w, foff_to_va(segs, o))
        if d is None:
            continue
        rd, page = d
        if page != target_page:
            continue
        adrp_at[foff_to_va(segs, o)] = rd
    for pc, rd in adrp_at.items():
        o = va_to_foff(segs, pc)
        for step in (4, 8, 12, 16):
            w = struct.unpack_from("<I", data, o + step)[0]
            add = decode_add_imm(w)
            if add and add[0] == rd and add[1] == rd and add[2] == lo12 and add[3] == 0:
                res["adrp_pairs"].append({
                    "adrp_va": pc, "add_va": pc + step})
            ldr = decode_ldr_imm(w)
            if ldr and ldr[0] == rd and ldr[1] == rd and ldr[2] == lo12:
                res["adrp_pairs"].append({
                    "adrp_va": pc, "ldr_va": pc + step})

    for i, r in enumerate(rela):
        if r["r_info_type"] == R_AARCH64_RELATIVE and r["r_addend"] == target_va:
            res["rela"].append({
                "index": i,
                "entry_file_offset": rela_off + i * 24,
                "r_offset": r["r_offset"],
                "slot_file_offset": va_to_foff(segs, r["r_offset"]),
                "slot_section": sec_of(secs, r["r_offset"]),
            })

    needle = struct.pack("<Q", target_va)
    pos = 0
    while True:
        pos = data.find(needle, pos)
        if pos < 0:
            break
        res["raw_pointers"].append({"file_offset": pos, "va": foff_to_va(segs, pos),
                                    "section": sec_of(secs, foff_to_va(segs, pos))})
        pos += 1

    for site in res["adrp_pairs"]:
        va = site.get("add_va") or site.get("ldr_va")
        start, _foff, why = find_func_start(data, segs, secs, va)
        site["call_site_function"] = start
        site["function_start_rule"] = why
        site["window"] = [{"va": v, "word": w} for v, w in disasm(data, segs, secs, va - 0x10)]
    return res


def plt_stub_va(path, symbol):
    """Resolve symbol -> PLT stub VA.

    The .plt section begins with the resolver stub (PLT0, 32 bytes on this
    toolchain), so import i lands at .plt + 16*(i + 2). Verified against A7M4:
    uxengine_init2 (rela.plt index 792) must be the 0x1717f00 that
    0x183dffc's `bl` targets, which fixes the +2 term.
    """
    with open(path, "rb") as fh:
        elf = ELFFile(fh)
        dynsym = elf.get_section_by_name(".dynsym")
        plt_va = elf.get_section_by_name(".plt")["sh_addr"]
        for i, r in enumerate(elf.get_section_by_name(".rela.plt").iter_relocations()):
            if dynsym.get_symbol(r["r_info_sym"]).name == symbol:
                return plt_va + 16 * (i + 2), i
    return None, None


def bl_callers(path, stub_va):
    """Every BL whose imm26 target is stub_va."""
    data, segs, secs, _plt, _rela, _ro, _dyn = load(path)
    text_va, text_off, text_size = secs[".text"]
    out = []
    for o in range(text_off, text_off + text_size - 4, 4):
        w = struct.unpack_from("<I", data, o)[0]
        if (w & 0xFC000000) != 0x94000000:
            continue
        imm = w & 0x3FFFFFF
        if imm & (1 << 25):
            imm -= 1 << 26
        pc = foff_to_va(segs, o)
        if pc + imm * 4 == stub_va:
            start, _foff, rule = find_func_start(data, segs, secs, pc)
            out.append({"call_va": pc, "function_start": start, "rule": rule})
    return out


def main():
    if len(sys.argv) == 4 and sys.argv[2] == "--plt-callers":
        path, symbol = sys.argv[1], sys.argv[3]
        stub, idx = plt_stub_va(path, symbol)
        print(f"{symbol}: rela.plt index {idx} -> PLT stub {stub if stub is None else hex(stub)}")
        if stub is None:
            return 1
        for c in bl_callers(path, stub):
            print(f"   bl@{c['call_va']:#x} in function "
                  f"{c['function_start'] if c['function_start'] is None else hex(c['function_start'])}"
                  f"  ({c['rule']})")
        return 0
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    path = sys.argv[1]
    for arg in sys.argv[2:]:
        r = xrefs(path, int(arg, 16))
        print(f"\n=== {path}  target {r['target_va']:#x} "
              f"({r['target_section']}, file {r['target_file_offset']}) ===")
        print(f"  adrp+add/ldr pairs: {len(r['adrp_pairs'])}")
        for s in r["adrp_pairs"]:
            print(f"    xref site VA {s.get('add_va') or s.get('ldr_va'):#x} "
                  f"in function {s['call_site_function'] if s['call_site_function'] is None else hex(s['call_site_function'])}"
                  f"  ({s['function_start_rule']})")
        print(f"  R_AARCH64_RELATIVE addend==target: {len(r['rela'])}")
        for s in r["rela"]:
            print(f"    rela[{s['index']}] entry foff {s['entry_file_offset']:#x} "
                  f"r_offset {s['r_offset']:#x} ({s['slot_section']}) "
                  f"slot foff {s['slot_file_offset']:#x}")
        print(f"  raw 8-byte pointers: {len(r['raw_pointers'])}")
        for s in r["raw_pointers"][:10]:
            print(f"    foff {s['file_offset']:#x} VA {s['va']:#x} ({s['section']})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
