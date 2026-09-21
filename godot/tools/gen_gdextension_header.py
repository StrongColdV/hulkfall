#!/usr/bin/env python3
"""Generate gdextension_interface.h from Godot's gdextension_interface.json.

Godot 4.7 no longer ships a committed C header for GDExtension: the header is
produced at build time from core/extension/gdextension_interface.json. godot-cpp
has no 4.7 branch yet, and this machine has no scons/cmake/ninja, so we generate
the header ourselves. That keeps the extension in plain C -- the same language as
the rest of hulkfall -- with no extra build-system dependency.

Usage:
    python3 tools/gen_gdextension_header.py <gdextension_interface.json> <out.h>

The JSON is fetched from the matching Godot tag, e.g.
    https://raw.githubusercontent.com/godotengine/godot/4.7.2-stable/\
core/extension/gdextension_interface.json
"""

import json
import sys

PREAMBLE = """\
/**************************************************************************/
/*  gdextension_interface.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

/* GENERATED FILE -- do not edit by hand.
 * Produced by tools/gen_gdextension_header.py from Godot's
 * core/extension/gdextension_interface.json. Regenerate when moving to a new
 * Godot version; the header must match the runtime that loads the library.
 */

#ifndef __cplusplus
#include <stddef.h>
#include <stdint.h>

typedef uint32_t char32_t;
typedef uint16_t char16_t;
#else
#include <cstddef>
#include <cstdint>

extern "C" {
#endif
"""

EPILOGUE = """\

#ifdef __cplusplus
}
#endif
"""


def camel(name: str) -> str:
    """get_proc_address -> GetProcAddress, mem_alloc2 -> MemAlloc2."""
    out = []
    for part in name.split("_"):
        if not part:
            continue
        out.append(part[0].upper() + part[1:])
    return "".join(out)


def emit_handle(t) -> str:
    base = "const void *" if t.get("is_const") else "void *"
    return "typedef %s%s;\n" % (base, t["name"])


def emit_alias(t) -> str:
    return "typedef %s %s;\n" % (t["type"], t["name"])


def emit_enum(t) -> str:
    lines = ["typedef enum {\n"]
    for v in t["values"]:
        lines.append("\t%s = %d,\n" % (v["name"], v["value"]))
    lines.append("} %s;\n" % t["name"])
    return "".join(lines)


def emit_function(t) -> str:
    ret = t.get("return_value", {}).get("type", "void")
    args = t.get("arguments", [])
    if args:
        arglist = ", ".join(a["type"] for a in args)
    else:
        # A function pointer with no parameters needs (void) in C.
        arglist = "void"
    return "typedef %s (*%s)(%s);\n" % (ret, t["name"], arglist)


def emit_struct(t) -> str:
    lines = ["typedef struct {\n"]
    for m in t["members"]:
        lines.append("\t%s %s;\n" % (m["type"], m["name"]))
    lines.append("} %s;\n" % t["name"])
    return "".join(lines)


EMITTERS = {
    "handle": emit_handle,
    "alias": emit_alias,
    "enum": emit_enum,
    "function": emit_function,
    "struct": emit_struct,
}


def main() -> int:
    if len(sys.argv) != 3:
        sys.stderr.write(__doc__)
        return 2

    with open(sys.argv[1], "r", encoding="utf-8") as fh:
        spec = json.load(fh)

    if spec.get("format_version") != 1:
        sys.stderr.write("unexpected format_version %r\n" % spec.get("format_version"))
        return 1

    out = [PREAMBLE]

    # Types are listed in dependency order, so emit them in the given order.
    for t in spec["types"]:
        kind = t.get("kind")
        emit = EMITTERS.get(kind)
        if emit is None:
            sys.stderr.write("unknown type kind %r for %s\n" % (kind, t.get("name")))
            return 1
        out.append("\n/* %s */\n" % t["name"])
        out.append(emit(t))

    out.append("\n/* INTERFACE */\n")

    for e in spec["interface"]:
        ret = e.get("return_value", {}).get("type", "void")
        args = e.get("arguments", [])
        # A few entries in the JSON omit argument names; emit the bare type then.
        parts = [(a["type"] + " " + a["name"]).strip() for a in args]
        arglist = ", ".join(parts) if parts else "void"
        out.append("typedef %s (*GDExtensionInterface%s)(%s);\n" % (ret, camel(e["name"]), arglist))

    out.append(EPILOGUE)

    with open(sys.argv[2], "w", encoding="utf-8") as fh:
        fh.write("".join(out))

    sys.stderr.write(
        "wrote %s (%d types, %d interface functions)\n"
        % (sys.argv[2], len(spec["types"]), len(spec["interface"]))
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
