#!/usr/bin/env python3
"""Translates your own Neo Geo games for the Pandory DX, on a PC (the cabinet has no compiler).

  python3 translate.py [--toolchain <Linaro toolchain folder>] [--out CARD] [--learned DIR] game.zip [more games]

For each game: 1) the project's own translator runs on this PC (training runs, 68k code to C)
               2) the C files are compiled again with the ARM compiler into game.so
The result is written to CARD/pandory/neogeo-launcher/cache/neogeo-launcher/recomp/<id>/game.so (CARD is
"card" in the current folder unless --out says otherwise): copy its "pandory" folder onto the card.

--learned DIR: the card's .../cache/neogeo-launcher/recomp folder, copied to the PC. What the cabinet met
while you played (learned.txt, prg/) is then translated too.

game.so is made from your game's program: it is for your own use, do not pass it on.
"""
import argparse, concurrent.futures as cf, glob, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ARM_FLAGS = ['-mcpu=cortex-a7', '-mfpu=neon-vfpv4', '-mfloat-abi=hard', '-O1', '-pipe', '-fPIC', '-w']


def run(cmd, **kw):
    r = subprocess.run(cmd, **kw)
    if r.returncode:
        sys.exit(f'failed ({r.returncode}): {" ".join(cmd[:6])} ...')
    return r


def host_programs(build):
    """The project built for this PC (needs cmake, a C++ compiler, SDL2 and OpenGL development files)."""
    run(['cmake', '-S', ROOT, '-B', build, '-DCMAKE_BUILD_TYPE=Release', '-DNGL_PANDORY=OFF',
         '-DCMAKE_POLICY_VERSION_MINIMUM=3.5'], stdout=subprocess.DEVNULL)
    run(['cmake', '--build', build, '--target', 'neogeo-launcher', 'm68krecomp', '-j', str(os.cpu_count() or 2)])


def merge_learned(card_dir, work):
    """Adds the cabinet's learned.txt and program snapshots to the PC's work folder."""
    src = os.path.join(card_dir, 'learned.txt')
    if os.path.exists(src):
        dst = os.path.join(work, 'learned.txt')
        lines = open(dst).read().splitlines() if os.path.exists(dst) else []
        seen = set(lines)
        new = [l for l in open(src).read().splitlines() if l not in seen]
        with open(dst, 'w') as f:
            f.write(''.join(l + '\n' for l in lines + new))
        print(f'    {len(new)} new lines from the cabinet\'s learned.txt')
    for p in glob.glob(os.path.join(glob.escape(card_dir), 'prg', '*.bin')):
        os.makedirs(os.path.join(work, 'prg'), exist_ok=True)
        shutil.copy(p, os.path.join(work, 'prg'))


def memory_jobs(srcs, jobs):
    """No more compilers at once than fit into memory (a compiler needs about 70 times the source's size)."""
    try:
        avail = next(int(l.split()[1]) * 1024 for l in open('/proc/meminfo') if l.startswith('MemAvailable:'))
    except (OSError, StopIteration):
        return jobs
    big = max(os.path.getsize(s) for s in srcs)
    return max(1, min(jobs, int(avail * 0.7 // (big * 70))))


def cross_build(prefix, work, out, jobs):
    gcc = prefix + 'gcc'
    strip = prefix + 'strip'
    gen = os.path.join(work, 'gen')
    srcs = sorted(glob.glob(os.path.join(glob.escape(gen), 'm*', '*.c'))) + [os.path.join(gen, 'modules.c')]
    wait = open(os.path.join(work, 'wait.txt')).read().split()
    inc = []
    for d in ('src/rt', 'third_party/neogeorecomp/include', 'src'):
        inc += ['-I', os.path.join(ROOT, d)]
    objdir = os.path.join(work, 'arm')
    shutil.rmtree(objdir, ignore_errors=True)
    os.makedirs(objdir)

    def cc(item):
        i, src = item
        obj = os.path.join(objdir, f'{i}.o')
        run([gcc] + ARM_FLAGS + wait + ['-c', src, '-o', obj] + inc)
        return obj

    with cf.ThreadPoolExecutor(memory_jobs(srcs, jobs)) as ex:
        objs = list(ex.map(cc, enumerate(srcs)))
    os.makedirs(os.path.dirname(out), exist_ok=True)
    # nothing but the compiler's own helpers: the C library's functions come from the launcher that loads it
    run([gcc, '-shared', '-nostdlib', '-o', out + '.new'] + objs + ['-lgcc'])
    run([strip, '--strip-unneeded', out + '.new'])
    os.replace(out + '.new', out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('games', nargs='+')
    ap.add_argument('--toolchain', help='folder with bin/arm-linux-gnueabihf-gcc (default: the one on the PATH)')
    ap.add_argument('--out', default='card')
    ap.add_argument('--learned', help="copy of the card's cache/neogeo-launcher/recomp folder")
    ap.add_argument('--work', default=os.path.expanduser('~/.cache/neogeo-launcher-pandory'))
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 2)
    a = ap.parse_args()
    prefix = 'arm-linux-gnueabihf-'
    if a.toolchain:
        prefix = os.path.join(os.path.abspath(a.toolchain), 'bin', prefix)
    if not shutil.which(prefix + 'gcc'):
        sys.exit(f'no ARM compiler: {prefix}gcc')
    for g in a.games:
        if not os.path.isfile(g):
            sys.exit(f'no such file: {g}')
    host = os.path.join(os.path.abspath(a.work), 'host')
    host_programs(host)
    launcher = os.path.join(host, 'neogeo-launcher')
    for g in a.games:
        g = os.path.abspath(g)
        r = run([launcher, g, '--print-id'], capture_output=True, text=True)
        gid = r.stdout.split()[-1] if r.stdout.split() else ''
        if len(gid) != 8:
            sys.exit(f'{g}: the program did not recognise it:\n{r.stderr[-800:]}')
        work = os.path.join(os.path.abspath(a.work), gid)
        os.makedirs(work, exist_ok=True)
        print(f'== {os.path.basename(g)} ({gid})')
        if a.learned:
            merge_learned(os.path.join(os.path.abspath(a.learned), gid), work)
        run([sys.executable, '-I', os.path.join(ROOT, 'tools', 'recomp_ngcd.py'), g, '--work', work,
             '--jobs', str(a.jobs)], env=dict(os.environ, NGL_BIN_DIR=host))
        out = os.path.join(os.path.abspath(a.out), 'pandory', 'neogeo-launcher', 'cache', 'neogeo-launcher',
                           'recomp', gid, 'game.so')
        print('[ARM] compiling for the Pandory DX ...')
        cross_build(prefix, work, out, a.jobs)
        print(f'done: {out} ({os.path.getsize(out) // 1024} KiB)')


if __name__ == '__main__':
    main()
