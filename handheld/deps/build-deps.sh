#!/bin/sh
# Cross-compiles the playback libraries for the TrimUI Brick Pro as static
# libraries, plus a static SDL2_ttf and an import stub for SDL2, which itself
# comes from the device. Uses the zig compiler wrappers in this folder (needs
# `pip install ziglang==0.14.1` and binutils-aarch64-linux-gnu).
#
#   handheld/deps/build-deps.sh [build dir] [install prefix]
#
# With TP_HOST_EXTRAS=1 it builds only the two small replayers (HivelyTracker
# and ST-Sound) with the host compiler, for the desktop build; the other
# libraries come from the distribution there.
set -eu

OPENMPT_TAG=libopenmpt-0.8.10
GME_TAG=0.6.4
SIDPLAYFP_VER=2.16.1
SQLITE_TAG=version-3.54.1
HIVELY_COMMIT=f393ca7c6416f00bcb574b334a7e8b57dcb19eb2
STSOUND_COMMIT=a27c29339bed5076cd3342cae8270d2e813b914c
MINIZ_COMMIT=293d4db1b7d0ffee9756d035b9ac6f7431ef8492  # 3.0.2
DRLIBS_COMMIT=dfbebc36e7a17a0f9511798c1bd77d96f0e74413  # dr_mp3 0.7.5
UADE_COMMIT=52ca594189313870b7ac514b994b106c3a512289  # 3.05 and later fixes
BENCODE_COMMIT=5fa73d33780cc5a70b8958b955a01d8d12aa7660
ZAKALWE_COMMIT=f40771d472d1a3846969678d893846a48c16b025

SDL2_VER=2.26.1  # what the Brick Pro's stock firmware ships
SDL2_SHA=02537cc7ebd74071631038b237ec4bfbb3f4830ba019e569434da33f42373e04
SDL2_TTF_VER=2.20.2
SDL2_TTF_SHA=9dc71ed93487521b107a2c4a9ca6bf43fb62f6bddd5c26b055e6b91418a22053

HERE=$(cd "$(dirname "$0")" && pwd)
HOST=aarch64-linux-gnu
CPU=aarch64
BUILD=$(realpath -m "${1:-$(dirname "$0")/../build/trimui/deps-src}")
PREFIX=$(realpath -m "${2:-$(dirname "$0")/../build/trimui/deps}")
JOBS=$(nproc 2>/dev/null || echo 4)
ARCH_FLAGS="-O2"  # the wrappers set the CPU (Cortex-A53) and the glibc version
PATH="$HERE/zig:$PATH"

mkdir -p "$BUILD" "$PREFIX/lib" "$PREFIX/include"
cd "$BUILD"

fetch_commit() {  # repo url, folder, commit
  if [ ! -d "$2" ]; then
    git init -q "$2"
    git -C "$2" fetch -q --depth 1 "$1" "$3"
    git -C "$2" checkout -q FETCH_HEAD
  fi
}

