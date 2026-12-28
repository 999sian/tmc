#!/usr/bin/env python3
"""Run the production text reader and right-to-left layout on a made-up font."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent


def main():
    with tempfile.TemporaryDirectory() as temp:
        exe = Path(temp) / ('rtl_text.exe' if os.name == 'nt' else 'rtl_text')
        subprocess.run([
            *shlex.split(os.environ.get('CC', 'cc')), '-std=gnu11', '-O1', '-w', '-funsigned-char', '-fno-strict-aliasing',
            '-DPC_PORT', '-DNON_MATCHING', '-DMULTI_REGION', '-DUSA', '-DENGLISH', '-DREVISION=0',
            '-include', 'region.h', '-I.', '-Iinclude', '-Iport',
            '-ffunction-sections', '-fdata-sections',
            'tools/tests/rtl_text.c', 'src/text.c', 'port/port_rtl_text.c', 'port/port_text_render.c', '-Wl,--gc-sections', '-o', str(exe),
        ], cwd=ROOT, check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
