#!/usr/bin/env bash
# Copy the pinned QEMU build assets from the A7M4 kit into this kit and verify
# every byte by SHA-256. Never writes outside this kit; never touches /tmp.
set -euo pipefail
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
kit="$(cd -- "$here/.." && pwd)"
src="$kit/../a7m4-qemu/source"
dst="$kit/source"
vendor_archive="/home/choco/Downloads/20261009sony7c2/sources/qemu-11.1.2.tar.xz"
vendor_sha="731b5681e4bb18be313231579b8efd0296c5b015fa36dc533874b639ba838016"

[[ -d "$src" ]] || { echo "missing source kit: $src" >&2; exit 2; }
[[ -d "$src/dtc" && -d "$src/licenses" ]] || { echo "source kit incomplete" >&2; exit 2; }
[[ -f "$vendor_archive" ]] || { echo "missing vendor archive: $vendor_archive" >&2; exit 2; }

mkdir -p "$dst/vendor"

# 1. Byte-for-byte copies (-a keeps mode and mtime; no --no-preserve to keep identity).
for item in qemu-sony-native.patch qemu-directory-sd.patch qemu-sony-usb.patch \
            manifest.json notice.html; do
  cp -a -- "$src/$item" "$dst/$item"
done
for item in dtc licenses; do
  [[ -e "$dst/$item" ]] && { echo "refusing to overwrite $dst/$item" >&2; exit 2; }
  cp -a -- "$src/$item" "$dst/$item"
done

# 2. Vendor archive, verified against the manifest-pinned identity.
cp -a -- "$vendor_archive" "$dst/vendor/qemu-11.1.2.tar.xz"

# 3. Verify: full relative-path inventory must match, then per-file SHA-256.
python3 - "$src" "$dst" <<'PY'
import hashlib, sys
from pathlib import Path
src, dst = map(Path, sys.argv[1:])
items = ['qemu-sony-native.patch', 'qemu-directory-sd.patch', 'qemu-sony-usb.patch',
         'dtc', 'licenses', 'manifest.json', 'notice.html']
def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
bad = 0
checked = 0
for item in items:
    s, d = src / item, dst / item
    if s.is_dir():
        sfiles = sorted(p.relative_to(s).as_posix() for p in s.rglob('*') if p.is_file())
        dfiles = sorted(p.relative_to(d).as_posix() for p in d.rglob('*') if p.is_file())
        if sfiles != dfiles:
            print(f'INVENTORY-DIFF {item}')
            bad += 1
            continue
        for name in sfiles:
            a, b = sha(s / name), sha(d / name)
            checked += 1
            if a != b:
                print(f'SHA-MISMATCH {item}/{name} {a} {b}')
                bad += 1
        print(f'OK dir  {item:24s} files={len(sfiles)}')
    else:
        a, b = sha(s), sha(d)
        checked += 1
        if a != b:
            print(f'SHA-MISMATCH {item} {a} {b}')
            bad += 1
        print(f'OK file {item:24s} sha256={a} bytes={s.stat().st_size}')
print(f'CHECKED {checked} files, mismatches {bad}')
raise SystemExit(1 if bad else 0)
PY

got="$(sha256sum "$dst/vendor/qemu-11.1.2.tar.xz" | cut -d' ' -f1)"
[[ "$got" == "$vendor_sha" ]] || { echo "vendor archive SHA mismatch: $got" >&2; exit 1; }
printf 'OK vendor %s sha256=%s bytes=%s\n' qemu-11.1.2.tar.xz "$got" \
  "$(stat -c %s "$dst/vendor/qemu-11.1.2.tar.xz")"
