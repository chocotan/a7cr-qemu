#!/usr/bin/env python3
"""Fetch (or record) the official Sony OSS packages for ILCE-7CR Ver.2.01.

Default: download every package listed on the Sony page into source/upstream/,
skipping files that already match a recorded size, and write SHA256SUMS plus
source/sony-oss-20251111.json. `--record` only re-reads what is on disk, so a
partial download can be registered honestly.

The source page is https://oss.sony.net/Products/Linux/DI/ILCE-7CR_Ver201.html;
the files live under the dated prodgpl.blob.core.windows.net prefix below.
"""
import argparse
import hashlib
import json
import shutil
import sys
import time
import urllib.request
from pathlib import Path

sys.dont_write_bytecode = True
KIT = Path(__file__).resolve().parent.parent
UPSTREAM = KIT / 'source/upstream'
BASE = ('https://prodgpl.blob.core.windows.net/download/'
        'DI/20251111_ILCE-7CR_Ver.2.01/')
PAGE = 'https://oss.sony.net/Products/Linux/DI/ILCE-7CR_Ver201.html'

PACKAGES = [
    'elpspacc.tar.gz', 'gst-plugins-base-1.18.6.tar.xz', 'gstreamer-1.18.6.tar.xz',
    'GStreamer-gst-plugins-bad-1.18.6.tar.gz', 'libimobiledevice.tar.gz',
    'libplist.tar.gz', 'libusbmuxd.tar.gz', 'linux-kernel.tar.gz', 'qrencode.tar.gz',
    'RTMP-Dump-v2.4.tar.gz', 'SRT.tar.gz', 'usbmuxd.tar.gz',
    'sony-target-dev-busybox-1.26.2-14000003.src.rpm',
    'sony-target-dev-busybox-1.34.1-14000103.src.rpm',
    'sony-target-dev-coreutils-6.9-14000002.src.rpm',
    'sony-target-dev-coreutils-6.9-14000101.src.rpm',
    'sony-target-dev-dhcp-4.4.1-14000102.src.rpm',
    'sony-target-dev-dhcpcd-8.1.6-14000101.src.rpm',
    'sony-target-dev-dosfstools-2.11-14000002.src.rpm',
    'sony-target-dev-dosfstools-2.11-14000101.src.rpm',
    'sony-target-dev-e2fsprogs-1.43.4-14000003.src.rpm',
    'sony-target-dev-e2fsprogs-1.43.4-14000103.src.rpm',
    'sony-target-dev-gawk-3.1.5-14000002.src.rpm',
    'sony-target-dev-gcc-gplv3-libs-6.4.0-14000001.src.rpm',
    'sony-target-dev-gcc-gplv3-libs-6.4.0-14000101.src.rpm',
    'sony-target-dev-glib-2.64.6-14000102.src.rpm',
    'sony-target-dev-glibc-2.25-14000006.src.rpm',
    'sony-target-dev-glibc-2.25-14000106.src.rpm',
    'sony-target-dev-hostname-3.18-14000002.src.rpm',
    'sony-target-dev-hostname-3.18-14000101.src.rpm',
    'sony-target-dev-iperf-2.0.5-14000101.src.rpm',
    'sony-target-dev-iptables-1.6.1-14000101.src.rpm',
    'sony-target-dev-libnl-3.2.25-14000101.src.rpm',
    'sony-target-dev-libusb-1.0.21-14000101.src.rpm',
    'sony-target-dev-libusb-compat-0.1.5-14000101.src.rpm',
    'sony-target-dev-pam-1.3.0-14000103.src.rpm',
    'sony-target-dev-procps-ng-3.3.12-14000003.src.rpm',
    'sony-target-dev-procps-ng-3.3.12-14000102.src.rpm',
    'sony-target-dev-soundtouch-2.1.2-14000103.src.rpm',
    'sony-target-dev-util-linux-2.29.2-14000004.src.rpm',
    'sony-target-dev-util-linux-2.29.2-14000104.src.rpm',
]


def sha256(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def remote_size(url):
    request = urllib.request.Request(url, method='HEAD')
    with urllib.request.urlopen(request, timeout=60) as reply:
        return reply.status, int(reply.headers.get('Content-Length', -1))


def fetch(name, timeout=600):
    url = BASE + name
    target = UPSTREAM / name
    status, size = remote_size(url)
    if target.is_file() and size > 0 and target.stat().st_size == size:
        return {'name': name, 'url': url, 'status': 'cached', 'bytes': size}
    with urllib.request.urlopen(url, timeout=timeout) as reply, \
            target.open('wb') as output:
        shutil.copyfileobj(reply, output, 1 << 20)
    actual = target.stat().st_size
    if size >= 0 and actual != size:
        raise SystemExit('%s: size %d != Content-Length %d' % (name, actual, size))
    return {'name': name, 'url': url, 'status': 'downloaded', 'bytes': actual}


def record(rows):
    lines, total = [], 0
    for row in rows:
        path = UPSTREAM / row['name']
        if not path.is_file():
            continue
        row['bytes'] = path.stat().st_size
        row['sha256'] = sha256(path)
        lines.append('%s  %s' % (row['sha256'], row['name']))
        total += row['bytes']
    (UPSTREAM / 'SHA256SUMS').write_text('\n'.join(lines) + '\n')
    manifest = {
        'model': 'ILCE-7CR', 'version': '2.01', 'page': PAGE, 'base': BASE,
        'recorded': time.strftime('%Y-%m-%dT%H:%M:%S%z'),
        'listed': len(PACKAGES), 'present': len(lines), 'bytes': total,
        'files': rows,
        'missing': [r['name'] for r in rows if not (UPSTREAM / r['name']).is_file()],
    }
    (KIT / 'source/sony-oss-20251111.json').write_text(
        json.dumps(manifest, indent=2) + '\n')
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', action='store_true',
                        help='only hash what is on disk and write the manifest')
    parser.add_argument('--only', action='append', default=[],
                        help='restrict to these package names')
    args = parser.parse_args()
    UPSTREAM.mkdir(parents=True, exist_ok=True)
    wanted = args.only or PACKAGES
    rows = [{'name': name, 'url': BASE + name} for name in wanted]
    if not args.record:
        for row in rows:
            try:
                row.update(fetch(row['name']))
                print('OK   %-64s %d' % (row['name'], row['bytes']), flush=True)
            except Exception as error:
                row.update({'status': 'failed', 'error': str(error)})
                print('FAIL %-64s %s' % (row['name'], error), flush=True)
    manifest = record(rows)
    print('RECORDED %d/%d files, %d bytes; missing: %s'
          % (manifest['present'], manifest['listed'], manifest['bytes'],
             ', '.join(manifest['missing']) or 'none'))


if __name__ == '__main__':
    main()
