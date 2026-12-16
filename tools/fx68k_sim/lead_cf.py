#!/usr/bin/env python3
"""Interrupt sampling point of control flow instructions in fx68k (explicit next address): lead_cf.py
Each case: setup words, instruction words, address of the next instruction (x = address of the instruction)."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lead_table import SETUP, measure
VEC = "21FC 0000 0800 0010 21FC 0000 0800 0018 21FC 0000 0800 001C 21FC 0000 0800 0014 21FC 0000 0800 0080 " \
      "21FC 0000 0800 0028 21FC 0000 0800 002C 21FC 0000 0800 0020"
CASES = [
  ("", "6000 0010", "x+2+0x10", "bra.w"), ("", "6010", "x+2+0x10", "bra.s"),
  ("", "6610", "x+2+0x10", "bne.s taken"), ("", "6710", "x+2", "beq.s not taken"),
  ("", "6600 0010", "x+2+0x10", "bne.w taken"), ("", "6700 0010", "x+4", "beq.w not taken"),
  ("", "51C9 0010", "x+2+0x10", "dbf taken"), ("7E00", "51CF 0010", "x+4", "dbf expired"),
  ("", "50C9 0010", "x+4", "dbt"), ("", "6100 0010", "x+2+0x10", "bsr.w"), ("", "6110", "x+2+0x10", "bsr.s"),
  ("", "4EF8 0800", "0x800", "jmp abs.w"), ("", "4EF9 0000 0800", "0x800", "jmp abs.l"),
  ("", "4ED0", "0x2000", "jmp (a0)"), ("", "4EE8 0010", "0x2010", "jmp d16(a0)"),
  ("", "4EF0 0010", "0x2014", "jmp d8(a0,d0)"), ("", "4EFA 0010", "x+2+0x10", "jmp d16(pc)"),
  ("", "4EFB 0010", "x+2+0x10+4", "jmp d8(pc,d0)"),
  ("", "4E90", "0x2000", "jsr (a0)"), ("", "4EB8 0800", "0x800", "jsr abs.w"), ("", "4EB9 0000 0800", "0x800", "jsr abs.l"),
  ("", "4EA8 0010", "0x2010", "jsr d16(a0)"), ("", "4EB0 0010", "0x2014", "jsr d8(a0,d0)"),
  ("", "4EBA 0010", "x+2+0x10", "jsr d16(pc)"),
  ("4878 0800", "4E75", "0x800", "rts"), ("4878 0800 3F3C 2000", "4E73", "0x800", "rte"),
  ("4878 0800 3F3C 0000", "4E77", "0x800", "rtr"),
  (VEC, "4E40", "0x800", "trap #0"), (VEC, "4E76", "x+2", "trapv (no trap)"), (VEC + " 003C 0002", "4E76", "0x800", "trapv (trap)"),
  (VEC, "4181", "x+2", "chk d1,d0 (no trap)"), (VEC, "4380", "0x800", "chk d0,d1 (trap)"),
  (VEC, "4AFC", "0x800", "illegal"), (VEC, "A000", "0x800", "line A"), (VEC, "F000", "0x800", "line F"),
  (VEC + " 7000", "80C0", "0x800", "divu by zero"),
  (VEC, "4E70", "x+2", "reset"),
]
for pre, code, nxt, name in CASES:
    words = SETUP[0].split() + pre.split() + ["4E71"] * 4
    xaddr = 0x400 + 2 * len(words)
    words += code.split() + ["4E71"] * 60
    r = measure(words, xaddr, eval(nxt, {'x': xaddr}))
    print("%-22s %s" % (name, r), flush=True)
