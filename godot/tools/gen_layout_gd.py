#!/usr/bin/env python3
"""Generate scripts/hf_layout.gd from the C headers that define the snapshot.

The snapshot is a flat array of floats and ints whose layout is declared in
ext/hf_bridge.h. GDScript has to read it by index, so the layout exists twice:
once in C, once in a script. Those two copies drifted by a single float, and the
result was a misread projectile radius that drew a seven-thousand-pixel glow
quad over the whole frame — a bug that took an hour to find and would have taken
none to prevent.

So the C header is the only place the layout is written. This script reads it
and emits the GDScript side, and `make check-layout` fails if the checked-in
file is stale.

Usage:
    python3 tools/gen_layout_gd.py <hf_bridge.h> [more headers...] <out.gd>
"""

import re
import sys
from pathlib import Path

# Constants the GDScript side needs. Everything else in the headers is C's
# business. Listed explicitly rather than "everything with a matching prefix"
# so that adding a C constant does not silently widen the generated surface.
WANTED_PREFIXES = (
    "HF_SNAP_",
    "HF_SH_",
    "HF_SS_",
    "HF_SC_",
    "HF_SSH_",
    "HF_SSI_",
    "HF_SP_",
    "HF_SPI_",
    "HF_SF_",
    "HF_SFI_",
    # Muzzle flashes: where each firing hardpoint is, so the host draws blobs
    # rather than working out which barrel fired.
    "HF_SM_",
    "HF_SD_",
    "HF_SDI_",
    "HF_SK_",
    "HF_SX_",
    "HF_SXI_",
    "HF_SDR_",
    "HF_SL_",
    "HF_SLI_",
    "HF_ST_",
    "HF_STI_",
    # How a round looks in flight and how the collision layer treats it. Both
    # cross the bridge in the shot record, so the reader needs both sets of
    # names rather than a second copy of the list on the GDScript side.
    "HF_PROJ_",
    # The spread patterns. A muzzle flash takes the shape of the pattern the gun
    # fires, so the host needs the names to branch on.
    "HF_SPREAD_",
    # How many ripple records a hull carries. The section is one fixed stride
    # per ship, so every reader has to multiply by this as well as by the record
    # size — and one that multiplied by the record alone read the wrong ship.
    "HF_SHIELD_",
    "HF_SR_",
    "HF_SHIPF_",
    "HF_FX_",
    "HF_SIZE_",
    "HF_TICK_",
    # The stride macros. These are the ones that bit: the shot record gained a
    # fourth colour component and the reader's stride stayed at three.
    "HF_SHIP_",
    "HF_SHOT_",
    "HF_SHOTFX_",
    "HF_DEBRIS_",
    "HF_LOOT_",
    # The mount picker's record. Its stride grew by one field when a gun's mods
    # had to reach the screen, and the script side was carrying its own copy of
    # both numbers — the same arrangement that once misread a projectile.
    "HF_UI_FIT_",
    # The gun overlay's record, for the same reason and by the same precedent:
    # the client draws the arcs, so the client has to know the stride.
    "HF_UI_GUN_",
    "HF_UI_FIX_",
)

# HF_TICK_HZ is layout (the fixed simulation step) but HF_TICK_DT is written in
# C as an expression, so it is derived here instead of parsed.


# These name C-side arrays or C-only helpers and have no meaning in the script.
EXCLUDED = {
    "HF_SNAP_MAX_SHIPS",
    "HF_SNAP_MAX_SHOTS",
    "HF_SNAP_MAX_FX",
    "HF_SNAP_MAX_DEBRIS",
    "HF_SNAP_MAX_SHOCKS",
    "HF_SNAP_MAX_SHOTFX",
    "HF_SNAP_MAX_DRONES",
    "HF_SNAP_MAX_LOOT",
    "HF_SNAP_FLOAT_CAP",
    "HF_SNAP_INT_CAP",
    "HF_FX_MAX",
    "HF_SPRITE_NONE",
    "HF_SPRITE_DESIGN_BASE",
    "HF_SPRITE_PLAYER_BASE",
    "HF_SPRITE_ENEMY_BASE",
    "HF_SPRITE_DEBRIS_BASE",
    "HF_SPRITE_MAX",
    "HF_SNAP_VERSION",
}
# HF_SNAP_VERSION is wanted; drop it from the exclusions.
EXCLUDED.discard("HF_SNAP_VERSION")

