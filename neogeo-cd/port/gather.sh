#!/bin/sh
# Put every C file the SDL2 port needs into one folder (default build-port/src).
# main.c is copied away from src/ so its #include "externs.h" finds the
# stand-in in test/stubs, like test/build_frontend.sh does.
# Needs: python3 tools/make_art.py and python3 port/pack_assets.py run first.
set -e
cd "$(dirname "$0")/.."
D=${1:-build-port/src}
mkdir -p "$D"
cp src/main.c src/sound.c src/sound.h src/sound_ids.h src/save.c src/save.h \
   src/rules.c src/rules.h src/cpu.c src/cpu.h src/art_keys.h src/cards.h "$D/"
cp test/stubs/*.h "$D/"
cp port/port.c port/vorbis.c port/assets_gen.h "$D/"
[ -f port/stb_vorbis.c ] || curl -sSL -o port/stb_vorbis.c https://raw.githubusercontent.com/nothings/stb/f58f558c120e9b32c217290b80bad1a0729fbb2c/stb_vorbis.c
cp port/stb_vorbis.c "$D/"
echo "sources in $D"
