#!/usr/bin/env python3
"""Is a higher interrupt taken right after the acceptance of a lower one? Level 1 at cycle 120, level 3 swept.
Result with fx68k: yes, the end of the acceptance is a sample point like a jump to the handler (lead 6): the
stacked PC of level 3 is the first address of the level 1 handler ($600), none of its instructions has run.
FX68K_TB_DIR = workdir of fx68k_sim.sh."""
import os, re, subprocess
TB = os.environ.get('FX68K_TB_DIR', '/tmp/fx68k_sim')
last = None
for t in range(100, 200):
    o = subprocess.run([TB + '/obj_dir/tb', '46FC', '2000'], cwd=TB, env=dict(os.environ, IPL_FROM='120', IPL3_FROM=str(t)),
                       capture_output=True, text=True).stdout
    acks = [int(x) for x in re.findall(r'(\d+) IACK', o)]
    start = re.search(r'(\d+) R 000600', o)
    pc = re.search(r'nested PC=(\w+)', o).group(1) if len(acks) == 2 else 'not nested'
    if (pc, len(acks)) != last:
        print('level 3 from cycle %d: acknowledge at %s, handler fetch at %s, level 3 stacks PC %s'
              % (t, acks, start.group(1) if start else '-', pc))
    last = pc, len(acks)
