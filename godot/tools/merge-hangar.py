#!/usr/bin/env python3
"""Merges the hangar screen into a Godot tree.

The hangar was developed in a private copy of the tree while other work was
happening in the real one. It is additive on both sides -- no name in it
collides with anything added since -- so it can be applied by anchored
insertion rather than by copying whole files, which is what would otherwise
throw away the other work.

Every anchor is asserted to appear exactly once before anything is written, and
the whole script is a no-op if any assertion fails. That matters: a merge
script that half-applies is worse than one that refuses.

    python3 tools/merge-hangar.py <source-tree> <target-tree> [--dry-run]

`source-tree` is the private copy that has the hangar; `target-tree` is the
Godot project to merge into. Both are project roots, i.e. the directory holding
project.godot.
"""

import argparse
import shutil
import sys
from pathlib import Path


class Merge:
    def __init__(self, target: Path, dry: bool):
        self.target = target
        self.dry = dry
        self.ops = []

    def _plan(self, rel, kind, payload, note):
        self.ops.append((rel, kind, payload, note))

    def apply(self, rel: str, before: str, after: str, note: str) -> None:
        """Replace one literal, asserting it is unique and present."""
        self._plan(rel, "replace", (before, after), note)

    def insert_before(self, rel: str, anchor: str, block: str, note: str) -> None:
        self.apply(rel, anchor, block + anchor, note)

    def append(self, rel: str, block: str, note: str) -> None:
        self._plan(rel, "append", block, note)

    def copy(self, src: Path, rel: str, note: str) -> None:
        self._plan(rel, "copy", src / rel, note)

    def commit(self) -> list:
        """Validate every operation against the tree as it stands, then apply.

        Two phases on purpose. An earlier version of this script applied as it
        went, so the third anchor failing left the first two already written --
        a half-merged tree, which is worse than no merge at all and is exactly
        what the assertion was supposed to prevent.
        """
        cache = {}

        def text_of(rel):
            if rel not in cache:
                cache[rel] = (self.target / rel).read_text(encoding="utf-8")
            return cache[rel]

        problems = []
        for rel, kind, payload, _ in self.ops:
            if kind in ("replace", "append") and rel not in cache:
                if not (self.target / rel).exists():
                    problems.append("%s: does not exist" % rel)
                    continue
                text_of(rel)
            if kind == "replace":
                before = payload[0]
                n = text_of(rel).count(before)
                if n != 1:
                    problems.append("%s: anchor appears %d times, expected 1:\n    %r"
                                    % (rel, n, before[:70]))
            elif kind == "append":
                t = text_of(rel)
                if "between runs" in t and "hf_bridge_meta_state" in t:
                    problems.append("%s: already has the hangar section" % rel)
            elif kind == "copy":
                if not payload.exists():
                    problems.append("%s: source %s is missing" % (rel, payload))
        if problems:
            raise SystemExit("merge-hangar: refusing to merge; nothing was written:\n  " + "\n  ".join(problems))

        changes = []
        for rel, kind, payload, note in self.ops:
            if not self.dry:
                if kind == "replace":
                    t = (self.target / rel).read_text(encoding="utf-8")
                    (self.target / rel).write_text(t.replace(payload[0], payload[1], 1), encoding="utf-8")
                elif kind == "append":
                    t = (self.target / rel).read_text(encoding="utf-8")
                    (self.target / rel).write_text(t.rstrip("\n") + "\n" + payload, encoding="utf-8")
                else:
                    shutil.copyfile(payload, self.target / rel)
            changes.append("%-22s %s" % (rel, note))
        return changes


