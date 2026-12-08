#!/usr/bin/env python3
"""Locate A7CR appFw.so key offsets with the A7M4-verified method.

Read-only. Opens both appFw.so with 'rb' and never writes into them.
No A7CR address is hard-coded: every A7CR value below is derived from the
instruction pattern / relocation table / string bytes, and the A7M4 side is
recomputed with the same code so the method itself is checked.

Steps
  1. identity: size + sha256 of both appFw.so and both im.elf
  2. named dynsym exports (the readelf -sW equivalent)
  3. create_screen prologue: the A7M4 constant pattern, matched with the
     Rd/Rn fields masked out, because A7CR allocates different registers for
     the same code shape. Function start = nearest preceding
     `stp x29, x30, [sp, #imm]!`.
  4. dispatch slot: .rela.dyn R_AARCH64_RELATIVE whose addend == create_screen.
     The slot VA is r_offset; slot 0 of the table gives the table base.
  5. "AppConfig" byte occurrences and the VA they map to.
  6. similarity: does one constant VA delta map A7M4 to A7CR? Measured both by
     the deltas of the anchors that were located independently, and by the
     fraction of 4 KiB-aligned .text blocks that are byte-identical at the same
     offset inside .text.

Usage:
  TMPDIR=<project dir> python3 a7cr_appfw_offsets.py [--json OUT]
"""

import argparse
import hashlib
import json
import struct
import sys

from elftools.elf.elffile import ELFFile

ROOT = "/home/choco/Downloads/20261009sony7c2/final"
A7CR = f"{ROOT}/a7cr-qemu/runtime/analysis/menu-root/usr/lib/appFw.so"
A7M4 = f"{ROOT}/a7m4-qemu/runtime/analysis/menu-root/usr/lib/appFw.so"
A7CR_IM = f"{ROOT}/a7cr-qemu/runtime/analysis/menu-root/usr/bin/im.elf"
A7M4_IM = f"{ROOT}/a7m4-qemu/runtime/analysis/menu-root/usr/bin/im.elf"

# A7M4 values already published in the A7M4 bring-up report; used only as the
# reference side of the method, never as an input for A7CR.
A7M4_KNOWN = {
    "application_system_init": 0x183DBC0,
    "entry_thread": 0x183DFE8,
    "create_screen": 0x186A51C,
    "dispatch_slot": 0x584E0A8,
    "dispatch_base": 0x584E098,
}

R_AARCH64_RELATIVE = 1027

# create_screen prologue instruction words from A7M4 (Rd/Rn masked later).
SIG = {
    "mov_x_5e08": 0xD28BC108,        # movz xN, #0x5e08
    "add_18c_lsl12": 0x91463321,     # add xN, xM, #0x18c, lsl #12
    "add_e48": 0x91392021,           # add xN, xM, #0xe48
    "mov_x_fa40": 0xD29F4802,        # movz xN, #0xfa40
}
REG_FIELDS = 0x3FF                   # Rd[4:0] + Rn[9:5]
STP_FP_LR_PRE = 0xA9807BFD           # stp x29, x30, [sp, #imm]!  (imm7 masked out)
STP_FP_LR_PRE_MASK = 0xFFC07FFF


def rd(path):
    with open(path, "rb") as fh:
        return fh.read()


def load_elf(path):
    with open(path, "rb") as fh:
        elf = ELFFile(fh)
        segs = [(s["p_offset"], s["p_vaddr"], s["p_filesz"], s["p_memsz"])
                for s in elf.iter_segments() if s["p_type"] == "PT_LOAD"]
        secs = {s.name: (s["sh_addr"], s["sh_offset"], s["sh_size"])
                for s in elf.iter_sections()}
        exports = [(sym.name, sym["st_value"], sym["st_size"])
                   for sym in elf.get_section_by_name(".dynsym").iter_symbols()
                   if sym.name and sym["st_shndx"] != "SHN_UNDEF"
                   and sym["st_info"]["type"] not in ("STT_SECTION", "STT_FILE")]
        return segs, secs, exports


def va_to_foff(segs, va):
    for poff, vaddr, filesz, _ in segs:
        if vaddr <= va < vaddr + filesz:
            return poff + (va - vaddr)
    return None


def foff_to_va(segs, foff):
    for poff, vaddr, filesz, _ in segs:
        if poff <= foff < poff + filesz:
            return vaddr + (foff - poff)
    return None