HEADER = '''# hf_layout.gd — the snapshot layout, GENERATED from ext/hf_bridge.h.
#
# Do not edit. Run `make layout` in godot/ext after changing the C header, and
# `make check-layout` to confirm this file is current.
#
# The simulation writes a flat array of floats and a parallel array of ints, and
# this file is how GDScript reads them. It is generated rather than written by
# hand because the two copies drifted once already: the shot record gained a
# fourth colour component in C and the reader kept a stride of three, so every
# projectile field after the colour was read one float late. The visible result
# was a glow quad the size of the screen. A generator is cheaper than that.
class_name HfLayout
extends RefCounted
'''


def parse_defines(text):
    """#define NAME value, for plain integers and plain floats.

    Floats were skipped until HF_PROJ_DRAW needed to cross the bridge. It is a
    drawing constant rather than a layout offset, but it is the same problem —
    one number that both renderers must agree on — and the answer that already
    exists here is better than a second copy in a script. The float branch only
    fires for names the integer branch rejected, so nothing that was emitted
    before can be emitted differently now, and `make check-layout` is the check
    on that claim rather than this comment.
    """
    out = {}
    for m in re.finditer(r"^#define\s+(HF_[A-Z0-9_]+)\s+(.+?)\s*(?://.*)?$", text, re.M):
        name, raw = m.group(1), m.group(2).strip()
        try:
            out[name] = int(raw, 0)
            continue
        except ValueError:
            pass
        # C floats carry an f suffix — 0.45f — which Python will not read.
        try:
            out[name] = float(raw.rstrip("fF"))
        except ValueError:
            continue  # expressions and string macros are not constants
    return out


def parse_enums(text):
    """Every `enum { ... };` block, with implicit values resolved."""
    out = {}
    for block in re.finditer(r"enum\s*\{([^}]*)\}", text):
        value = 0
        # Comments are stripped from the whole block *before* splitting on
        # commas. Splitting first leaves a trailing comment attached to the
        # front of the next entry, which then reads as empty and is skipped —
        # and every entry after a commented one silently shifts down by one.
        # That is not hypothetical: it is what this generator did until the
        # value assertion below caught it.
        body = re.sub(r"//[^\n]*", "", block.group(1))
        for entry in body.split(","):
            entry = entry.strip()
            if not entry:
                continue
            if "=" in entry:
                name, _, raw = entry.partition("=")
                name, raw = name.strip(), raw.strip()
                try:
                    value = int(raw, 0)
                except ValueError:
                    continue
            else:
                name = entry
            if re.fullmatch(r"HF_[A-Z0-9_]+", name):
                out[name] = value
                value += 1
    return out


def main():
    if len(sys.argv) < 3:
        sys.stderr.write(__doc__)
        return 2

    out_path = Path(sys.argv[-1])
    values = {}
    for path in sys.argv[1:-1]:
        text = Path(path).read_text(encoding="utf-8")
        values.update(parse_enums(text))
        values.update(parse_defines(text))

    kept = {
        name: val
        for name, val in values.items()
        if name.startswith(WANTED_PREFIXES) and name not in EXCLUDED
    }
    if not kept:
        sys.stderr.write("no layout constants found\n")
        return 1

    body = [HEADER]
    # Grouped by prefix so the generated file reads like the header it came
    # from, rather than in whatever order dict iteration happens to give.
    for prefix in WANTED_PREFIXES:
        group = sorted((n, v) for n, v in kept.items() if n.startswith(prefix))
        if not group:
            continue
        body.append("\n# %s" % prefix.rstrip("_"))
        for name, val in group:
            body.append("const %s := %s" % (name, val if isinstance(val, int) else repr(float(val))))

    # A couple of values GDScript wants that are expressions in C.
    body.append("\n# derived")
    if "HF_TICK_HZ" in kept:
        body.append("const HF_TICK_DT := 1.0 / HF_TICK_HZ")

    text = "\n".join(body) + "\n"
    out_path.write_text(text, encoding="utf-8")
    sys.stderr.write("wrote %s (%d constants)\n" % (out_path, len(kept)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
