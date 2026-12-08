"""Small host-side checks for the A7CR runtime. No firmware or QEMU is started."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import a7cr_import
import a7cr_qemu
import a7cr_session


def test_package_identity_is_pinned():
    assert a7cr_import.MODEL == 0x20030013
    assert a7cr_import.REGION == 0
    assert a7cr_import.VERSIONS == ('2.01',)


def test_session_uses_original_initrc_order_and_firmware_entry():
    commands = a7cr_session.setup_commands()
    assert commands[0].startswith('insmod /kmod/devno.ko')
    assert any('/kmod/dma330.ko phy_inst_area=0x4102E4000' in c for c in commands)
    assert any('/usr/kmod/dmm.ko DmmConfig=/setting/DmmCfg.bin' in c for c in commands)
    assert "bootin.elf 'target=qemu '" in a7cr_session.APP_COMMAND
    # Every loaded module comes from the original initrc and ships in the package.
    for path, _, _ in a7cr_session.MODULES:
        assert path in ('/kmod/devno.ko', '/kmod/dma330.ko') or path.startswith('/usr/kmod/')


def test_skipped_modules_record_a_reason():
    for path, (behaviour, needed) in a7cr_session.OMITTED.items():
        assert behaviour and needed, path


def test_cmdline_forwards_memrsv_but_not_mem_4g(tmp_path):
    kemco = tmp_path / 'kemco.txt'
    kemco.write_text('kemco\nmem=4G\ncfg.uart=1\ninitrd=0x408000000,0x1000000\n'
                     'memrsv=0x400000@0x402000000\n'
                     'memrsv=0xCEA00000@0x431600000:uc\n*\n')
    line = a7cr_qemu.build_cmdline(kemco, 4096)
    assert 'mem=4G' not in line
    assert 'cfg.uart=1' not in line
    assert 'initrd=0x408000000' not in line
    assert 'memrsv=0x400000@0x402000000' in line
    assert 'memrsv=0xCEA00000@0x431600000:uc' in line


def test_initrd_sits_above_the_guest_coherent_reservation():
    assert a7cr_qemu.INITRD_ADDR >= 0x4FE000000
    assert a7cr_qemu.INITRD_ADDR + 0x8000000 <= 0x400000000 + a7cr_qemu.DDR_BYTES
