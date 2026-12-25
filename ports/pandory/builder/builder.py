#!/usr/bin/env python3
"""Pandory DX builder for neogeo-launcher: point it at your ROM folder and get what goes on the card.

  python3 builder.py --roms FOLDER [--out FOLDER] [--list] [--redo]

It builds the translator for this PC, finds the Neo Geo games in the folder (and 3 folders deep), translates
each one for the Pandory DX, and puts the launcher, your games and the translations in output/. When it
ends, also after an error or Ctrl+C, everything else it made is removed.
Nothing is downloaded and no file of yours leaves this computer.
"""
import argparse, os, re, shutil, signal, subprocess, sys, time, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
KIT = os.path.dirname(HERE)
SOURCE = os.path.join(KIT, 'source')
CARD = os.path.join(KIT, 'card')               # the launcher as it goes on the card
TEMP = os.path.join(KIT, 'build-temp')
TOOLCHAIN = os.path.join(KIT, 'toolchain')     # absent in the Mac kit: its Linux has its own compiler
TRANSLATE = os.path.join(SOURCE, 'ports', 'pandory', 'translate.py')
GAME_TYPES = ('.zip', '.neo', '.chd', '.cue')
NOT_GAMES = ('neogeo', 'neocdz', 'aes')


def say(text=''):
    print(text, flush=True)


def environment():
    """Programs started from here keep their settings and caches inside build-temp."""
    home = os.path.join(TEMP, 'home')
    os.makedirs(home, exist_ok=True)
    env = dict(os.environ, HOME=home, NGL_NO_CCACHE='1', PYTHONDONTWRITEBYTECODE='1')
    for var in ('XDG_CONFIG_HOME', 'XDG_DATA_HOME', 'XDG_CACHE_HOME'):
        env[var] = os.path.join(home, var)
    return env


def stop_group(p):
    for sig, wait in ((signal.SIGTERM, 10), (signal.SIGKILL, 5)):
        try:
            os.killpg(p.pid, sig)
        except OSError:
            return
        try:
            p.wait(wait)
        except subprocess.TimeoutExpired:
            pass


