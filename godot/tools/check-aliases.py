#!/usr/bin/env python3
"""check-aliases.py — every snapshot field the layout declares must be reachable.

The layout is generated from the C header into `hf_layout.gd`, and `battle.gd`
re-exports each of its constants under a shorter name for the rest of the game:
`HF_SSH_FUSE` becomes `SH_FUSE`, `HF_SSH_MANOEUVRE` becomes `SH_MANOEUVRE`. Two
steps, and nothing checked that the second one happened.

So when `HF_SSH_MANOEUVRE` was added to the header and the layout was
regenerated, `draw_layer.gd` referenced `HulkfallBattle.SH_MANOEUVRE` — which did
not exist. That is not a missing constant in a quiet corner. GDScript refuses to
parse the whole file, `set_script` fails, every layer comes back with no script,
and the battle spends forty-five seconds reporting nil for its own nodes: two
hundred and thirty thousand lines of consequences with the cause on line nine.

Two directions, and both are the same failure. A name the scripts use and
battle.gd does not declare, and an alias pointing at a layout constant that a
regenerated layout has renamed. Only names that are actually used are checked:
a field the renderer never reads needs no alias, and demanding one for every
field makes the check cry wolf on a tree that works.

    godot/tools/check-aliases.py

Exits 0, or 1 with the missing names.
"""

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = os.path.join(HERE, "..", "scripts")


def constants(path, prefix):
    names = set()
    for line in open(path):
        m = re.match(r"const\s+(\w+)\s*:=", line)
        if m and m.group(1).startswith(prefix):
            names.add(m.group(1))
    return names


def referenced(root, pattern):
    """Every name matching `pattern` used anywhere under `root`, with its file."""
    out = {}
    for dirpath, _, files in os.walk(root):
        for f in files:
            if not f.endswith(".gd"):
                continue
            p = os.path.join(dirpath, f)
            for i, line in enumerate(open(p), 1):
                for m in re.finditer(pattern, line):
                    out.setdefault(m.group(1), "%s:%d" % (os.path.relpath(p, root), i))
    return out


def main():
    scripts = SCRIPTS
    layout = constants(os.path.join(scripts, "hf_layout.gd"), "HF_SSH_")
    battle = constants(os.path.join(scripts, "battle.gd"), "SH_")
    if not layout:
        print("check-aliases: no HF_SSH_ constants found; is the layout generated?")
        return 1

    bad = 0

    # A name the game uses and battle.gd does not declare. This is the one that
    # happened: draw_layer.gd asked for HulkfallBattle.SH_MANOEUVRE, GDScript
    # refused to parse the whole file, and the battle spent forty-five seconds
    # reporting nil for its own nodes.
    for name, where in sorted(referenced(scripts, r"HulkfallBattle\.(SH_\w+)").items()):
        if name not in battle:
            print("check-aliases: %s uses HulkfallBattle.%s, which battle.gd does not declare" %
                  (where, name))
            bad += 1

    # An alias pointing at a layout constant that is not there, which is what a
    # regenerated layout leaves behind when a field is renamed in the header.
    for name, where in sorted(referenced(scripts, r"\bL\.(HF_SSH_\w+)").items()):
        if name not in layout:
            print("check-aliases: %s uses L.%s, which hf_layout.gd does not declare" % (where, name))
            bad += 1

    if bad:
        print("check-aliases: %d broken reference(s); the script that names them will not parse" % bad)
        return 1

    print("aliases: every SH_* the game names is declared, and every L.HF_SSH_* it names exists")
    return 0


if __name__ == "__main__":
    sys.exit(main())
