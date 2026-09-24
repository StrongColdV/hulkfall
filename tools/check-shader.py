#!/usr/bin/env python3
"""Compile a Godot canvas_item shader offline, so it can be checked without a GPU.

The renderer on this machine is the one that has frozen the desktop twice, and a
shader that does not compile fails in the worst possible way: Godot does not
refuse it, it refuses the *material*, and every hull drawn with it comes out
unlit or invisible while the game keeps running. Finding that out by launching
the game is finding it out on the machine that cannot afford to be launched.

glslangValidator is a real GLSL front end and Godot's canvas_item dialect is
GLSL ES with a handful of names predefined. This translates the preamble — the
shader_type line, the hint annotations, the two built-in inputs the fragment
stage is allowed — and hands the rest to the validator untouched.

What this catches: syntax errors, unknown identifiers and uniforms, type
mismatches, calling a function with the wrong arity. What it cannot catch: any
of Godot's own restrictions, such as a uniform array whose declared size
disagrees with the one the script sets.

    python3 tools/check-shader.py [FILE...]
"""

import re
import subprocess
import sys
import tempfile
from pathlib import Path

PREAMBLE = """#version 310 es
precision mediump float;
precision mediump sampler2D;
layout(location = 0) out vec4 COLOR;
layout(location = 0) in vec2 UV;
layout(location = 1) in vec4 COLOR_IN;
#define VERTEX gl_FragCoord.xyz
uniform sampler2D TEXTURE;
uniform vec2 TEXTURE_PIXEL_SIZE;
uniform float TIME;
"""

# `hint_range(0.0, 1.0)`, `source_color` and `hint_normal` are Godot's, not
# GLSL's, and they carry no meaning for a compiler that is only being asked
# whether the arithmetic adds up.
HINT = re.compile(r"\s*:\s*(?:hint_range\([^)]*\)|source_color|hint_normal|hint_default_white|hint_default_black|filter_\w+|repeat_\w+)")


def translate(src: str) -> str:
    out = []
    for line in src.splitlines():
        if line.strip().startswith("shader_type"):
            continue
        if line.strip().startswith("render_mode"):
            continue
        line = HINT.sub("", line)
        # `uniform vec2 u_x = vec2(1.0);` is legal here and in Godot, but the
        # validator wants the initialiser gone: these are values the engine
        # sets, and a default is not part of the interface.
        if line.lstrip().startswith("uniform ") and "=" in line:
            line = line[: line.rindex("=")].rstrip() + ";"
        out.append(line)
    return PREAMBLE + "\n".join(out) + "\n"


def check(path: Path) -> bool:
    # A vertex stage is what a canvas_item shader also has, but the fragment
    # stage is where every line this project writes lives, and validating the
    # fragment stage alone is what catches the mistakes that happen here.
    glsl = translate(path.read_text())
    with tempfile.NamedTemporaryFile("w", suffix=".frag", delete=False) as fh:
        fh.write(glsl)
        tmp = fh.name
    proc = subprocess.run(["glslangValidator", tmp], capture_output=True, text=True)
    Path(tmp).unlink(missing_ok=True)
    if proc.returncode == 0:
        return True
    # The temp path is noise in a message that is read by a person.
    for line in (proc.stdout + proc.stderr).splitlines():
        if line.strip():
            print("   " + line.replace(tmp, path.name))
    return False


def main(argv: list[str]) -> int:
    root = Path(__file__).resolve().parent.parent
    files = [Path(a) for a in argv[1:]] or sorted((root / "godot" / "shaders").glob("*.gdshader"))
    bad = 0
    for f in files:
        if not f.is_file():
            print(f"  {f}: missing")
            bad += 1
            continue
        if check(f):
            print(f"  {f.name}: compiles")
        else:
            print(f"  {f.name}: FAILED")
            bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
