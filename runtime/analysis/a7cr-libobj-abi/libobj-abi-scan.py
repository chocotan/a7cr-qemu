#!/usr/bin/env python3
"""Read-only locator for libObj.so GRM/LZ77 ABI offsets.

Only reads the ELF given on the command line; writes nothing.
Reports: sha256, dynamic symbol table, .data.rel.ro slot -> target map,
incoming relocation references for a list of addresses, and the
`adrp x19 / ldr x0,[x19,#imm] / ldr x0,[x0]` manager-getter pattern.

Usage: libobj-abi-scan.py <libObj.so> [addr ...]
"""
import hashlib
import json
import sys

from elftools.elf.elffile import ELFFile


def main(path, addrs):
    f = open(path, "rb")
    h = hashlib.sha256()
    for chunk in iter(lambda: f.read(1 << 20), b""):
        h.update(chunk)
    elf = ELFFile(f)

    dynsym = elf.get_section_by_name(".dynsym")
    syms = {}
    for s in dynsym.iter_symbols():
        if s.name and s["st_value"]:
            syms.setdefault(s.name, s["st_value"])

    rela = elf.get_section_by_name(".rela.dyn")
    rel = [(r["r_offset"], r["r_addend"]) for r in rela.iter_relocations()]
    relmap = dict(rel)
    incoming = {}
    for off, add in rel:
        incoming.setdefault(add, []).append(off)

    text = elf.get_section_by_name(".text")
    tbase, tdata = text["sh_addr"], text.data()

    def in_text(a):
        return tbase <= a < tbase + len(tdata)

    # manager getter: adrp x19,page ; ldr x0,[x19,#imm] ; ldr x0,[x0]
    getters = []
    for i in range(0, len(tdata) - 12, 4):
        w0, w1, w2 = (int.from_bytes(tdata[i + 4 * k:i + 4 * k + 4], "little") for k in range(3))
        if (w0 & 0x9F00001F) != 0x90000013:
            continue
        if (w1 & 0xFFC00000) != 0xF9400000 or (w1 & 0x1F) != 0:
            continue
        if w2 != 0xF9400000:
            continue
        d = (((w0 >> 5) & 0x7FFFF) << 2) | ((w0 >> 29) & 3)
        if d & (1 << 20):
            d -= 1 << 21
        page = ((tbase + i) & ~0xFFF) + (d << 12)
        got = page + (((w1 >> 10) & 0xFFF) << 3)
        getters.append({"getter": "0x%x" % (tbase + i), "got": "0x%x" % got,
                        "global": "0x%x" % relmap.get(got, 0) if got in relmap else None})

    out = {
        "file": path,
        "sha256": h.hexdigest(),
        "size": f.seek(0, 2),
        "grm_exports": {k: "0x%x" % v for k, v in sorted(syms.items()) if k.startswith("GRM_")},
        "other_exports": {k: "0x%x" % v for k, v in sorted(syms.items())
                          if k.startswith(("grm_", "BMP_"))},
        "manager_getters": getters,
        "incoming": {},
        "relmap_selected": {},
    }
    for a in addrs:
        out["incoming"]["0x%x" % a] = ["0x%x" % o for o in sorted(incoming.get(a, []))]
    f.close()
    print(json.dumps(out, indent=2, sort_keys=True))


if __name__ == "__main__":
    main(sys.argv[1], [int(x, 0) for x in sys.argv[2:]])
