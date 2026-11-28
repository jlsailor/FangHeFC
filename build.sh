#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"
dest="${1:-$PWD/dist}"
mkdir -p "$dest/games"
: "${CC:=x86_64-w64-mingw32-gcc}" "${CXX:=x86_64-w64-mingw32-g++}" "${WINDRES:=x86_64-w64-mingw32-windres}"
make -C core -j3 platform=win HAVE_NTSC=0 HAVE_HDPACK=0 CC="$CC"
(cd host && "$WINDRES" --preprocessor="$CC" --preprocessor-arg=-E --preprocessor-arg=-xc --preprocessor-arg=-DRC_INVOKED -O coff ui.rc "$dest/ui.o")
find core/src -name '*.o' -print > "$dest/core-objects.txt"
"$CXX" -std=c++17 -O2 -s -static -municode -mwindows -Icore/src/drivers/libretro/libretro-common/include host/*.cpp @"$dest/core-objects.txt" "$dest/ui.o" -o "$dest/FangHeFC.exe" -lcomctl32 -lcomdlg32 -lshell32 -lgdi32 -lwinmm -lxinput9_1_0 -lbcrypt -lole32 -luuid
rm "$dest/ui.o" "$dest/core-objects.txt"
cp demo/StarTrail.nes "$dest/games/"
