#!/usr/bin/env python3
"""Read-only factory sound identity/boundaries; all outputs stay in task state."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

PROJECT = Path(__file__).resolve().parents[2]
STATE = PROJECT / 'runtime/analysis/audio-owner-check'
STATE.mkdir(exist_ok=True)
TMP = STATE / 'tmp'
TMP.mkdir(exist_ok=True)
os.environ['TMPDIR'] = str(TMP)
ROOT = PROJECT / 'runtime/analysis/menu-root'
EXPERIMENT = PROJECT / 'runtime/analysis/experimental'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def fnv(data):
    value = 0xcbf29ce484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001b3) & ((1 << 64) - 1)
    return f'{value:016x}'


source = (ROOT / 'cp/SysSound.bin').read_bytes()
assert len(source) == 67072
assert sha(source) == '62964bd70c85e55c083fdc848d53b0ec71da05c3eac69a5e4fe62312ed7fdfca'
assert (ROOT / 'usr/share/avsystemsound/SysSound.bin').read_bytes() == source
index_path = ROOT / 'usr/share/avsystemsound/beeplist.txt'
rows = []
for line in index_path.read_text().splitlines():
    if not line.startswith('BEEP_ID_'):
        continue
    fields = [field.strip() for field in line.split(',')]
    assert len(fields) == 12
    if fields[4] == 'N/A':
        continue
    size, offset = int(fields[4], 0), int(fields[5], 0)
    assert size > 0 and offset >= 0 and offset + size <= len(source)
    assert offset + size + 0x40 <= 0x20000
    data = source[offset:offset + size]
    standalone = ROOT / 'usr/share/avsystemsound' / fields[3]
    assert standalone.read_bytes() == data, str(standalone)
    rows.append({'name': fields[0], 'kind': int(fields[8], 16),
                 'offset': offset, 'size': size, 'fnv64': fnv(data), 'sha256': sha(data)})
assert max(row['offset'] + row['size'] for row in rows) == len(source)
backing = source + bytes(0x20000 - len(source))
assets = {}
for model in ('a7cr', 'a7c2', 'a7m4'):
    root = PROJECT.parent / (model + '-qemu/runtime/analysis/menu-root')
    for name in ('cp/SysSound.bin', 'usr/lib/libObj.so', 'usr/lib/appFw.so'):
        data = (root / name).read_bytes()
        assets[model + '/' + name] = {'bytes': len(data), 'sha256': sha(data)}
assert assets['a7cr/usr/lib/libObj.so'] == assets['a7c2/usr/lib/libObj.so']
proof = {'source': 'runtime/analysis/menu-root/cp/SysSound.bin',
         'source_bytes': len(source), 'source_sha256': sha(source), 'fnv64': fnv(source),
         'physical': '0x41d000000', 'audio_phys64': '0x81d000000',
         'cpu_offset': '0x1d000000', 'capacity': len(backing),
         'zero_tail_bytes': len(backing) - len(source), 'expected_backing_sha256': sha(backing),
         'backing_kind': 'host expected bytes only; guest RAM not observed',
         'index_sha256': sha(index_path.read_bytes()), 'indexed_slices': rows, 'assets': assets}
(STATE / 'source-proof.json').write_text(json.dumps(proof, indent=2) + '\n')
assert json.loads((STATE / 'source-proof.json').read_text()) == proof
backup = STATE / 'before'
for name in ('device-models/system-sound-owner.c', 'device-models/system-sound-owner.h',
             'device-models/audio-device.c', 'device-models/sound-table.c',
             'test-a7cr-audio.c', 'pin-adapter.c'):
    target = backup / name
    target.parent.mkdir(parents=True, exist_ok=True)
    if not target.exists():
        shutil.copy2(EXPERIMENT / name, target)
        assert target.read_bytes() == (EXPERIMENT / name).read_bytes()

with (STATE / 'appfw-sound-contract.txt').open('w') as output:
    for start, end in ((0x34ea96c, 0x34eab00), (0x34eb0b0, 0x34eb1ec),
                       (0x34ec4f0, 0x34ec694), (0x34ec694, 0x34ec70c)):
        subprocess.run(['aarch64-linux-gnu-objdump', '-d', f'--start-address={start:#x}',
                        f'--stop-address={end:#x}', str(ROOT / 'usr/lib/appFw.so')],
                       stdout=output, stderr=subprocess.STDOUT, check=True)
print(json.dumps({key: value for key, value in proof.items()
                  if key not in ('indexed_slices', 'assets')}, indent=2))
print(f'FACTORY_SOUND_SOURCE_PASS indexed_rows={len(rows)} unique_ranges={len({(r["offset"], r["size"]) for r in rows})}')
