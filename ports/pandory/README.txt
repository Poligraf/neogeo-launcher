NEO GEO LAUNCHER 0.16 for Pandory DX   (test build)
Upstream: neogeo-launcher (MIT), a Neo Geo CD and AES/MVS recompiler and player.

Runs on the device. This build shows each picture in step with the screen (before, some
were lost although the game ran at full speed) and no longer works through the time a
game spends waiting; neither is confirmed on the device yet. Games you have
already translated (NATIVE) keep working, nothing has to be translated again.

WHAT YOU ADD
  Your own games in  <card>/pandory/neogeo-launcher/roms/
  Cartridge sets (.zip, MAME/FBNeo naming), .neo files, or CD images (.chd, .cue).
  A Neo Geo BIOS is not needed.
  Big cartridge games are loaded whole into memory and the device has little: if one
  does not start, try a smaller one and send the log.

FIRST START
  The list shows CHECKING while each game is read once. With many games this takes
  a while.

CONTROLS                 Player 1          Player 2
  Joystick               arrows            PageUp/Down, Home/End
  Neo Geo A B C D        A B C D           K L M N
  Start                  1                 2
  Select                 I                 9
  (E F / O P do nothing in games.)

  Start also puts in a coin (matters in arcade mode with free play off).
  Select is the Neo Geo's Select, and a coin in arcade mode. It is not needed to play.
  IN A GAME: press 1 and 2 together for the menu (and again to close it).

  In menus:  joystick moves, left/right change, A chooses, B or Select goes back.
  In the game list:  A play, D game options, C filter, E/F jump to the previous/next
  letter, 1 (or B) main menu.

HOW TO QUIT
  In a game:   1+2, then QUIT TO LIBRARY, or QUIT LAUNCHER for the cabinet's menu.
  In the list: 1, then QUIT LAUNCHER.

VOLUME
  Starts at 10 %. Change it in the in-game menu: VOLUME.

A GAME THAT IS SLOW ON THE REAL NEO GEO TOO (METAL SLUG 2)
  In the game: 1+2, CPU SPEED, 150 % or 200 %. It is kept for that game.

SPEED: TRANSLATE YOUR GAMES ON A PC
  A game marked INTERPRETER runs without translation, which is much more work for the
  device. The cabinet cannot translate. Do it on a PC with translate.py from the source
  package (ports/pandory/README.md there), then copy its "pandory" folder to the card.
  The game then shows NATIVE.

NOT IN THIS BUILD
  CRT shaders, translating on the device, window options.

FILES IT MAKES (in this folder)
  config/   settings and controls (delete to reset)
  data/     saves, save states, play time (keep)
  cache/    game list data and translations
  neogeo-launcher.log   test build log. Create an empty file "nolog" to stop it.

SWITCHES (in roms_pandory/scripts/neogeo-launcher.sh)
  NGL_PROFILE=1      frame timing in the log (on in this test build)
  NGL_FRAMESKIP=0    draw every frame (the default may skip every other one if too slow)
  NGL_Z80_FAST=0     the sound CPU clock by clock, as before (slow; to compare)
  NGL_VBLANK=0       pace by the clock, not by the screen
  NGL_IDLE=0         work through waiting loops, as before (to compare)
  NGL_NO_CRASH_NOTE=1  no crash report in the log

Licences: LICENSE and licenses/. Built with Linaro GCC 6.3.1 against SDL 2.0.7.
