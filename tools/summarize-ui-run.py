#!/usr/bin/env python3
"""Summarize native thread snapshots and UI progress without executing guest code."""
import argparse
from pathlib import Path
import re

MAP = re.compile(r'^([0-9a-f]{8,16})-([0-9a-f]{8,16})\s+\S+\s+(?:0x)?([0-9a-f]+)\s+(?:[0-9a-f]+:[0-9a-f]+\s+\d+\s+)?(\S+)', re.M)


def location(address, maps):
    for start, end, offset, name in maps:
        start, end, offset = (int(v, 16) for v in (start, end, offset))
        if start <= address < end:
            return '%s+%#x' % (name, address - start + offset)
    return hex(address)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path)
    args = parser.parse_args()
    assert location(0x1010, [('1000', '2000', '0', 'x.so')]) == 'x.so+0x10'
    text = (args.run / 'console.log').read_text(errors='replace').replace('\r', '')
    for tag in ('CREATE_SCREEN_ENTER', 'CREATE_SCREEN_RETURN', 'GPE_MIN COPY ',
                'A7CR_RESOURCE_LZ_OK', 'OSD_HEADLESS_ACK', 'A7CR_OSD_START_FAILED',
                'BB_UNHANDLED_VIRTUAL', 'AUDIO_NOT_MINE', '[Exception Syndrome]'):
        print('%-30s %d' % (tag, text.count(tag)))
    for block in re.split(r'(?=THREAD_INSPECT_TARGET sample=)', text)[1:]:
        end = block.find('THREAD_INSPECT DETACHED')
        if end < 0:
            print(block[:200], 'NO_DETACH_RECORD')
            continue
        block = block[:end]
        maps = MAP.findall(block)
        print('\n' + block.splitlines()[0])
        for line in block.splitlines():
            if 'THREAD_INSPECT REGS ' in line:
                print(line)
            elif 'THREAD_INSPECT FRAME ' in line:
                match = re.search(r'lr=(0x[0-9a-f]+)', line)
                if match:
                    print('  ' + location(int(match[1], 16), maps))
    print('\nRecent waits:')
    waits = [line for line in text.splitlines() if 'UI_TRACE RECV_WAIT' in line]
    for line in waits[-12:]:
        print(line[:210])


if __name__ == '__main__':
    main()