def sec_of(secs, va):
    for name, (addr, _off, size) in secs.items():
        if size and addr <= va < addr + size:
            return name
    return None


def words(data):
    """Yield (file_offset, instruction_word) for every 4-byte aligned slot."""
    for off in range(0, len(data) - 3, 4):
        yield off, struct.unpack_from("<I", data, off)[0]


def sig_hits(data):
    """Offsets of each signature word family, register fields ignored."""
    fam = {name: word & ~REG_FIELDS for name, word in SIG.items()}
    hits = {name: [] for name in SIG}
    for off, w in words(data):
        m = w & ~REG_FIELDS
        for name, want in fam.items():
            if m == want:
                hits[name].append(off)
    return hits


def find_create_screen(data, segs):
    """Return candidate function starts whose four prologue constants cluster."""
    hits = sig_hits(data)
    anchors = hits["add_18c_lsl12"]
    cands = []
    for a in anchors:
        near = {name: [p for p in hits[name] if abs(p - a) <= 0x30] for name in hits}
        if not all(near.values()):
            continue
        lo = min(min(v) for v in near.values())
        start = None
        for off in range(lo, lo - 0x40, -4):
            if off < 0:
                break
            w = struct.unpack_from("<I", data, off)[0]
            if (w & STP_FP_LR_PRE_MASK) == STP_FP_LR_PRE:
                start = off
                break
        cands.append({
            "anchor_foff": a,
            "start_foff": start,
            "anchor_va": foff_to_va(segs, a),
            "start_va": foff_to_va(segs, start) if start is not None else None,
            "window": {name: [foff_to_va(segs, p) for p in v] for name, v in near.items()},
        })
    return cands


def rela_hits(path, target_va):
    """R_AARCH64_RELATIVE entries whose addend is target_va."""
    out = []
    with open(path, "rb") as fh:
        elf = ELFFile(fh)
        segs = [(s["p_offset"], s["p_vaddr"], s["p_filesz"], s["p_memsz"])
                for s in elf.iter_segments() if s["p_type"] == "PT_LOAD"]
        secs = {s.name: (s["sh_addr"], s["sh_offset"], s["sh_size"])
                for s in elf.iter_sections()}
        rela_off = secs[".rela.dyn"][1]
        for i, r in enumerate(elf.get_section_by_name(".rela.dyn").iter_relocations()):
            if r["r_info_type"] != R_AARCH64_RELATIVE or r["r_addend"] != target_va:
                continue
            out.append({
                "rela_index": i,
                "rela_entry_foff": rela_off + i * 24,
                "r_offset": r["r_offset"],
                "slot_foff": va_to_foff(segs, r["r_offset"]),
                "slot_section": sec_of(secs, r["r_offset"]),
                "addend": r["r_addend"],
            })
    return out


def appconfig(data, segs):
    out, pos, needle = [], 0, b"AppConfig"
    while True:
        pos = data.find(needle, pos)
        if pos < 0:
            return out
        end = data.find(b"\x00", pos)
        out.append({
            "file_offset": pos,
            "va": foff_to_va(segs, pos),
            "string": data[pos:end].decode("latin1"),
        })
        pos += 1


