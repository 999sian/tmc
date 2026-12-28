#!/usr/bin/env python3
"""Run the name entry keys of right-to-left translations on a made-up font and keyboard."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent


def main():
    with tempfile.TemporaryDirectory() as temp:
        exe = Path(temp) / ('rtl_name.exe' if os.name == 'nt' else 'rtl_name')
        subprocess.run([
            *shlex.split(os.environ.get('CC', 'cc')), '-std=gnu11', '-O1', '-w', '-funsigned-char', '-fno-strict-aliasing',
            '-DPC_PORT', '-DNON_MATCHING', '-DMULTI_REGION', '-DUSA', '-DENGLISH', '-DREVISION=0',
            '-DUSE_HDMA', '-DMODE1_GBA_WIDTH=384',
            '-include', 'region.h', '-I.', '-Iinclude', '-Iport', '-Iport/ppu/include',
            '-ffunction-sections', '-fdata-sections',
            'tools/tests/rtl_name.c', 'src/text.c', 'port/port_rtl_name.c', 'port/port_rtl_text.c',
            'port/port_rtl_outline.c', 'port/port_text_layer.c', 'port/port_text_layer_frame.c', 'port/port_text_pictures.c',
            'port/port_text_render.c', 'port/port_hdma.c', 'port/ppu/src/mode1.c', 'port/ppu/src/virtuappu.c',
            '-Wl,--gc-sections', '-lm', '-o', str(exe),
        ], cwd=ROOT, check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
