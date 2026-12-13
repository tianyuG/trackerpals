# TrackerPals for the Miyoo Mini (Plus) running Onion.
#
#   make deps            cross-compile libopenmpt, Game_Music_Emu, libsidplayfp
#   make                 build build/tpbench for the device
#   make app             build and assemble build/App/TrackerPalsBench
#   make zip             ...and zip it as build/TrackerPalsBench.zip
#   make desktop         build build/tpbench-desktop against the host's SDL 1.2
#
# The device build expects the Miyoo Mini toolchain's bin folder on PATH
# (see README.md).

CROSS   ?= arm-linux-gnueabihf-
CXX_DEV  = $(CROSS)g++
STRIP    = $(CROSS)strip
BUILD   ?= build
DEPS    ?= $(BUILD)/deps

SRC      = src/tpbench.cpp src/engines.cpp src/audio_out.cpp
HDR      = $(wildcard src/*.h)
ARCH     = -marm -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wno-deprecated-declarations -Wno-psabi
APPNAME  = TrackerPalsBench
APPDIR   = $(BUILD)/App/$(APPNAME)

all: $(BUILD)/tpbench

deps: $(DEPS)/lib/libopenmpt.a

$(DEPS)/lib/libopenmpt.a:
	deps/build-deps.sh $(BUILD)/deps-src $(DEPS)

# The playback libraries and libstdc++ are linked in statically; SDL 1.2 and
# the MI_* libraries come from the device (Onion's library folders).
$(BUILD)/tpbench: $(SRC) $(HDR) $(DEPS)/lib/libopenmpt.a
	@mkdir -p $(BUILD)
	$(CXX_DEV) $(CXXFLAGS) $(ARCH) -DTP_HAVE_MIAO -I$(DEPS)/include -o $@ $(SRC) \
	  -L$(DEPS)/lib -lopenmpt -lsidplayfp -lgme \
	  -lSDL -lmi_ao -lmi_sys -lmi_common -lpthread -lm \
	  -static-libstdc++ -static-libgcc
	$(STRIP) $@

app: $(BUILD)/tpbench
	mkdir -p $(APPDIR)
	cp -r app/$(APPNAME)/. $(APPDIR)/
	cp $(BUILD)/tpbench $(APPDIR)/
	chmod +x $(APPDIR)/launch.sh $(APPDIR)/tpbench

zip: app
	cd $(BUILD) && zip -qr $(APPNAME).zip App

# Desktop build for trying the UI and engines without the device. Needs
# libsdl1.2-dev plus libopenmpt-dev, libgme-dev and libsidplayfp-dev.
desktop: $(BUILD)/tpbench-desktop

$(BUILD)/tpbench-desktop: $(SRC) $(HDR)
	@mkdir -p $(BUILD)
	g++ $(CXXFLAGS) -o $@ $(SRC) $$(pkg-config --cflags --libs libopenmpt libgme libsidplayfp sdl) -lpthread

.PHONY: all deps app zip desktop