def slice_between(text: str, start: str, end: str | None) -> str:
    """The block from `start` up to (not including) `end`, or to EOF."""
    i = text.index(start)
    if end is None:
        return text[i:]
    j = text.index(end, i)
    return text[i:j]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("source")
    ap.add_argument("target")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    src = Path(args.source).resolve()
    dst = Path(args.target).resolve()
    for p in (src, dst):
        if not (p / "project.godot").exists():
            raise SystemExit("merge-hangar: %s is not a Godot project root" % p)

    for rel in ("ext/hf_bridge.h", "ext/hf_bridge.c", "scripts/battle.gd"):
        if not (dst / rel).exists():
            raise SystemExit("merge-hangar: %s is missing %s" % (dst, rel))

    m = Merge(dst, args.dry_run)

    # ── the bridge header: one new section, and two fields on the bridge ──
    src_h = (src / "ext/hf_bridge.h").read_text(encoding="utf-8")
    section = slice_between(src_h, "// ── between runs", "// ── sound ──")
    m.insert_before("ext/hf_bridge.h", "// ── sound ──", section, "meta section")

    m.insert_before(
        "ext/hf_bridge.h",
        "  // Reused across frames so a snapshot allocates nothing.",
        """  // The saved record, loaded on first use and written back when it changes.
  hf_meta meta;
  bool meta_loaded;

""",
        "bridge holds the record",
    )

    start_decl = "// Starts a run with the player's saved progress applied."
    src_start = slice_between(src_h, start_decl, "\n\n")
    m.insert_before(
        "ext/hf_bridge.h",
        "void hf_bridge_stop(hf_bridge *br);",
        src_start.strip() + "\n",
        "start_ex declaration",
    )

    # ── the bridge implementation: the whole section, appended ──
    src_c = (src / "ext/hf_bridge.c").read_text(encoding="utf-8")
    impl = slice_between(src_c, "// ── between runs ──", None)
    m.append("ext/hf_bridge.c", "\n" + impl.rstrip("\n") + "\n", "meta implementation")

    # The forward declaration has to precede the run start that uses it.
    m.insert_before(
        "ext/hf_bridge.c",
        "static char g_error[512];",
        """static char g_error[512];

// Defined with the rest of the hangar plumbing at the bottom; the run start
// needs it to decide whether to hand the simulation a saved record.
static hf_meta *meta_of(hf_bridge *br);
""",
        "forward declaration",
    )

    # And hf_bridge_start becomes a wrapper around the meta-aware version.
    m.apply(
        "ext/hf_bridge.c",
        """bool hf_bridge_start(hf_bridge *br, uint64_t seed, const char *bot, int width, int height) {
  memset(br, 0, sizeof *br);""",
        """bool hf_bridge_start(hf_bridge *br, uint64_t seed, const char *bot, int width, int height) {
  return hf_bridge_start_ex(br, seed, bot, width, height, false);
}

// `use_meta` is what separates a game from a measurement.
//
// Every balance number this project has was measured with no permanent
// upgrades, deliberately, so that a measurement is about the game rather than
// about how long the machine has been playing. A screenshot run therefore
// starts clean even if the player has bought every track. The hangar is the
// other case: it exists precisely so that what was bought changes the next run.
bool hf_bridge_start_ex(hf_bridge *br, uint64_t seed, const char *bot, int width, int height, bool use_meta) {
  memset(br, 0, sizeof *br);""",
        "start_ex implementation",
    )

    m.apply(
        "ext/hf_bridge.c",
        """  if (!hf_battle_init(&br->battle, br->gfx.ren, seed, bot, NULL)) {""",
        """  const hf_meta *meta = use_meta ? meta_of(br) : NULL;
  if (!hf_battle_init(&br->battle, br->gfx.ren, seed, bot, meta)) {""",
        "init uses the record",
    )

    # ── the extension surface ──
    src_e = (src / "ext/hf_ext.c").read_text(encoding="utf-8")
    ids = slice_between(src_e, "  HF_M_START_META,", "} hf_method_id;")
    m.insert_before("ext/hf_ext.c", "} hf_method_id;", ids, "method ids")

    rows = slice_between(src_e, "    // A run that starts with", "};")
    m.insert_before("ext/hf_ext.c", "};\n#define HF_METHOD_COUNT", rows, "method table")

    body = slice_between(src_e, "    case HF_M_START_META: {", "    case HF_M_UI_CAPS: {")
    m.insert_before("ext/hf_ext.c", "    case HF_M_UI_CAPS: {", body, "method bodies")

    # ── the screen itself ──
    m.copy(src, "scripts/hangar.gd", "the screen (new file)")

    # ── battle.gd wiring: node, bind, start ──
    src_b = (src / "scripts/battle.gd").read_text(encoding="utf-8")
    m.apply(
        "scripts/battle.gd",
        "var screens_layer: CanvasLayer",
        "var screens_layer: CanvasLayer\n  ".replace("  ", "") + "\n".join(
            l for l in slice_between(src_b, "var hangar: Control", "\n\n").split("\n")
            if l.strip() in ("var hangar: Control", "var run_index := 0")) + "\n",
        "hangar node handle",
    )
    m.insert_before("scripts/battle.gd", "\tscreens_layer.add_child(screens)",
                    slice_between(src_b, "\t# The carrier lives on the same layer",
                                  "\n\n") + "\n",
                    "construct the hangar node")
    m.insert_before("scripts/battle.gd", "\tvar hold := \"\"",
                    "\n".join(
                        l for l in slice_between(src_b, "var hold := \"\"", "\n\n").split("\n")
                        if "start_in_hangar" in l or "shot_path_is_set" in l or "opens on the carrier" in l
                        or "command line has been read" in l or "over the frame" in l) + "\n",
                    "the two flags")
    m.insert_before("scripts/battle.gd", "\tscreens.bind(self, shot_path",
                    slice_between(src_b, "\thangar.bind(self)", "\n\n"), "bind the hangar")
    m.insert_before("scripts/battle.gd", "\tif shot_path == \"\":",
                    slice_between(src_b, "\t# A played session opens on the carrier",
                                  "\t\thangar.open()") + "\t\thangar.open()\n\n",
                    "open on start")
    m.insert_before("scripts/battle.gd", "# Waits a few frames before saving",
                    slice_between(src_b, "# The run is over and the summary", "# Waits a few frames before saving"),
                    "restart and outcome")

    # ── the save file lives inside the project ──
    m.insert_before("run.sh", 'exec "$here/godot"',
                    'export HF_META_PATH="$here/.godothome/hulkfall.save"\n', "save path")

    changes = m.commit()
    for c in changes:
        print("  " + c)
    print("\n%d change(s)%s" % (len(changes), " -- dry run, nothing written" if args.dry_run else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