def text_similarity(a_secs, a_data, b_secs, b_data, block=0x1000):
    """Fraction of equal-size .text blocks that are byte-identical at the same
    offset inside .text on both builds."""
    a_va, a_off, a_size = a_secs[".text"]
    b_va, b_off, b_size = b_secs[".text"]
    n = min(a_size, b_size) // block
    same = 0
    for i in range(n):
        if a_data[a_off + i * block:a_off + (i + 1) * block] == \
           b_data[b_off + i * block:b_off + (i + 1) * block]:
            same += 1
    return {"block": block, "blocks_compared": n, "blocks_identical": same,
            "ratio": round(same / n, 4) if n else None}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--json", metavar="OUT", help="also write the JSON summary here")
    args = ap.parse_args(argv)

    res = {"tool": "a7cr_appfw_offsets.py", "files": {}}

    a7cr_data = rd(A7CR)
    a7m4_data = rd(A7M4)
    a7cr_segs, a7cr_secs, a7cr_exports = load_elf(A7CR)
    a7m4_segs, a7m4_secs, a7m4_exports = load_elf(A7M4)

    for tag, path, data in (("a7cr_appfw", A7CR, a7cr_data),
                            ("a7m4_appfw", A7M4, a7m4_data),
                            ("a7cr_im", A7CR_IM, rd(A7CR_IM)),
                            ("a7m4_im", A7M4_IM, rd(A7M4_IM))):
        res["files"][tag] = {
            "path": path,
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        }
        f = res["files"][tag]
        print(f"{tag:11s} size={f['size']:>10d} sha256={f['sha256']}")

    print("\n== named dynsym exports ==")
    for tag, exports in (("A7CR", a7cr_exports), ("A7M4", a7m4_exports)):
        print(f"{tag}: {len(exports)} defined named entries")
        for name, va, size in exports:
            print(f"   {va:#x} size={size:4d} {name}")
        res["files"][tag.lower() + "_appfw"]["named_exports"] = [
            {"name": n, "va": v, "size": s} for n, v, s in exports]

    print("\n== create_screen prologue pattern ==")
    create = {}
    for tag, data, segs in (("A7M4", a7m4_data, a7m4_segs),
                            ("A7CR", a7cr_data, a7cr_segs)):
        cands = find_create_screen(data, segs)
        print(f"{tag}: {len(cands)} candidate(s)")
        for c in cands:
            print(f"   anchor VA {c['anchor_va']:#x}  start VA "
                  f"{c['start_va'] if c['start_va'] is None else hex(c['start_va'])}"
                  f"  (foff {c['start_foff'] if c['start_foff'] is None else hex(c['start_foff'])})")
            for name, vas in c["window"].items():
                print(f"      {name:14s} exact word {SIG[name]:#010x} at "
                      f"{[hex(v) for v in vas]}")
        create[tag] = cands
        res["files"][tag.lower() + "_appfw"]["create_screen_candidates"] = cands

    print("\n== dispatch slot from .rela.dyn ==")
    for tag, path, target in (("A7M4", A7M4, A7M4_KNOWN["create_screen"]),
                              ("A7CR", A7CR, create["A7CR"][0]["start_va"])):
        hits = rela_hits(path, target)
        print(f"{tag}: addend=={target:#x} -> {len(hits)} R_AARCH64_RELATIVE entries")
        for h in hits:
            print(f"   rela[{h['rela_index']}] entry foff {h['rela_entry_foff']:#x} "
                  f"r_offset={h['r_offset']:#x} ({h['slot_section']}) "
                  f"slot foff {h['slot_foff']:#x}")
        res["files"][tag.lower() + "_appfw"]["dispatch_hits"] = hits

    print("\n== AppConfig string ==")
    for tag, data, segs in (("A7M4", a7m4_data, a7m4_segs),
                            ("A7CR", a7cr_data, a7cr_segs)):
        hits = appconfig(data, segs)
        print(f"{tag}: {len(hits)} occurrence(s)")
        for h in hits:
            print(f"   foff {h['file_offset']:#x} VA {h['va']:#x} {h['string']!r}")
        res["files"][tag.lower() + "_appfw"]["appconfig"] = hits

    print("\n== similarity ==")
    sim = text_similarity(a7m4_secs, a7m4_data, a7cr_secs, a7cr_data)
    print(f".text 4KiB blocks identical at same .text offset: "
          f"{sim['blocks_identical']}/{sim['blocks_compared']} = {sim['ratio']}")
    res["similarity"] = sim

    print("\ndeltas (A7CR - A7M4) for the anchors located independently:")
    pairs = [
        ("application_system_init", A7M4_KNOWN["application_system_init"],
         a7cr_exports[0][1] if a7cr_exports else None),
        ("create_screen", A7M4_KNOWN["create_screen"], create["A7CR"][0]["start_va"]),
    ]
    for name, m4va, crva in pairs:
        d = (crva - m4va) if crva is not None else None
        print(f"   {name:24s} A7M4 {m4va:#x}  A7CR {crva if crva is None else hex(crva)}"
              f"  delta {d if d is None else hex(d)}")
        res.setdefault("deltas", {})[name] = {"a7m4": m4va, "a7cr": crva, "delta": d}
    deltas = {v["delta"] for v in res["deltas"].values() if v["delta"] is not None}
    res["constant_delta_holds"] = len(deltas) <= 1
    print(f"   constant delta holds: {res['constant_delta_holds']}")

    if args.json:
        with open(args.json, "w") as fh:
            json.dump(res, fh, indent=1, default=str)
        print(f"\nwrote {args.json}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
