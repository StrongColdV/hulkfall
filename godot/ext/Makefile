# Builds the GDExtension library that Godot loads.
#
#   make            build libhulkfall_godot.so
#   make check      build and run the bridge on its own, without Godot
#   make clean
#
# The simulation is compiled straight into the library rather than linked from
# an archive, because the extension *is* the game.
#
# Objects land in build/, never next to their sources. The standalone game
# builds the same .c files with the same rule, so writing ours into src/ would
# leave the two builds reading each other's object files: the second build would
# find them newer than the sources and link whatever the first one happened to
# have been configured with. That failure looks like a code bug and is not one.
#
# main.c is excluded — it owns a main() and a command line, and neither belongs
# inside a library Godot is going to dlopen.

CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
LDFLAGS ?=

HFSRC     := ../../src
CPPFLAGS  += -I. -I$(HFSRC)

PKG_CFLAGS := $(shell pkg-config --cflags sdl3 zlib 2>/dev/null)
PKG_LIBS   := $(shell pkg-config --libs sdl3 zlib 2>/dev/null)
ifeq ($(strip $(PKG_LIBS)),)
  PKG_LIBS := -lSDL3 -lz
endif
CFLAGS += $(PKG_CFLAGS) -fPIC
LDLIBS := $(PKG_LIBS) -lm

TARGET := libhulkfall_godot.so
BUILD  := build

GAME_SRC := $(filter-out $(HFSRC)/main.c,$(wildcard $(HFSRC)/*.c) $(wildcard $(HFSRC)/engine/*.c) $(wildcard $(HFSRC)/game/*.c))
OUR_SRC  := hf_ext.c hf_bridge.c
OBJ      := $(patsubst $(HFSRC)/%.c,$(BUILD)/%.o,$(GAME_SRC)) $(patsubst %.c,$(BUILD)/%.o,$(OUR_SRC))
HDR      := $(wildcard $(HFSRC)/engine/*.h) $(wildcard $(HFSRC)/game/*.h) hf_bridge.h hf_ext_api.h gdextension_interface.h

.PHONY: all check check-layout check-aliases layout clean

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) -shared $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

# Separate rules per source tree. A single `$(BUILD)/%.o: %.c` pattern would
# also match `build/../../src/x.o`, whose stem escapes BUILD and writes straight
# back into the main tree — the exact collision this layout exists to prevent.
$(BUILD)/engine/%.o: $(HFSRC)/engine/%.c $(HDR)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/game/%.o: $(HFSRC)/game/%.c $(HDR)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/%.o: %.c $(HDR)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

# The bridge is deliberately free of Godot types, so it can be built and
# exercised as an ordinary program. That is what makes the port testable
# without a window, a GPU or an editor — and it is how a mistake gets attributed
# to the right side of the seam.
check: check-layout check-aliases hf_bridge_check
	./hf_bridge_check

# The layout is generated and then re-exported by battle.gd under shorter names,
# and nothing checked the second step. A name the scripts use and battle.gd does
# not declare is not a missing constant: GDScript refuses to parse the whole
# file, every layer loses its script, and the failure reads as the battle
# reporting nil for its own nodes on every frame.
check-aliases:
	@python3 ../tools/check-aliases.py

hf_bridge_check: hf_bridge_check.c hf_bridge.c $(GAME_SRC) $(HDR)
	$(CC) $(CPPFLAGS) -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -o $@ hf_bridge_check.c hf_bridge.c \
		$(GAME_SRC) $(PKG_CFLAGS) $(PKG_LIBS) -lm

# The snapshot layout exists in C and in GDScript, and the two drifted once:
# a record gained a fourth colour component in C while the reader kept a stride
# of three, so every field after the colour was read one float late. The script
# side is generated from the header now, and this target fails the build when
# the checked-in copy is stale.
LAYOUT      := ../scripts/hf_layout.gd
LAYOUT_DEPS := hf_bridge.h $(HFSRC)/engine/core.h $(HFSRC)/game/fx.h $(HFSRC)/game/ship.h \
               $(HFSRC)/game/projectile.h $(HFSRC)/game/weapons.h \
               $(HFSRC)/game/damage.h

layout:
	# The generator writes a copy into $(BUILD) for the staleness check, and
	# $(BUILD) sits inside the Godot project — so Godot parses it, finds a second
	# `class_name HfLayout`, and twelve of eighteen scripts stop parsing. That
	# only showed up when an export made Godot walk the whole project. One
	# .gdignore keeps the build tree out of the project's script scan.
	@mkdir -p $(BUILD) && touch $(BUILD)/.gdignore
	python3 ../tools/gen_layout_gd.py $(LAYOUT_DEPS) $(LAYOUT)

# The generated copy is compared from $(BUILD), which a fresh checkout does not
# have yet. The generator then cannot write its scratch file, and the target said
# "hf_layout.gd is out of date" — which is not what happened and is not fixable
# by running `make layout`. `make check` runs this first, before anything has
# been compiled, so the directory has to be made here.
check-layout:
	@mkdir -p $(BUILD) && touch $(BUILD)/.gdignore
	@mkdir -p $(BUILD)
	@python3 ../tools/gen_layout_gd.py $(LAYOUT_DEPS) $(BUILD)/layout.gd 2>/dev/null
	@diff -u $(LAYOUT) $(BUILD)/layout.gd >/dev/null 2>&1 || { \
		echo "scripts/hf_layout.gd is out of date with hf_bridge.h -- run 'make layout'"; \
		diff -u $(LAYOUT) $(BUILD)/layout.gd | head -40; exit 1; }
	@echo "layout: scripts/hf_layout.gd matches hf_bridge.h"

clean:
	rm -rf $(BUILD) $(TARGET) hf_bridge_check
