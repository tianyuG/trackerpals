# TrackerPals for the TrimUI Brick Pro (stock firmware).
#
#   make trimui       cross-compile the player and zip it as build/TrackerPals-BrickPro.zip
#   make trimui-deps  only the playback libraries
#   make desktop      build it against the host's libraries, for trying the UI
#
# The cross-compiler is Zig: `pip install ziglang==0.14.1`, plus
# binutils-aarch64-linux-gnu. SDL2 comes from the device, everything else is
# linked in statically. UADE's helper and players go in a uade folder beside it.

BUILD    ?= build
HOSTDEPS ?= $(BUILD)/host-deps

ENGINES  = src/engines.cpp src/md5.cpp
PLAYER   = src/main.cpp src/ui.cpp src/screens.cpp src/gfx.cpp src/player.cpp src/library.cpp src/vfs.cpp src/m3u.cpp src/db.cpp src/audio_out.cpp src/isf.cpp src/visualizer.cpp src/search.cpp src/keyboard.cpp src/power.cpp src/recorder.cpp
HDR      = $(wildcard src/*.h)
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wno-deprecated-declarations -Wno-psabi

TU       = $(BUILD)/trimui
TU_DEPS  = $(TU)/deps
TU_CXX   = deps/zig/aarch64-linux-gnu-g++
TU_LIBS  = -L$(TU_DEPS)/lib -lopenmpt -lsidplayfp -lgme -lhvl -lstsound -luade -lbencodetools -lzakalwe -lminiz -lsqlite3 \
           -lSDL2_ttf -lfreetype -lSDL2 -lpthread -ldl -lm
TU_APP   = $(TU)/Apps/TrackerPals

# SHADER_FONTS=folder adds fonts for the scrollers that aren't in the repository.
trimui: $(TU)/trackerpals
	rm -rf $(TU)/Apps && mkdir -p $(TU_APP)
	cp -r app/TrackerPals/. $(TU)/trackerpals $(TU_APP)/
	if [ -n "$(SHADER_FONTS)" ]; then cp $(wildcard $(addprefix $(SHADER_FONTS)/*.,otf ttf bmp txt)) $(TU_APP)/shaders/; fi
	cp -r $(TU_DEPS)/share/uade $(TU_APP)/
	aarch64-linux-gnu-strip $(TU_APP)/uade/uadecore
	chmod +x $(TU_APP)/launch.sh $(TU_APP)/trackerpals
	rm -f $(BUILD)/TrackerPals-BrickPro.zip
	cd $(TU) && zip -qr ../TrackerPals-BrickPro.zip Apps

$(TU)/trackerpals: $(PLAYER) src/pad.cpp $(ENGINES) $(HDR) $(TU_DEPS)/lib/libSDL2_ttf.a
	$(TU_CXX) $(CXXFLAGS) -DTP_TRIMUI -I$(TU_DEPS)/include -I$(TU_DEPS)/include/SDL2 -o $@ \
	  $(PLAYER) src/pad.cpp $(ENGINES) $(TU_LIBS)
	aarch64-linux-gnu-strip $@

trimui-deps: $(TU_DEPS)/lib/libSDL2_ttf.a

$(TU_DEPS)/lib/libSDL2_ttf.a: deps/build-deps.sh
	deps/build-deps.sh $(TU)/deps-src $(TU_DEPS)
	touch $@

# Desktop build, in a 1024x768 window. Needs libsdl2-dev, libsdl2-ttf-dev,
# libsqlite3-dev, libopenmpt-dev, libgme-dev and libsidplayfp-dev.
HOST_PKG = libopenmpt libgme libsidplayfp sqlite3 sdl2 SDL2_ttf
desktop: $(BUILD)/trackerpals-desktop

$(HOSTDEPS)/lib/libminiz.a: deps/build-deps.sh
	TP_HOST_EXTRAS=1 deps/build-deps.sh $(BUILD)/host-deps-src $(HOSTDEPS)
	touch $@

$(BUILD)/trackerpals-desktop: $(PLAYER) $(ENGINES) $(HDR) $(HOSTDEPS)/lib/libminiz.a
	g++ $(CXXFLAGS) -I$(HOSTDEPS)/include $$(pkg-config --cflags $(HOST_PKG)) -o $@ $(PLAYER) $(ENGINES) \
	  -L$(HOSTDEPS)/lib -lhvl -lstsound -luade -lbencodetools -lzakalwe -lminiz $$(pkg-config --libs $(HOST_PKG)) -lpthread
	cp -r $(HOSTDEPS)/share/uade $(BUILD)/

.PHONY: trimui trimui-deps desktop
