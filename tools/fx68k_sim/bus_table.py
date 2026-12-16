# fx68k bus schedule per opcode: bus_table.py <out.json> [setup 0/1] [first last hex]; FX68K_TB_DIR = fx68k_sim.sh workdir
import subprocess, os, sys, re, json, capstone
from multiprocessing import Pool
TB = os.environ.get('FX68K_TB_DIR', '/tmp/fx68k_sim')   # fx68k_sim.sh workdir (tb at obj_dir/tb)
SETUP = [
  "41F9 0000 2000 43F9 0000 2100 45F9 0000 2200 47F9 0000 2300 49F9 0000 2400 4BF9 0000 2500 4DF9 0000 2600 "
  "7004 7264 7406 7608 780A 7A0C 7C0E 7E10",
  "41F9 0000 2000 43F9 0000 2100 45F9 0000 2200 47F9 0000 2300 49F9 0000 2400 4BF9 0000 2500 4DF9 0000 2600 "
  "70FE 223C 0000 5554 243C 0001 F0F0 76FE 7802 7A1E 7C3E 7E7E"]
md = capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_BIG_ENDIAN | capstone.CS_MODE_M68K_000)
CF = re.compile(r'^(b(ra|sr|hi|ls|cc|cs|ne|eq|vc|vs|pl|mi|ge|lt|gt|le|hs|lo)(\..)?|db[a-z]+|jmp|jsr|rts|rte|rtr|trap.*|chk.*|stop|reset|illegal|bsr.*|bra.*)$')
def one(args):
    op, setup = args
    code = bytes([op >> 8, op & 255]) + bytes([0, 0x10]) * 4
    ins = next(md.disasm(code, 0x1000), None)
    if ins is None: return None
    mn = ins.mnemonic.split('.')[0]
    if CF.match(ins.mnemonic) or CF.match(mn): return (op, {'skip': ins.mnemonic})
    ln = ins.size
    pre = SETUP[setup].split() + ["4E71"] * 4
    xaddr = 0x400 + 2 * len(pre)
    words = pre + ["%04X" % op] + ["0010"] * (ln // 2 - 1) + ["4E71"] * 40
    o = subprocess.run([TB + '/obj_dir/tb'] + words, cwd=TB, env=dict(os.environ, IPL_FROM='100000'),
                       capture_output=True, text=True).stdout
    tr = []
    for l in o.splitlines():
        m = re.match(r'\s*(\d+) (R|W) ([0-9a-f]{6})( \(prog\))?', l)
        if m: tr.append((int(m.group(1)) - 1, ('P' if m.group(4) else m.group(2)), int(m.group(3), 16)))
    nxt = xaddr + ln
    s = [c for c, k, a in tr if k == 'P' and a == xaddr + 2]
    if not s: return (op, {'err': 'no start', 'mn': ins.mnemonic})
    S = s[0] + 4
    b = [c for c, k, a in tr if k == 'P' and a == nxt + 4 and c >= S]
    if not b: return (op, {'err': 'no end', 'mn': ins.mnemonic})
    B = b[0]
    bus = [(c - S, k, a) for c, k, a in tr if S <= c < B]
    return (op, {'mn': ins.mnemonic + ' ' + ins.op_str, 'len': ln, 'total': B - S, 'bus': bus})
if __name__ == '__main__':
    setup = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    ops = range(int(sys.argv[3], 16), int(sys.argv[4], 16)) if len(sys.argv) > 4 else range(65536)
    with Pool(8) as p: res = p.map(one, [(op, setup) for op in ops], chunksize=64)
    json.dump({r[0]: r[1] for r in res if r}, open(sys.argv[1], 'w'))
