NEO GEO BUILDER FOR THE PANDORY DX

Point it at the folder with your Neo Geo games. It gives you a folder to copy to the card, with
the launcher, your games, and each game translated (statically recompiled) for the Pandory.

START IT
  Windows   double-click "Build Pandory Games (Windows).bat"   (or drop your ROM folder on it)
            Uses WSL. If it is missing it offers to install it; Windows may need a restart.
            Ordinary Intel/AMD PCs only.
  Linux     in a terminal, in this folder:   ./build-games.sh
            Arch/Manjaro, Ubuntu/Debian, Fedora, openSUSE. It offers to install missing tools.
  Mac       double-click "Build Pandory Games (Mac).command"   (the first time: right-click, Open)
            Needs Docker Desktop, OrbStack or Colima.

THEN
  Copy the folders "pandory" and "roms_pandory" from the "output" folder to the top of the card,
  merging them with what is there. Settings and saves on the card are not touched.
  output/GAMES.txt says which games are NATIVE (translated) and which are not.

GAMES IT READS
  .zip cartridge sets, .neo files, .chd and .cue CD images, in the folder and 2 folders below.
  A cartridge zip must hold the whole game (a "non-merged" set). neogeo.zip is not needed.
  Some protected or encrypted sets are not supported; the list says why a file was refused.

HOW LONG
  Each game is played automatically for a while and then compiled. This has only been timed on a
  tiny test program, so expect to wait, and try one or two games first.
  Ctrl+C stops it; finished games stay. Running it again skips games already in "output".

RUNNING IT AGAIN
  --redo translates everything again (Linux: ./build-games.sh /path/to/roms --redo).
  Code the translator missed is noted by the cabinet while you play. To add it: copy the card's
  folder pandory/neogeo-launcher/cache/neogeo-launcher/recomp into this folder, rename the copy
  to "learned", and run the builder again.

WHAT STAYS ON YOUR PC
  Only "output" (and logs of games that failed, in output/logs). Tools installed once stay too:
  Linux packages, WSL's Ubuntu, Docker's image (remove it with: docker rmi pandory-neogeo-builder).

output/ holds your games and code made from them. It is for your own use: do not share it.
