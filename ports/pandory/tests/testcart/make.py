#!/usr/bin/env python3
"""Builds testcart.zip (needs m68k-linux-gnu binutils and z80asm): make.py <output directory>."""
import os, random, subprocess, sys, tempfile, zipfile

here = os.path.dirname(os.path.abspath(__file__))
out = sys.argv[1]
with tempfile.TemporaryDirectory() as t:
    run = lambda *a: subprocess.run(a, check=True)
    run('m68k-linux-gnu-as', '-m68000', '-o', t + '/p.o', here + '/p.s')
    run('m68k-linux-gnu-ld', '-Ttext=0', '-e', '0', '-o', t + '/p.elf', t + '/p.o')
    run('m68k-linux-gnu-objcopy', '-O', 'binary', '-j', '.text', t + '/p.elf', t + '/p.bin')
    run('z80asm', '-o', t + '/m.bin', here + '/m.z80')
    p = bytearray(open(t + '/p.bin', 'rb').read().ljust(0x100000, b'\0'))
    m = open(t + '/m.bin', 'rb').read().ljust(0x20000, b'\0')
p[0::2], p[1::2] = p[1::2], p[0::2]          # P-ROM files hold the words byte-swapped
rnd = random.Random(1)
noise = lambda n: bytes(rnd.getrandbits(8) for _ in range(n))
fix = bytes(0x600) + noise(0x200) + bytes(0x20000 - 0x800)    # only the digit tiles 0x30-0x3F show
with zipfile.ZipFile(out + '/testcart.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for name, data in (('999-p1.p1', bytes(p)), ('999-m1.m1', m), ('999-s1.s1', fix),
                       ('999-v1.v1', noise(0x80000)), ('999-c1.c1', noise(0x80000)), ('999-c2.c2', noise(0x80000))):
        z.writestr(zipfile.ZipInfo(name, (2000, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED)
