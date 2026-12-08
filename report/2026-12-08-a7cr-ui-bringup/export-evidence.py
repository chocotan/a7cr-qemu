#!/usr/bin/env python3
"""Export only reviewed UI images and a small content receipt, never firmware/logs."""
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
from PIL import Image

KIT = Path(__file__).resolve().parents[2]
RUN = KIT / 'runtime/analysis/menu-runs/ui-trace-20261209-011030'
OUT = KIT / 'validation/evidence/ui'
sys.path.insert(0, str(KIT / 'runtime/analysis/experimental'))
from bitmap_preview import bitmap_png


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    facts = json.loads((RUN / 'evidence.json').read_text())
    assert not facts['has_exception'] and not facts['osd_consumer_failed']
    assert facts['osd_latest_ack_sequence'] >= 1024
    assert facts['resource_lz_decoded'] and not facts['resource_lz_failed']
    assert 0x343 in facts['original_screen_ids'] and 0x346 in facts['original_screen_ids']
    assert 0x2ca in facts['original_screen_ids']
    assert facts['sound_qmp_readback']['source_matches'] and facts['sound_qmp_readback']['guard_zero']
    log = (RUN / 'console.log').read_text(errors='replace').replace('\r', '')
    for code in ('000001ac', '000001ab', '00000030'):
        assert re.search(r'INPUT_RECEIVED[^\n]+id=0x5503e0 size=32 src=0x5503e0[^\n]+words=' + code + ',00000000,00000001,00000000', log)
        assert re.search(r'INPUT_RECEIVED[^\n]+words=' + code + ',00000000,00000000,00000001', log)
    OUT.mkdir(parents=True, exist_ok=True)
    frames = {row['file']: row for row in json.loads((RUN / 'frames.json').read_text())}
    selected = {}
    for name, index in (('shooting', 16), ('menu', 22), ('menu-down', 27)):
        source = RUN / ('frame-%03d.png' % index)
        raw = source.with_suffix('.bin').read_bytes()
        assert len(raw) == 614400 and any(raw)
        image = Image.open(source).convert('RGBA')
        assert image.size == (640, 480)
        restored = bytearray()
        for pixel in image.getdata():
            assert all(channel % 17 == 0 for channel in pixel)
            word = sum((pixel[i] // 17) << (12 - i * 4) for i in range(4))
            restored.extend(struct.pack('<H', word))
        assert restored == raw and sha(raw) == frames[source.name]['sha256']
        rgba = OUT / (name + '-rgba.png')
        preview = OUT / (name + '.png')
        rgba.write_bytes(source.read_bytes())
        preview.write_bytes(bitmap_png(raw, black_background=True))
        assert rgba.read_bytes() == source.read_bytes()
        assert preview.read_bytes() == bitmap_png(raw, black_background=True)
        selected[name] = dict(frames[source.name], source=source.name,
                              rgba_png=rgba.name, rgba_png_sha256=sha(rgba.read_bytes()),
                              preview_png=preview.name, preview_png_sha256=sha(preview.read_bytes()))
    assert selected['menu']['sha256'] != selected['menu-down']['sha256']
    summary = {key: facts[key] for key in
               ('original_screen_ids', 'create_screen_enter', 'create_screen_return',
                'gpe_fill', 'gpe_copy', 'gpe_flush', 'resource_lz_decoded', 'resource_lz_failed',
                'osd_latest_ack_sequence', 'osd_consumer_failed', 'pin_metadata_connections',
                'pin_connection_faults', 'identity_readback_verified', 'has_exception')}
    summary.update(run=RUN.name, reviewed_original_ui=True, menu_navigation='DOWN highlight row 1 to row 2',
                   input_queue='0x5503e0', raw_png_roundtrip=True,
                   preview='original RGBA over black; no host UI drawing', images=selected,
                   imaging_verified=False)
    receipt = OUT / 'verified.json'
    receipt.write_text(json.dumps(summary, indent=2, ensure_ascii=False) + '\n')
    assert json.loads(receipt.read_text()) == summary
    print(json.dumps(summary, indent=2, ensure_ascii=False))


if __name__ == '__main__':
    main()
