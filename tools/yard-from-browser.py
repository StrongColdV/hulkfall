#!/usr/bin/env python3
"""yard-from-browser.py — take the ship out of the browser's own autosave.

The shipyard writes its work into localStorage on every edit, so the newest
state of a drawing is on disk already, inside the browser profile — and fetching
it from there is the difference between "press this button and hope the browser
does not eat the keyboard shortcut" and "just keep drawing".

Chromium keeps localStorage in a LevelDB: a write-ahead log for what is recent
and .ldb files for what has been compacted. The value here is a project JSON of
a hundred kilobytes, which is larger than one LevelDB record — so it arrives
split across records with 7-byte headers, and possibly compressed inside an .ldb
block. This walks the records, stitches the fragments back together and, if a
block is compressed, says so rather than returning half a ship.

    tools/yard-from-browser.py [--profile ~/.config/chromium/Default] [--out yard/user]
"""

import argparse
import base64
import glob
import json
import os
import struct
import sys

PREFIX = b'{"format":"hulkfall-shipyard/1"'
KEY = b"hulkfall.shipyard.autosave"


def stitch(blob, start):
    """One JSON object from `start`, stepping over LevelDB record boundaries."""
    i, depth, instr, esc, out = start, 0, False, False, bytearray()
    while i < len(blob):
        c = blob[i]
        if instr:
            out.append(c)
            i += 1
            if esc:
                esc = False
            elif c == 0x5C:
                esc = True
            elif c == 0x22:
                instr = False
            continue
        if c == 0x22:
            instr = True
            out.append(c)
            i += 1
            continue
        if c == 0x7B:
            depth += 1
            out.append(c)
            i += 1
            continue
        if c == 0x7D:
            depth -= 1
            out.append(c)
            i += 1
            if depth == 0:
                return bytes(out)
            continue
        if c < 0x20:
            # A block trailer and/or a record header: 4 bytes of crc, 2 of
            # length, 1 of type. Anything else here is the end of the value.
            for skip in range(0, 20):
                j = i + skip
                if j + 7 > len(blob):
                    return None
                ln = struct.unpack("<H", blob[j + 4:j + 6])[0]
                if blob[j + 6] in (2, 3) and 0 < ln <= 32768:
                    i = j + 7
                    break
            else:
                return None
            continue
        out.append(c)
        i += 1
    return None


def newest(profile):
    db = os.path.join(profile, "Local Storage", "leveldb")
    files = [p for p in glob.glob(db + "/*") if p.endswith((".log", ".ldb"))]
    files.sort(key=os.path.getmtime, reverse=True)
    for path in files:
        blob = open(path, "rb").read()
        if KEY not in blob:
            continue
        pos, best = 0, None
        while True:
            k = blob.find(PREFIX, pos)
            if k < 0:
                break
            pos = k + 1
            raw = stitch(blob, k)
            if not raw:
                continue
            try:
                p = json.loads(raw.decode("utf-8"))
            except ValueError:
                continue
            mounts = len(p.get("mounts") or [])
            if best is None or mounts >= best[2]:
                best = (path, p, mounts)
        if best:
            return best[0], best[1]
        print("  %s: ключ есть, значение не читается (сжатый блок)" % os.path.basename(path), file=sys.stderr)
    return None, None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--profile", default="~/.config/chromium/Default")
    ap.add_argument("--out", default="yard/user")
    ap.add_argument("--report", action="store_true", help="только рассказать, ничего не писать")
    args = ap.parse_args()

    path, p = newest(os.path.expanduser(args.profile))
    if not p:
        print("yard-from-browser: автосохранения не нашлось — рисовал ли что-нибудь редактор в этом профиле?")
        return 2
    name = str(p.get("name") or "USER").upper()
    size = p.get("size") or {}
    print("  из %s: «%s», %s, %sx%s, точек %d"
          % (os.path.basename(path), p.get("name"), p.get("class"), size.get("w"), size.get("h"),
             len(p.get("mounts") or [])))
    if args.report:
        return 0
    os.makedirs(args.out, exist_ok=True)
    json.dump(p, open(os.path.join(args.out, "saved.json"), "w", encoding="utf-8"), ensure_ascii=False)
    for key, ext in (("hull", ".png"), ("sections", ".sections.png")):
        if p.get(key):
            blob = base64.b64decode(p[key].split(",", 1)[1])
            open(os.path.join(args.out, name + ext), "wb").write(blob)
    print("  выгружено в %s: %s" % (args.out, ", ".join(sorted(os.listdir(args.out)))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
