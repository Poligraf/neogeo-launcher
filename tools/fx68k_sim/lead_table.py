#!/usr/bin/env python3
"""Interrupt sampling point of every 68000 opcode, measured in fx68k: lead_table.py <out.json> [setup] [first last]

For instruction X (after NOPs, interrupt mask 0) the end B is the start of the following NOP. An interrupt is
taken at B if IPL is valid at cycle T <= B - lead; the largest such T is found by bisection (stacked PC).
FX68K_TB_DIR = workdir of fx68k_sim.sh. Control flow is measured by gen_ipl_lead.py's explicit list."""
import subprocess, os, sys, re, json, capstone
from multiprocessing import Pool
TB = os.environ.get('FX68K_TB_DIR', '/tmp/fx68k_sim')
SETUP = [
  "41F9 0000 2000 43F9 0000 2100 45F9 0000 2200 47F9 0000 2300 49F9 0000 2400 4BF9 0000 2500 4DF9 0000 2600 "
  "7004 7264 7406 7608 780A 7A0C 7C0E 7E10 46FC 2000",
  "41F9 0000 2000 43F9 0000 2100 45F9 0000 2200 47F9 0000 2300 49F9 0000 2400 4BF9 0000 2500 4DF9 0000 2600 "
  "70FE 223C 0000 5554 243C 0001 F0F0 76FE 7802 7A1E 7C3E 7E7E 46FC 2000"]
md = capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_BIG_ENDIAN | capstone.CS_MODE_M68K_000)
CF = re.compile(r'^(b(ra|sr|hi|ls|cc|cs|ne|eq|vc|vs|pl|mi|ge|lt|gt|le|hs|lo)(\..)?|db[a-z]+|jmp|jsr|rts|rte|rtr|trap.*|chk.*|stop|reset|illegal|bsr.*|bra.*)$')
def run(words, T):
    o = subprocess.run([TB + '/obj_dir/tb'] + words, cwd=TB, env=dict(os.environ, IPL_FROM=str(T)),
                       capture_output=True, text=True).stdout
    tr = [(int(m.group(1)) - 1, 'P' if m.group(4) else m.group(2), int(m.group(3), 16))
          for m in (re.match(r'\s*(\d+) (R|W) ([0-9a-f]{6})( \(prog\))?', l) for l in o.splitlines()) if m]
    # PC stacked by the interrupt: low word written just before IACK, high word the second write after it
    lines = o.splitlines(); pc = None
    ia = [i for i, l in enumerate(lines) if l.endswith('IACK')]
    if ia and 'handler reached' in o:
        wr = lambda ls: [int(l.split('= ')[1], 16) for l in ls if ' W ' in l]
        lo, hi = wr(lines[:ia[0]]), wr(lines[ia[0] + 1:])
        if lo and len(hi) >= 2: pc = (hi[1] << 16 | lo[-1]) & 0xFFFFFF
    return tr, pc
def measure(words, xaddr, nxt):
    tr, _ = run(words, 100000)
    s = [c for c, k, a in tr if k == 'P' and a == xaddr + 2]
    if not s: return None
    S = s[0] + 4
    b = [c for c, k, a in tr if k == 'P' and a == nxt + 4 and c >= S]
    if not b: return None
    B = b[0]
    def taken_by_B(T):
        _, pc = run(words, T)
        return pc is not None and (pc == nxt or xaddr - 16 <= pc <= xaddr)
    lo, hi = S - 8, B + 2
    if not taken_by_B(lo) or taken_by_B(hi): return {'err': 'bracket', 'S': S, 'B': B}
    while hi - lo > 1:
        m = (lo + hi) // 2
        if taken_by_B(m): lo = m
        else: hi = m
    return {'total': B - S, 'lead': B - lo}
def one(args):
    op, setup = args
    code = bytes([op >> 8, op & 255]) + bytes([0, 0x10]) * 4
    ins = next(md.disasm(code, 0x1000), None)
    if ins is None: return None
    if CF.match(ins.mnemonic) or CF.match(ins.mnemonic.split('.')[0]): return (op, {'skip': ins.mnemonic})
    pre = SETUP[setup].split() + ["4E71"] * 4
    xaddr = 0x400 + 2 * len(pre)
    words = pre + ["%04X" % op] + ["0010"] * (ins.size // 2 - 1) + ["4E71"] * 40
    r = measure(words, xaddr, xaddr + ins.size)
    if r is None: return (op, {'err': 'no end', 'mn': ins.mnemonic})
    r['mn'] = ins.mnemonic + ' ' + ins.op_str
    return (op, r)
if __name__ == '__main__':
    setup = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    ops = range(int(sys.argv[3], 16), int(sys.argv[4], 16)) if len(sys.argv) > 4 else range(65536)
    with Pool(8) as p: res = p.map(one, [(op, setup) for op in ops], chunksize=16)
    json.dump({r[0]: r[1] for r in res if r}, open(sys.argv[1], 'w'))