# dr_mp3 (public domain or MIT-0): MP3, header only.
# miniz (MIT): reading zip files.
# HivelyTracker's replayer (BSD 3-clause): AHX and HVL.
# ST-Sound (MIT/BSD): Atari ST YM files.
# UADE (GPL 2 or later, players under their own terms): Amiga formats that
#   have their own replay routines, played by emulating an Amiga. It runs as a
#   helper program, uadecore, that the player starts; libuade talks to it.
build_extras() {  # C compiler, C++ compiler, ar, flags
  if [ ! -f "$PREFIX/include/dr_libs/dr_mp3.h" ]; then
    fetch_commit https://github.com/mackron/dr_libs dr_libs "$DRLIBS_COMMIT"
    mkdir -p "$PREFIX/include/dr_libs"
    cp dr_libs/dr_mp3.h "$PREFIX/include/dr_libs/"
  fi
  if [ ! -f "$PREFIX/lib/libminiz.a" ]; then
    fetch_commit https://github.com/richgel999/miniz miniz "$MINIZ_COMMIT"
    mkdir -p miniz-build "$PREFIX/include/miniz"
    echo '#define MINIZ_EXPORT' > miniz-build/miniz_export.h
    # The static libopenmpt carries its own miniz, so every symbol of this one
    # gets a tp_ prefix: compile once, list the symbols, compile again with
    # a header of #defines that the player includes too.
    : > miniz-build/tp_rename.h
    for f in miniz miniz_tdef miniz_tinfl miniz_zip; do
      $1 $4 -Iminiz-build -c "miniz/$f.c" -o "miniz-build/$f.o"
    done
    ${3%ar}nm -g --defined-only miniz-build/*.o | awk 'NF==3 {print "#define " $3 " tp_" $3}' | sort -u > miniz-build/tp_rename.h
    for f in miniz miniz_tdef miniz_tinfl miniz_zip; do
      $1 $4 -Iminiz-build -include miniz-build/tp_rename.h -c "miniz/$f.c" -o "miniz-build/$f.o"
    done
    $3 rcs "$PREFIX/lib/libminiz.a" miniz-build/*.o
    cp miniz/*.h miniz-build/miniz_export.h miniz-build/tp_rename.h "$PREFIX/include/miniz/"
  fi
  if [ ! -f "$PREFIX/lib/libhvl.a" ]; then
    fetch_commit https://github.com/pete-gordon/hivelytracker hivelytracker "$HIVELY_COMMIT"
    mkdir -p hvl-build
    # Its types.h uses long for 32-bit values; pin them to 32 bits on any host.
    sed -e 's/unsigned long\t\tuint32;/unsigned int\t\tuint32;/' \
        -e 's/signed long\t\tint32;/signed int\t\tint32;/' hivelytracker/hvl2wav/types.h > hvl-build/types.h
    cp hivelytracker/hvl2wav/replay.c hivelytracker/hvl2wav/replay.h hvl-build/
    $1 $4 -c hvl-build/replay.c -o hvl-build/replay.o
    $3 rcs "$PREFIX/lib/libhvl.a" hvl-build/replay.o
    mkdir -p "$PREFIX/include/hvl"
    cp hvl-build/replay.h hvl-build/types.h "$PREFIX/include/hvl/"
  fi
  if [ ! -f "$PREFIX/lib/libstsound.a" ]; then
    fetch_commit https://github.com/arnaud-carre/StSound StSound "$STSOUND_COMMIT"
    mkdir -p st-build
    for f in digidrum LZH/LzhLib Ym2149Ex Ymload YmMusic YmUserInterface; do
      $2 $4 -w -c "StSound/StSoundLibrary/$f.cpp" -o "st-build/$(basename $f).o"
    done
    $3 rcs "$PREFIX/lib/libstsound.a" st-build/*.o
    mkdir -p "$PREFIX/include/stsound"
    cp StSound/StSoundLibrary/*.h "$PREFIX/include/stsound/"
  fi
  if [ ! -f "$PREFIX/lib/libuade.a" ]; then
    build_uade "$1" "$3" "$4"
  fi
}

build_uade() {  # C compiler, ar, flags
  fetch_commit https://gitlab.com/uade-music-player/uade.git uade "$UADE_COMMIT"
  fetch_commit https://gitlab.com/heikkiorsila/bencodetools.git bencodetools "$BENCODE_COMMIT"
  fetch_commit https://gitlab.com/hors/libzakalwe.git libzakalwe "$ZAKALWE_COMMIT"
  S=$(pwd)/uade-stage
  rm -rf "$S" uade-build
  mkdir -p "$S/lib" "$S/include/zakalwe" "$S/include/bencodetools" libzakalwe/tp-build
  # libzakalwe's own Makefile tests the host; set what the target lacks by hand
  # (the TrimUI build links against glibc 2.17: no reallocarray, no strlcpy).
  cp libzakalwe/include/zakalwe/*.h "$S/include/zakalwe/"
  printf '#ifndef _Z_CONFIG_H_\n#define _Z_CONFIG_H_\n#define _Z_NEED_REALLOCARRAY 1\n#define _Z_NEED_STRL 1\n#define _Z_SYSCALL_SELECT 1\n#define _Z_HAS_MKDTEMP 1\n#endif\n' \
    > "$S/include/zakalwe/config.h"
  echo '#include <zakalwe/ztree.h>' > "$S/include/zakalwe/tree.h"
  for f in array base bitfield endianess file input math mem norm_inv_table_65536 random string str_array time unix-support; do
    $1 $3 -D_GNU_SOURCE -I"$S/include" -c "libzakalwe/$f.c" -o "libzakalwe/tp-build/$f.o"
  done
  $2 rcs "$S/lib/libzakalwe.a" libzakalwe/tp-build/*.o
  $1 $3 -Ibencodetools/include -c bencodetools/bencode.c -o bencodetools/tp-bencode.o
  $2 rcs "$S/lib/libbencodetools.a" bencodetools/tp-bencode.o
  cp bencodetools/include/bencodetools/*.h "$S/include/bencodetools/"
  # Its configure asks the compiler for --version, which the zig wrappers don't answer.
  printf '#!/bin/sh\n[ "$1" = --version ] && echo cc && exit 0\nexec %s "$@"\n' "$(command -v "$1")" > "$S/cc"
  chmod +x "$S/cc"
  cp -r uade uade-build
  # With the prefixes given, configure doesn't look for the (shared) libraries.
  (cd uade-build && ./configure --prefix="$PREFIX" --bencode-tools-prefix="$S" --libzakalwe-prefix="$S" \
      --target-cc="$S/cc" --target-ar="$(command -v "$2")" --no-debug --without-uade123 \
      --without-uadesimple --without-uadefs --without-write-audio >/dev/null \
    && make -j"$JOBS" >/dev/null)
  cp uade-build/src/frontends/libuade/libuade.a "$S/lib/libzakalwe.a" "$S/lib/libbencodetools.a" "$PREFIX/lib/"
  mkdir -p "$PREFIX/include/uade" "$PREFIX/share/uade"
  cp -r "$S/include/zakalwe" "$S/include/bencodetools" "$PREFIX/include/"
  cp uade-build/src/frontends/include/uade/uade.h uade-build/src/frontends/include/uade/options.h \
     uade-build/src/frontends/include/uade/uadeconfstructure.h "$PREFIX/include/uade/"
  # What the app folder needs at run time.
  cp -r uade-build/src/uadecore uade-build/players uade-build/amigasrc/score/score uade-build/uaerc \
     uade-build/eagleplayer.conf uade-build/uade.conf "$PREFIX/share/uade/"
}

if [ "${TP_HOST_EXTRAS:-0}" = 1 ]; then
  build_extras gcc g++ ar -O2
  exit 0
fi
build_extras "$HOST-gcc" "$HOST-g++" "$HOST-ar" "$ARCH_FLAGS"

# libopenmpt: MOD, XM, S3M, IT, MPTM and ~40 other tracker formats.
if [ ! -f "$PREFIX/lib/libopenmpt.a" ]; then
  [ -d openmpt ] || git clone -q --depth 1 -b "$OPENMPT_TAG" https://github.com/OpenMPT/openmpt openmpt
  # Flags go in the environment: on the make command line they would replace
  # the Makefile's own include paths instead of adding to them.
  CFLAGS="$ARCH_FLAGS" CXXFLAGS="$ARCH_FLAGS" make -C openmpt -j"$JOBS" CONFIG=gcc \
    CC="$HOST-gcc" CXX="$HOST-g++" LD="$HOST-g++" AR="$HOST-ar" \
    STATIC_LIB=1 SHARED_LIB=0 EXAMPLES=0 OPENMPT123=0 TEST=0 \
    NO_ZLIB=1 NO_MPG123=1 NO_OGG=1 NO_VORBIS=1 NO_VORBISFILE=1 \
    NO_PORTAUDIO=1 NO_PORTAUDIOCPP=1 NO_PULSEAUDIO=1 NO_SDL2=1 \
    NO_SNDFILE=1 NO_FLAC=1 \
    bin/libopenmpt.a
  cp openmpt/bin/libopenmpt.a "$PREFIX/lib/"
  mkdir -p "$PREFIX/include/libopenmpt"
  cp openmpt/libopenmpt/libopenmpt.h openmpt/libopenmpt/libopenmpt_config.h \
     openmpt/libopenmpt/libopenmpt_version.h "$PREFIX/include/libopenmpt/"
fi

# Game_Music_Emu: NSF, SPC, GBS, VGM, HES, KSS, AY, SAP, GYM.
if [ ! -f "$PREFIX/lib/libgme.a" ]; then
  [ -d game-music-emu ] || git clone -q --depth 1 -b "$GME_TAG" https://github.com/libgme/game-music-emu
  cmake -S game-music-emu -B gme-build -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=$CPU \
    -DCMAKE_C_COMPILER="$HOST-gcc" -DCMAKE_CXX_COMPILER="$HOST-g++" \
    -DCMAKE_C_FLAGS="$ARCH_FLAGS" -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
    -DBUILD_SHARED_LIBS=OFF -DENABLE_UBSAN=OFF -DGME_ZLIB=OFF -DGME_BUILD_EXAMPLES=OFF \
    -DGME_BUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX="$PREFIX" >/dev/null
  cmake --build gme-build -j"$JOBS"
  cmake --install gme-build >/dev/null
fi

# libsidplayfp: C64 SID, with both the reSIDfp and the older, lighter reSID engines.
if [ ! -f "$PREFIX/lib/libsidplayfp.a" ]; then
  T=libsidplayfp-$SIDPLAYFP_VER
  [ -d "$T" ] || { curl -sSfL -o "$T.tar.gz" \
      "https://github.com/libsidplayfp/libsidplayfp/releases/download/v$SIDPLAYFP_VER/$T.tar.gz" \
      && tar xzf "$T.tar.gz"; }
  (cd "$T" && ./configure --host=$HOST --prefix="$PREFIX" --disable-shared --enable-static \
      --without-gcrypt --without-exsid --without-usbsid --disable-hardsid \
      CFLAGS="$ARCH_FLAGS" CXXFLAGS="$ARCH_FLAGS" >/dev/null \
    && make -j"$JOBS" >/dev/null && make install >/dev/null)
fi

# SQLite for the library database. The amalgamation is generated from the
# source tree with the jimsh that SQLite's build bundles, so no Tcl is needed.
if [ ! -f "$PREFIX/lib/libsqlite3.a" ]; then
  [ -d sqlite ] || git clone -q --depth 1 -b "$SQLITE_TAG" https://github.com/sqlite/sqlite sqlite
  mkdir -p sqlite-amalg
  (cd sqlite-amalg && [ -f sqlite3.c ] || { ../sqlite/configure >/dev/null && make sqlite3.c >/dev/null; })
  $HOST-gcc $ARCH_FLAGS -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 \
    -c sqlite-amalg/sqlite3.c -o sqlite-amalg/sqlite3.o
  $HOST-ar rcs "$PREFIX/lib/libsqlite3.a" sqlite-amalg/sqlite3.o
  cp sqlite-amalg/sqlite3.h "$PREFIX/include/"
fi

fetch_tar() {  # url, sha256, file
  [ -f "$3" ] || curl -sSfL -o "$3" "$1"
  echo "$2  $3" | sha256sum -c - >/dev/null
  tar xzf "$3"
}
# SDL2: headers, and a stub library to link against that names every SDL
# function and does nothing. The device's own SDL2 is used at run time,
# because only that one has TrimUI's display driver.
if [ ! -f "$PREFIX/lib/libSDL2.so" ]; then
  T=SDL2-$SDL2_VER
  fetch_tar "https://github.com/libsdl-org/SDL/releases/download/release-$SDL2_VER/$T.tar.gz" "$SDL2_SHA" "$T.tar.gz"
  mkdir -p "$PREFIX/include/SDL2"
  cp "$T"/include/*.h "$PREFIX/include/SDL2/"
  sed -n 's/^#define \(SDL_[A-Za-z0-9_]*\) \1_REAL$/void \1(void) {}/p' "$T/src/dynapi/SDL_dynapi_overrides.h" \
    | grep -v 'SDL_DYNAPI_entry' > sdl2-stub.c
  $HOST-gcc -shared -fPIC -Wl,-soname,libSDL2-2.0.so.0 -w -fno-builtin -o "$PREFIX/lib/libSDL2.so" sdl2-stub.c
fi
# SDL2_ttf and the FreeType it bundles, static, without HarfBuzz.
if [ ! -f "$PREFIX/lib/libSDL2_ttf.a" ]; then
  T=SDL2_ttf-$SDL2_TTF_VER
  fetch_tar "https://github.com/libsdl-org/SDL_ttf/releases/download/release-$SDL2_TTF_VER/$T.tar.gz" "$SDL2_TTF_SHA" "$T.tar.gz"
  cmake -S "$T/external/freetype" -B ft-build -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=$CPU \
    -DCMAKE_C_COMPILER="$HOST-gcc" -DCMAKE_AR="$(command -v $HOST-ar)" -DBUILD_SHARED_LIBS=OFF \
    -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON \
    -DFT_DISABLE_BROTLI=ON -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib >/dev/null
  cmake --build ft-build -j"$JOBS" >/dev/null
  cmake --install ft-build >/dev/null
  $HOST-gcc $ARCH_FLAGS -w -DTTF_USE_HARFBUZZ=0 -I"$PREFIX/include/SDL2" -I"$PREFIX/include/freetype2" \
    -c "$T/SDL_ttf.c" -o SDL_ttf.o
  $HOST-ar rcs "$PREFIX/lib/libSDL2_ttf.a" SDL_ttf.o
  cp "$T/SDL_ttf.h" "$PREFIX/include/SDL2/"
fi

ls -la "$PREFIX/lib"