def run_logged(cmd, log_path, label='working'):
    """Runs a long step with its output in a log and the time on screen; stops its whole group with us."""
    with open(log_path, 'a', encoding='utf-8') as log:
        log.write(' '.join(cmd) + '\n\n')
        log.flush()
        p = subprocess.Popen(cmd, env=environment(), stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
        started = time.time()
        tty = sys.stdout.isatty()
        try:
            while p.poll() is None:
                time.sleep(1)
                if tty:
                    m, s = divmod(int(time.time() - started), 60)
                    print(f'\r    {label}... {m}:{s:02d} ', end='', flush=True)
        except BaseException:
            stop_group(p)
            raise
        if tty:
            print('\r' + ' ' * 40 + '\r', end='', flush=True)
        return p.returncode


def last_lines(path, count=4):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            lines = [l for l in f.read().splitlines() if l.strip() and not l.startswith('[')]
    except OSError:
        return []
    errors = [l for l in lines if 'error' in l.lower() or l.startswith('failed')]
    return errors[:count] if errors else lines[-count:]


def build_host(log):
    """The launcher and the translator for this PC."""
    host = os.path.join(TEMP, 'host')
    for cmd in (['cmake', '-S', SOURCE, '-B', host, '-DCMAKE_BUILD_TYPE=Release', '-DNGL_PANDORY=OFF',
                 '-DCMAKE_POLICY_VERSION_MINIMUM=3.5'],
                ['cmake', '--build', host, '--target', 'neogeo-launcher', 'm68krecomp', '-j', str(os.cpu_count() or 2)]):
        if run_logged(cmd, log, 'building the translator') != 0:
            return None
    return os.path.join(host, 'neogeo-launcher')


def candidates(folder):
    found, packed = [], 0
    for top, dirs, names in os.walk(folder):
        dirs[:] = sorted(d for d in dirs if not d.startswith('.'))
        if os.path.relpath(top, folder).count(os.sep) >= 2:
            dirs[:] = []
        for n in sorted(names):
            stem, ext = os.path.splitext(n)
            if n.startswith('.'):
                continue
            if ext.lower() in ('.7z', '.rar'):
                packed += 1
            elif ext.lower() in GAME_TYPES and stem.lower() not in NOT_GAMES:
                found.append(os.path.join(top, n))
    return found, packed


def identify(launcher, path):
    """-> (id, None), (None, why not), or (None, None) for a file that is no Neo Geo game at all."""
    env = environment()
    if path.lower().endswith('.zip') and not zipfile.is_zipfile(path):
        return None, 'not a readable zip'
    try:
        if path.lower().endswith(('.zip', '.neo')):
            if subprocess.run([launcher, path, '--probe'], env=env, capture_output=True, timeout=300).returncode:
                return None, None
        r = subprocess.run([launcher, path, '--print-id'], env=env, capture_output=True, text=True,
                           errors='replace', timeout=600)
    except (OSError, subprocess.TimeoutExpired) as e:
        return None, str(e)
    words = r.stdout.split()
    if r.returncode == 0 and words and re.fullmatch(r'[0-9a-f]{8}', words[-1]):
        return words[-1], None
    lines = [l for l in r.stderr.splitlines() if l.strip()]
    why = [l for l in lines if l.startswith(('cart:', 'disc:'))] or lines
    return None, why[-1][:150] if why else f'it could not be read (exit {r.returncode})'


def cue_files(cue):
    """The track files a .cue names (those that are there)."""
    out = []
    with open(cue, encoding='utf-8', errors='replace') as f:
        for line in f:
            m = re.match(r'\s*FILE\s+(?:"([^"]+)"|(\S+))', line, re.I)
            if m:
                name = m.group(1) or m.group(2)
                p = os.path.join(os.path.dirname(cue), name)
                if not os.path.isabs(name) and '..' not in name.replace('\\', '/').split('/') and os.path.isfile(p):
                    out.append((p, name))
    return out


def copy_if_new(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if os.path.exists(dst) and os.path.getsize(dst) == os.path.getsize(src):
        return
    shutil.copyfile(src, dst + '.part')
    os.replace(dst + '.part', dst)


def copy_game(path, folder, roms_out):
    """The game into the card's roms folder, in the subfolder it had."""
    sub = os.path.relpath(os.path.dirname(path), folder)
    dst = os.path.normpath(os.path.join(roms_out, sub, os.path.basename(path)))
    copy_if_new(path, dst)
    if path.lower().endswith('.cue'):
        for src, name in cue_files(path):
            copy_if_new(src, os.path.join(os.path.dirname(dst), name))


def copy_launcher(out):
    for top, dirs, names in os.walk(CARD):
        for n in names:
            src = os.path.join(top, n)
            dst = os.path.join(out, os.path.relpath(src, CARD))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
            if n.endswith('.sh') or n == 'neogeo-launcher':
                try:
                    os.chmod(dst, 0o755)
                except OSError:
                    pass


def write_list(out, games):
    recomp = os.path.join(out, 'pandory', 'neogeo-launcher', 'cache', 'neogeo-launcher', 'recomp')
    with open(os.path.join(out, 'GAMES.txt'), 'w', encoding='utf-8') as f:
        f.write('Copy the folders "pandory" and "roms_pandory" to the root of the card.\n\n')
        for gid, path in games:
            state = 'NATIVE' if os.path.isfile(os.path.join(recomp, gid, 'game.so')) else 'INTERPRETER (not translated)'
            f.write(f'  {os.path.basename(path):40s} {state}\n')


def clean_up(good_logs, logs, out):
    shutil.rmtree(TEMP, ignore_errors=True)
    for top, dirs, names in os.walk(KIT):
        if '__pycache__' in dirs:
            shutil.rmtree(os.path.join(top, '__pycache__'), ignore_errors=True)
    for path in good_logs:
        try:
            os.remove(path)
        except OSError:
            pass
    for path in (logs, out):
        try:
            os.rmdir(path)             # only if empty
        except OSError:
            pass


def main():
    ap = argparse.ArgumentParser(description='Builds what goes on the Pandory DX from a folder of your Neo Geo games.')
    ap.add_argument('--roms', required=True)
    ap.add_argument('--out', default=os.path.join(KIT, 'output'))
    ap.add_argument('--list', action='store_true', help='only say which games are there')
    ap.add_argument('--redo', action='store_true', help='translate again what is already in the output')
    ap.add_argument('--keep-build', action='store_true', help=argparse.SUPPRESS)
    a = ap.parse_args()
    folder = os.path.abspath(os.path.expanduser(a.roms))
    out = os.path.abspath(os.path.expanduser(a.out))
    if not os.path.isdir(folder):
        say(f'That is not a folder: {folder}')
        return 2
    logs = os.path.join(out, 'logs')
    game_dir = os.path.join(out, 'pandory', 'neogeo-launcher')
    learned = os.path.join(KIT, 'learned')
    shutil.rmtree(TEMP, ignore_errors=True)
    shutil.rmtree(logs, ignore_errors=True)
    os.makedirs(logs)
    os.makedirs(TEMP)
    good_logs, done, kept, failed, refused, games = [], [], [], [], [], []
    t0 = time.time()
    stopped = False
    current_log = None
    try:
        say('Preparing the translator for this PC (a few minutes) ...')
        host_log = os.path.join(logs, 'translator.log')
        launcher = build_host(host_log)
        if not launcher:
            say(f'It did not build. The details are in {host_log}:')
            for line in last_lines(host_log, 8):
                say('  ' + line[:160])
            return 1
        good_logs.append(host_log)

        files, packed = candidates(folder)
        say(f'Looking at your games in {folder} ({len(files)} files) ...')
        if packed:
            say(f'  ({packed} .7z/.rar files skipped: only .zip, .neo, .chd and .cue are read)')
        seen = {}
        for path in files:
            gid, why = identify(launcher, path)
            if gid and gid not in seen:
                seen[gid] = path
                games.append((gid, path))
                say(f'  [ok]  {os.path.basename(path)}')
            elif gid:
                say(f'  [==]  {os.path.basename(path)}  (same game program as {os.path.basename(seen[gid])})')
            elif why:
                refused.append((path, why))
                say(f'  [--]  {os.path.basename(path)}  ({why})')
        say(f'{len(games)} game(s) can be used.')
        if a.list or not games:
            if not games:
                say('Nothing to build. Cartridge sets must be complete in one zip (a "non-merged" set).')
            return 0 if a.list else 1
        say()

        copy_launcher(out)
        for n, (gid, path) in enumerate(games, 1):
            name = os.path.basename(path)
            say(f'[{n} of {len(games)}] {name}')
            try:
                copy_game(path, folder, os.path.join(game_dir, 'roms'))
            except OSError as e:
                say(f'    could not copy it: {e}')
                failed.append((name, None))
                continue
            so = os.path.join(game_dir, 'cache', 'neogeo-launcher', 'recomp', gid, 'game.so')
            more = os.path.isfile(os.path.join(learned, gid, 'learned.txt'))
            if os.path.isfile(so) and not (a.redo or more):
                say('    already translated (in the output folder)')
                kept.append(name)
                continue
            log = current_log = os.path.join(logs, f'{gid}.log')
            cmd = [sys.executable, '-I', TRANSLATE, path, '--out', out, '--work', TEMP]
            if os.path.isdir(TOOLCHAIN):
                cmd += ['--toolchain', TOOLCHAIN]
            if more:
                cmd += ['--learned', learned]
            started = time.time()
            if run_logged(cmd, log, 'translating') == 0 and os.path.isfile(so):
                good_logs.append(log)
                done.append(name)
                say(f'    done in {int(time.time() - started) // 60} min {int(time.time() - started) % 60} s')
            else:
                failed.append((name, log))
                say(f'    NOT translated: it will run interpreted. Details in {log}')
                for line in last_lines(log):
                    say('      ' + line[:160])
            current_log = None
            shutil.rmtree(os.path.join(TEMP, gid), ignore_errors=True)
    except KeyboardInterrupt:
        stopped = True
        if current_log:                # the half-done game's log says nothing
            good_logs.append(current_log)
        say()
        say('Stopped. Games finished so far are in the output folder.')
    finally:
        if games and not a.list and os.path.isdir(game_dir):
            write_list(out, games)
        if a.keep_build:
            say(f'(build files kept in {TEMP})')
        else:
            clean_up(good_logs, logs, out)

    if stopped:
        return 130
    say()
    say(f'Finished in {int(time.time() - t0) // 60} min: {len(done)} translated, {len(kept)} already there, '
        f'{len(failed)} failed, {len(refused)} not usable.')
    for name, log in failed:
        say(f'  failed: {name}' + (f' (see {log})' if log else ''))
    if not os.environ.get('PANDORY_WRAPPED'):
        say('Copy the folders "pandory" and "roms_pandory" from this folder to the root of the card (merge them):')
        say('  ' + out)
    return 1 if failed else 0


def _stop(signum, frame):
    raise KeyboardInterrupt


if __name__ == '__main__':
    for s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(s, _stop)
    sys.exit(main())
