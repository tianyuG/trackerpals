#!/bin/sh
# Cross-compiles the playback libraries for the Miyoo Mini (Plus) as static
# libraries. Needs the Miyoo Mini toolchain on PATH (see ../README.md).
#
#   miyoo/deps/build-deps.sh [build dir] [install prefix]
set -eu

OPENMPT_TAG=libopenmpt-0.8.10
GME_TAG=0.6.4
SIDPLAYFP_VER=2.16.1

HOST=arm-linux-gnueabihf
BUILD=$(realpath -m "${1:-$(dirname "$0")/../build/deps-src}")
PREFIX=$(realpath -m "${2:-$(dirname "$0")/../build/deps}")
JOBS=$(nproc 2>/dev/null || echo 4)
# Cortex-A7 with NEON and hard float, the SSD202D's CPU.
ARCH_FLAGS="-marm -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -O2"

mkdir -p "$BUILD" "$PREFIX/lib" "$PREFIX/include"
cd "$BUILD"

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
    -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm \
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

ls -la "$PREFIX/lib"
