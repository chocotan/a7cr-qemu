#!/usr/bin/env python3
"""Read-only probe of an official Sony BODYDATA package.

Prints the FDAT identity, the file-system headers and the top-level members of
the firmware tar payload so the import profile can be pinned to measured facts.
The source package is opened read-only; the decrypted image is cached inside
this package's runtime directory.
"""
import argparse
import hashlib
import shutil
import sys
import tarfile
from pathlib import Path

sys.dont_write_bytecode = True
KIT = Path(__file__).resolve().parent.parent          # final/a7cr-qemu
ANALYSIS = KIT / 'runtime/analysis'
CACHE = KIT / 'runtime/bodydata-cache'
sys.path.insert(0, str(ANALYSIS / 'vendor/fwtool-sdk'))
sys.path.insert(0, str(ANALYSIS / 'vendor/host-python'))
sys.path.insert(0, str(ANALYSIS / 'vendor/fwtool'))


def sha256_file(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def decrypt(package, digest):
    from fwtool.sony import dat as datmod, fdat as fdatmod
    CACHE.mkdir(parents=True, exist_ok=True)
    plain = CACHE / 'firmware.fdat'
    stamp = CACHE / 'firmware.fdat.sha256'
    if plain.is_file() and stamp.is_file() and stamp.read_text().strip() == digest:
        return plain, None
    with package.open('rb') as source:
        if not datmod.isDat(source):
            raise SystemExit('not a Sony BODYDATA DAT container: %s' % package)
        container = datmod.readDat(source)
        crypter, decrypted = fdatmod.decryptFdat(container.firmwareData)
        with plain.open('wb') as output:
            shutil.copyfileobj(decrypted, output, 1 << 20)
    stamp.write_text(digest + '\n')
    return plain, crypter


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bodydata', type=Path,
                        default=KIT / 'BODYDATA.DATA')
    parser.add_argument('--members', type=int, default=40)
    parser.add_argument('--paths', nargs='*', default=[],
                        help='extra tar members whose sizes should be reported')
    args = parser.parse_args()

    from fwtool.sony import fdat as fdatmod
    package = args.bodydata.resolve()
    digest = sha256_file(package)
    print('PACKAGE %s bytes=%d sha256=%s'
          % (package, package.stat().st_size, digest))
    plain, crypter = decrypt(package, digest)
    stream = plain.open('rb')
    info = fdatmod.readFdat(stream)
    print('IDENTITY model=%#x region=%d version=%s isAccessory=%s crypter=%s'
          % (info.model, info.region, info.version, info.isAccessory, crypter))
    print('FS offset=%#x size=%#x' % (info.fs.offset, info.fs.size))
    print('FIRMWARE offset=%#x size=%#x' % (info.firmware.offset, info.firmware.size))
    if info.firmware is None:
        raise SystemExit('no firmware payload')
    info.firmware.seek(0)
    top = []
    partitions = []
    with tarfile.open(fileobj=info.firmware, mode='r:') as archive:
        for entry in archive:
            name = entry.name.lstrip('./')
            if not name:
                continue
            depth = name.rstrip('/').count('/')
            if depth == 0:
                top.append((name, entry.size, 'd' if entry.isdir() else 'f'))
            elif name.startswith('0700_part_image/dev/') and depth == 2:
                partitions.append((name.split('/')[-1], entry.size))
    for name, size, kind in sorted(top):
        print('TOP %-4s %-64s %d' % (kind, name, size))
    for name, size in sorted(partitions):
        print('PART %-32s %d' % (name, size))
    if args.paths:
        info.firmware.seek(0)
        wanted = set(args.paths)
        with tarfile.open(fileobj=info.firmware, mode='r:') as archive:
            for entry in archive:
                name = entry.name.lstrip('./')
                if name in wanted:
                    print('MEMBER %-72s %d' % (name, entry.size))
    stream.close()


if __name__ == '__main__':
    main()
