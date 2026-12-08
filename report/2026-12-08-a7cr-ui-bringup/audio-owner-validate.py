#!/usr/bin/env python3
"""Two local validation threads; no VM, device access, or firmware writes."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import subprocess
import time

PROJECT = Path(__file__).resolve().parents[2]
STATE = PROJECT / 'runtime/analysis/audio-owner-check'
EXPERIMENT = PROJECT / 'runtime/analysis/experimental'
ROOT = PROJECT / 'runtime/analysis/menu-root'
TMP = STATE / 'tmp'
TMP.mkdir(parents=True, exist_ok=True)
os.environ['TMPDIR'] = str(TMP)
os.environ['ASAN_OPTIONS'] = 'detect_leaks=1:abort_on_error=1'
os.environ['UBSAN_OPTIONS'] = 'halt_on_error=1:print_stacktrace=1'
RUN = STATE / ('check-' + str(time.time_ns()))
RUN.mkdir(exist_ok=False)
proof = json.loads((STATE / 'source-proof.json').read_text())
source = ROOT / 'cp/SysSound.bin'
index = ROOT / 'usr/share/avsystemsound/beeplist.txt'
sources = [EXPERIMENT / 'test-a7cr-audio.c', *[EXPERIMENT / 'device-models' / name for name in
           ('audio-device.c', 'audio-capabilities.c', 'sound-table.c', 'system-sound-owner.c')],
           EXPERIMENT / 'dmm-service.c']


def validate(sanitized):
    name = 'sanitized' if sanitized else 'native'
    output = RUN / name
    output.mkdir(exist_ok=False)
    records = []

    def run(arguments):
        command = [str(item) for item in arguments]
        with (output / f'{len(records):02d}.log').open('wb') as log:
            result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT)
        records.append({'command': command, 'returncode': result.returncode})
        (output / 'commands.json').write_text(json.dumps(records, indent=2) + '\n')
        assert result.returncode == 0, f'{name}: {command}'

    executable = output / 'audio-model-selftest'
    extra = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-g'] if sanitized else []
    run(['cc', '-Wall', '-Wextra', '-Werror', '-pthread', '-DFULL_AUDIO_TEST',
         '-DSYSTEM_SOUND_OWNER_TEST', *extra, *sources, '-o', executable])
    memory = output / 'host-backing.bin'
    run([executable, source, index, memory])
    raw = memory.read_bytes()
    assert len(raw) == proof['capacity'] and raw[:proof['source_bytes']] == source.read_bytes()
    assert not any(raw[proof['source_bytes']:])
    assert hashlib.sha256(raw).hexdigest() == proof['expected_backing_sha256']
    if not sanitized:
        # The existing trace runner invokes exactly the two-argument test form.
        run([executable, source])
        run(['cc', '-Wall', '-Wextra', '-Werror', '-pthread', '-c',
             EXPERIMENT / 'pin-adapter.c', '-o', output / 'pin-adapter.o'])
        cross = ['clang', '--target=aarch64-linux-gnu', '-std=gnu11', '-fuse-ld=lld',
                 '-nostdlib', '-O2', '-mno-outline-atomics', '-Wall', '-Wextra', '-Werror',
                 '-isystem', '/usr/aarch64-linux-gnu/include']
        run([*cross, EXPERIMENT / 'device-models/system-sound-owner.c',
             ROOT / 'lib/libc-2.25.so', ROOT / 'lib/ld-2.25.so',
             '-Wl,--dynamic-linker=/lib/ld-linux-aarch64.so.1', '-o', output / 'system-sound-owner'])
        run([*cross, '-shared', '-fPIC', '-DSYSTEM_SOUND_OWNER_LIBRARY', *sources[1:],
             ROOT / 'lib/libc-2.25.so', ROOT / 'lib/libpthread-2.25.so', ROOT / 'lib/ld-2.25.so',
             '-o', output / 'audio-model.so'])
        run(['clang', '--target=aarch64-linux-gnu', '-std=gnu11', '-O2', '-Wall', '-Wextra',
             '-Werror', '-isystem', '/usr/aarch64-linux-gnu/include', '-c',
             EXPERIMENT / 'pin-adapter.c', '-o', output / 'pin-adapter-aarch64.o'])
    result = {'group': name, 'passed': True, 'commands': len(records),
              'host_backing_sha256': hashlib.sha256(raw).hexdigest(),
              'guest_ram_observed': False, 'vm_executed': False}
    (output / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    return result


with ThreadPoolExecutor(max_workers=2) as workers:
    futures = [workers.submit(validate, value) for value in (False, True)]
    results = [future.result() for future in futures]
assert len(results) == 2 and all(row['passed'] for row in results)
print(json.dumps({'validation_groups': 2, 'worker_threads': 2, 'receipt_directory': str(RUN), 'results': results}, indent=2))
