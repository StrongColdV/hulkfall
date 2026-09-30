# hulkfall — top-down roguelite in the visual language of StarSector,
# with Vampire-Survivors combat and a real ship-destruction model.
#
#   make            build ./hulkfall
#   make run        build and play
#   make setup      fetch the Godot engine, which a fresh clone does not have
#   make shot       render a deterministic headless frame into shots/
#   make test       run the invariant self-tests
#   make bench      measure tick cost under load
#   make bench-split  and break one hit down into artwork versus logic
#   make clean
#
# Dependencies: SDL3 and zlib. Nothing else — the PNG writer, the bitmap
# font and the sprite baking all live in src/engine/.
#
# SDL3_image and SDL3_ttf are deliberately NOT required: only sdl3 is
# installed here, and a hand-authored bitmap font is closer to the crisp
# amber HUD this game is imitating anyway.

CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
LDFLAGS ?=

# Includes are rooted at src/, so headers are spelled engine/... and game/...
# from anywhere in the tree.
CPPFLAGS += -Isrc

TARGET  := hulkfall

# Discovered rather than listed: a new module should never be silently left
# out of the build. That mistake shows up as an undefined symbol if you are
# lucky, and as a feature that quietly does nothing if you are not.
SRC := $(wildcard src/*.c) $(wildcard src/engine/*.c) $(wildcard src/game/*.c)

OBJ := $(SRC:.c=.o)
HDR := $(wildcard src/engine/*.h) $(wildcard src/game/*.h)

PKG_CFLAGS := $(shell pkg-config --cflags sdl3 zlib 2>/dev/null)
PKG_LIBS   := $(shell pkg-config --libs sdl3 zlib 2>/dev/null)
ifneq ($(strip $(PKG_LIBS)),)
  LDLIBS := $(PKG_LIBS) -lm
else
  LDLIBS := -lSDL3 -lz -lm
endif
CFLAGS += $(PKG_CFLAGS)

.PHONY: all setup run shot test bench clean shots hulls check-hulls

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

%.o: %.c $(HDR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

run: $(TARGET)
	./$(TARGET)

# A fresh clone has no Godot. The engine is 140 MB, downloaded rather than
# built, and `.gitignore` keeps it out of every commit — so a checkout is one
# command short of runnable, and this is that command. It checks the archive and
# the unpacked engine against pinned hashes instead of trusting the network.
# See tools/fetch-engine.sh for where those pins came from.
setup:
	@tools/fetch-engine.sh

# A deterministic frame: same seed always renders the same image.
SEED ?= 7
SIM  ?= 6
shot: $(TARGET)
	@mkdir -p shots
	./$(TARGET) --shot shots/dev.png --sim $(SIM) --seed $(SEED)
	@magick shots/dev.png shots/dev.png 2>/dev/null || true
	@ls -la shots/dev.png

# The hulls traced from drawings. `make hulls` rewrites the generated include,
# `make check-hulls` fails the build when it is stale — the same pair, for the
# same reason, as the snapshot layout in godot/ext.
HULLDIR := assets/hulls
HULLINC := src/game/hull_art_data.inc src/game/hull_art_rows.inc
HULLSRC := $(wildcard $(HULLDIR)/*.png) $(wildcard $(HULLDIR)/*.txt)

hulls:
	@python3 tools/trace-hull.py $(HULLDIR)

check-hulls:
	@python3 tools/trace-hull.py $(HULLDIR) --check

# ship.c includes the generated file, so a redraw has to rebuild it.
src/game/ship.o: $(HULLINC)
godot/ext/build/game/ship.o: $(HULLINC)

$(HULLINC): $(HULLSRC)
	@python3 tools/trace-hull.py $(HULLDIR)

test: $(TARGET)
	./$(TARGET) --selftest

bench: $(TARGET)
	./$(TARGET) --bench

# Where a hit's time goes. A separate build because the counters sit in the
# damage path: compiled out by default, so the shipped binary pays nothing for
# them and cannot drift.
#
# The number this exists to split is `one hit`. It reads like a property of the
# destruction model and is mostly a property of the rasteriser, and the
# difference decides whether the model is expensive or the software renderer is.
#
# Rebuilds clean at the end, and that is not tidiness. Make sees the profiling
# objects as up to date, so a later plain `make` would keep the instrumented
# binary and quietly report instrumented numbers — with the timers inside the
# very path being measured.
bench-split:
	$(MAKE) clean
	$(MAKE) CFLAGS="-std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -DHF_PROFILE"
	./$(TARGET) --bench
	@$(MAKE) clean >/dev/null && $(MAKE) >/dev/null
	@echo "  (rebuilt without the counters)"

.PHONY: bench-split

clean:
	rm -f $(OBJ) $(TARGET)
