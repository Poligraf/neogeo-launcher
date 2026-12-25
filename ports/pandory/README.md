# neogeo-launcher on the Pandory DX

RK3128 (Cortex-A7, 32-bit), Mali-400, 640x480, glibc 2.26, SDL 2.0.7. Upstream does not support 32-bit
systems; see "Checks" for what was compared.

## Build (on a PC)

    sh ports/pandory/build.sh <Linaro toolchain> <device libraries> <SDL 2.0.7 include> [build dir]

## Translate your games (Manjaro / Arch)

Once:

    sudo pacman -S --needed base-devel cmake python sdl2-compat libglvnd

Then, from the folder holding this source tree:

    python3 -I ports/pandory/translate.py --toolchain /path/to/existing_toolchain_gcc_6.3.1_linaro --out /path/to/card_files /path/to/game.zip

Copy `card_files/pandory` onto the card. To add what the cabinet met during play, copy the card's
`pandory/neogeo-launcher/cache/neogeo-launcher/recomp` folder to the PC and add `--learned <that folder>`.
`game.so` is made from your game's program: keep it to yourself.

## What differs from upstream (all under `NGL_PANDORY`)

| Part | Here |
|---|---|
| Game picture, menus | SDL's renderer (opengles2 on the device), vsync on. No OpenGL 3.3, librashader or Dear ImGui |
| Translation | on a PC (`translate.py`); the device only loads the result |
| Library and game | the library closes SDL before starting a game (one program owns the display) |
| ID check of new games | one at a time, paused while a game runs |
| Keys, defaults | cabinet layout; fullscreen, 4:3, smooth, volume 10 % |
| Start | held back 100 ms for the 1+2 menu chord, then coin, then Start |
| Sound chip | made in blocks between register writes, and only the values that change (`ngl_block.ipp`) |
| Sound CPU | whole instructions while nothing can interrupt them (`z80_fast.h`; `z80_fast.inc` is generated from the core by `gen_z80_fast.py`; `NGL_Z80_FAST=0` turns it off) |
| Frame end | the sound thread mixes; the game does not wait for it (up to one frame later) |
| Pace | follows the display's refresh (`vblank.c`: DRM_IOCTL_WAIT_VBLANK on card0), because SDL's vsync does not wait on the device; the timer if that fails |
| Overlap | the picture of frame N is drawn by two threads while the 68000 already runs frame N+1, and goes up at the start of N+1 or as soon as it is finished (`show_picture` in `main.c`): one frame more delay, but a frame may end about 12 ms late without losing a picture |
| Waiting loops | `tst`/`btst`/`bclr` on a flag in work RAM and a branch back: one round is run, the others of the time slice only add their cycles (`idle_skip` in `recomp_rt.c`) |
| Too slow | at most every other picture is not drawn (`NGL_FRAMESKIP=0` turns that off) |
| Language | C++14 for GCC 6.3 (`compat.h`; one `constexpr` removed in ymfm) |

## Checks

- `tests/cabinet_test.c` (`gcc -Wall -I.. cabinet_test.c`): Start filter, chord, frame pacing.
- `tests/sound_test.sh [toolchain checkout]`: the two sound fast paths against the original code, on the PC and as
  ARM code under qemu, and eight broken copies that must be caught. About 30 seconds.
- Whole games, with `--headless`, `NGL_HASHLOG` and `--wav`: seven cartridge games over 4000 frames each on a PC
  and three over 900 as ARM code give the same sound, memory and last picture as before the sound work.
- `tests/testcart/make.py <dir>`: builds a test cartridge from our own 68000 and Z80 code. Run it on a PC
  build and on the ARM build with `--headless 900`, `NGL_HASHLOG=file` and `--wav file`; the files must be equal.
- Waiting loops: mslug2, fatfury3 and aof3 at 100 and 300 % CPU speed, 900 frames as ARM code: sound, memory and
  picture the same with and without `NGL_IDLE=0`.
- Overlapped drawing: a hash of every picture (`NGL_PICLOG`) with `NGL_TEST_LAZY=1` and with `NGL_VIDEO_THREAD=0` is the
  same for seven games; with one buffer instead of two it is not.
- `tests/vblank_preload.c`: a 59.94 Hz display for the ARM build under qemu; `VBL_FAIL=n` makes it fail.
- `tests/keys_preload.c`: presses cabinet keys in the running program (under qemu).
