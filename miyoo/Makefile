# TrackerPals for the Miyoo Mini (Plus) running Onion.
#
#   make deps       cross-compile the playback libraries and SQLite
#   make            build build/trackerpals and build/tpbench for the device
#   make app        assemble build/App/TrackerPals and build/App/TrackerPalsBench
#   make zip        ...and zip them as build/TrackerPals.zip and build/TrackerPalsBench.zip
#   make desktop    build both against the host's SDL 1.2, for trying the UI
#
# The device build expects the Miyoo Mini toolchain's bin folder on PATH
# (see README.md).

CROSS    ?= arm-linux-gnueabihf-
CXX_DEV   = $(CROSS)g++
STRIP     = $(CROSS)strip
BUILD    ?= build
DEPS     ?= $(BUILD)/deps
HOSTDEPS ?= $(BUILD)/host-deps

ENGINES  = src/engines.cpp src/md5.cpp
PLAYER   = src/main.cpp src/ui.cpp src/screens.cpp src/gfx.cpp src/player.cpp src/library.cpp src/vfs.cpp src/db.cpp src/audio_out.cpp
BENCH    = src/tpbench.cpp src/audio_out.cpp
HDR      = $(wildcard src/*.h)
ARCH     = -marm -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wno-deprecated-declarations -Wno-psabi

# The playback libraries, SQLite and libstdc++ are linked in statically;
# SDL 1.2, SDL_ttf and the MI_* libraries come from the device.
DEV_LIBS = -L$(DEPS)/lib -lopenmpt -lsidplayfp -lgme -lhvl -lstsound -lminiz -lsqlite3 \
           -lSDL -lSDL_ttf -lmi_ao -lmi_sys -lmi_common -lpthread -ldl -lm \
           -static-libstdc++ -static-libgcc
HOST_PKG = libopenmpt libgme libsidplayfp sqlite3 sdl SDL_ttf
HOST_LIBS = -L$(HOSTDEPS)/lib -lhvl -lstsound -lminiz $$(pkg-config --libs $(HOST_PKG)) -lpthread

# Copies from the toolchain, shipped in TrackerPals/lib and used only when
# the device has none (launch.sh puts that folder last on the library path).
FALLBACK_LIBS = libSDL_ttf-2.0.so.0 libfreetype.so.6 libpng16.so.16 libz.so.1

all: $(BUILD)/trackerpals $(BUILD)/tpbench

deps: $(DEPS)/lib/libminiz.a

$(DEPS)/lib/libminiz.a: deps/build-deps.sh
	deps/build-deps.sh $(BUILD)/deps-src $(DEPS)

$(HOSTDEPS)/lib/libminiz.a: deps/build-deps.sh
	TP_HOST_EXTRAS=1 deps/build-deps.sh $(BUILD)/host-deps-src $(HOSTDEPS)

$(BUILD)/trackerpals: $(PLAYER) $(ENGINES) $(HDR) $(DEPS)/lib/libminiz.a
	$(CXX_DEV) $(CXXFLAGS) $(ARCH) -DTP_HAVE_MIAO -DTP_DEVICE -I$(DEPS)/include -o $@ $(PLAYER) $(ENGINES) $(DEV_LIBS)
	$(STRIP) $@

$(BUILD)/tpbench: $(BENCH) $(ENGINES) $(HDR) $(DEPS)/lib/libminiz.a
	$(CXX_DEV) $(CXXFLAGS) $(ARCH) -DTP_HAVE_MIAO -DTP_DEVICE -I$(DEPS)/include -o $@ $(BENCH) $(ENGINES) $(DEV_LIBS)
	$(STRIP) $@

app: $(BUILD)/trackerpals $(BUILD)/tpbench
	mkdir -p $(BUILD)/App/TrackerPals $(BUILD)/App/TrackerPalsBench
	cp -r app/TrackerPals/. $(BUILD)/App/TrackerPals/
	cp $(BUILD)/trackerpals $(BUILD)/App/TrackerPals/
	mkdir -p $(BUILD)/App/TrackerPals/lib
	SR=$$($(CXX_DEV) -print-sysroot)/usr/lib; \
	for l in $(FALLBACK_LIBS); do cp -L $$SR/$$l $(BUILD)/App/TrackerPals/lib/; done
	cp -r app/TrackerPalsBench/. $(BUILD)/App/TrackerPalsBench/
	cp $(BUILD)/tpbench $(BUILD)/App/TrackerPalsBench/
	chmod +x $(BUILD)/App/*/launch.sh $(BUILD)/App/TrackerPals/trackerpals $(BUILD)/App/TrackerPalsBench/tpbench

zip: app
	cd $(BUILD) && zip -qr TrackerPals.zip App/TrackerPals && zip -qr TrackerPalsBench.zip App/TrackerPalsBench

# Desktop builds for trying the UI and engines without the device. Needs
# libsdl1.2-dev, libsdl-ttf2.0-dev, libsqlite3-dev, libopenmpt-dev,
# libgme-dev and libsidplayfp-dev.
desktop: $(BUILD)/trackerpals-desktop $(BUILD)/tpbench-desktop

$(BUILD)/trackerpals-desktop: $(PLAYER) $(ENGINES) $(HDR) $(HOSTDEPS)/lib/libminiz.a
	g++ $(CXXFLAGS) -I$(HOSTDEPS)/include $$(pkg-config --cflags $(HOST_PKG)) -o $@ $(PLAYER) $(ENGINES) $(HOST_LIBS)

$(BUILD)/tpbench-desktop: $(BENCH) $(ENGINES) $(HDR) $(HOSTDEPS)/lib/libminiz.a
	g++ $(CXXFLAGS) -I$(HOSTDEPS)/include $$(pkg-config --cflags $(HOST_PKG)) -o $@ $(BENCH) $(ENGINES) $(HOST_LIBS)

.PHONY: all deps app zip desktop
