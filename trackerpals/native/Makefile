CXX ?= g++
CXXFLAGS ?= -O2 -fPIC -Wall -Wextra -std=c++17
SID_CFLAGS := $(shell pkg-config --cflags libsidplayfp)
SID_LIBS := $(shell pkg-config --libs libsidplayfp)

all: libtpsid.so

libtpsid.so: sidshim.cpp
	$(CXX) $(CXXFLAGS) $(SID_CFLAGS) -shared -o $@ $< $(SID_LIBS)

clean:
	rm -f libtpsid.so

.PHONY: all clean
