#!/usr/bin/env python3
"""Extract selected FDAT members of the A7CR package into runtime/work for inspection.

The decrypted image is taken from runtime/bodydata-cache (created by
inspect-package.py). Nothing here writes to the source package.
"""
import argparse
import shutil
import sys
import tarfile
from pathlib import Path

sys.dont_write_bytecode = True
KIT = Path(__file__).resolve().parent.parent
ANALYSIS = KIT / 'runtime/analysis'
WORK = KIT / 'runtime/work'
sys.path.insert(0, str(ANALYSIS / 'vendor/fwtool-sdk'))
sys.path.insert(0, str(ANALYSIS / 'vendor/host-python'))

DEFAULT = ['0700_part_image/dev/nflasha3', '0700_part_image/dev/nflasha7',
           '0700_part_image/dev/nflasha8', '0700_part_image/dev/nflasha15',
           '0110_backup/SYSIPSX-DSLR/SP/CX89801_ALLLANG.bin',
           '0300_partconf/partinf.conf', '0100_config/mount.conf']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--member', action='append', default=[])
    parser.add_argument('--out', type=Path, default=WORK / 'fw')
    args = parser.parse_args()
    members = args.member or DEFAULT
    from fwtool.sony import fdat as fdatmod
    image = KIT / 'runtime/bodydata-cache/firmware.fdat'
    if not image.is_file():
        raise SystemExit('run tools/inspect-package.py first')
    stream = image.open('rb')
    info = fdatmod.readFdat(stream)
    info.firmware.seek(0)
    wanted = set(members)
    found = set()
    args.out.mkdir(parents=True, exist_ok=True)
    with tarfile.open(fileobj=info.firmware, mode='r:') as archive:
        for entry in archive:
            name = entry.name.lstrip('./')
            if name not in wanted:
                continue
            target = args.out / name
            target.parent.mkdir(parents=True, exist_ok=True)
            if entry.issym():
                link = entry.linkname
                if Path(link).is_absolute():
                    raise SystemExit('unsafe absolute symlink: ' + name)
                if target.exists() or target.is_symlink():
                    target.unlink()
                target.symlink_to(link)
            elif entry.isreg():
                with archive.extractfile(entry) as source, target.open('wb') as output:
                    shutil.copyfileobj(source, output, 1 << 20)
            else:
                continue
            found.add(name)
    missing = wanted - found
    if missing:
        raise SystemExit('missing members: ' + ', '.join(sorted(missing)))
    for name in sorted(found):
        print('EXTRACTED %-72s %d' % (name, (args.out / name).stat().st_size))
    stream.close()


if __name__ == '__main__':
    main()
