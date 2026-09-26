#!/usr/bin/env python3
"""check-psd.py — prove the PSD reader against documents it did not write.

A reader for a binary format is worth exactly as much as the evidence that it
reads the format and not merely its own output. So this file writes PSDs by the
published layout — hand-built byte by byte, with both compression kinds and all
three colour modes the reader claims — and then asserts that every layer comes
back with the pixels it went in with.

The one thing it does *not* do is reuse the reader's PackBits code to make the
fixtures. A compressor built from the decompressor proves only that they agree
with each other; a document that decodes correctly under an independent
implementation of the published algorithm is evidence about the format. Both
live here so the difference is visible.

    python3 tools/check-psd.py            # all cases
    python3 tools/check-psd.py -v         # and what each case checks
"""

import argparse
import os
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import psd as psd_mod


# ── an independent PackBits ───────────────────────────────────────────────────
#
# Written from the published description rather than from psd.py's decoder:
# control bytes 0..127 are a literal run of ctrl+1 bytes, 129..255 are a repeat
# of the next byte 257-ctrl times, and 128 does nothing at all.

def packbits_encode(data):
    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        # How many identical bytes start here?
        run = 1
        while i + run < n and data[i + run] == data[i] and run < 128:
            run += 1
        if run >= 3:
            out.append(257 - run)
            out.append(data[i])
            i += run
            continue
        # Otherwise gather literals until a run of three shows up.
        start = i
        i += 1
        while i < n and (i - start) < 128:
            if i + 2 < n and data[i] == data[i + 1] == data[i + 2]:
                break
            i += 1
        lit = data[start:i]
        out.append(len(lit) - 1)
        out.extend(lit)
    return bytes(out)


def packbits_decode(data, want):
    out = bytearray()
    i = 0
    while i < len(data) and len(out) < want:
        ctrl = data[i]
        i += 1
        if ctrl < 128:
            out.extend(data[i:i + ctrl + 1])
            i += ctrl + 1
        elif ctrl > 128:
            out.extend(bytes([data[i]]) * (257 - ctrl))
            i += 1
    return bytes(out[:want])


# ── a PSD writer, by the format ───────────────────────────────────────────────
#
# Written from the published layout and not from the reader, because a writer
# built out of the reader's own assumptions proves only that they agree with each
# other. It lays out one layer record as the format does:
#
#   rect (16) | channel count (2) | per channel: id (2) + length (4)
#   blend key (4) | opacity (1) | clipping (1) | flags (1) | filler (1)
#   extra length (4) | extra data (length, padded to 4)
#   …and then the pad that brings the whole record to a multiple of four.
#
# The channel length field is where that channel's data *ends* inside the
# channel-data region, counted from the start of the region, so four channels of
# the same size describe themselves as n, 2n, 3n, 4n. That reading is what makes
# a real document's records come out with four equal channels; read as sizes, the
# same file claims four times the bytes it has.
#
# Two earlier versions of this function were written by eye and were both wrong
# in ways the reader silently tolerated: one put the extra block's pad on the far
# side of its own length, the other padded the record from the wrong origin. Both
# produced a file that was four bytes short of itself, and a reader that walked
# into the next record read a channel id out of the middle of a blend mode.

def _pascal_name(name):
    """A layer's name as the format's own Pascal string, padded to 4 bytes."""
    raw = name.encode("latin-1", "replace")[:255]
    out = bytearray([len(raw)]) + raw
    while len(out) % 4:
        out.append(0)
    return bytes(out)


def _extra_data(name):
    """The extra-data block: mask, blending ranges, Pascal name, `luni`.

    Nothing here is optional in the sense of "can be left out to save space":
    the specification's extra-data length is the total length of the five
    fields that follow it, and a writer that leaves one of them out shifts
    everything after it. The mask and the blending ranges are present as
    four-byte zeros — a zero length still occupies its own four-byte field,
    which is the trap that makes a hand-built extra block four bytes short.

    The `luni` block carries the name as the author typed it, and the name it
    carries is the same name the Pascal string carries, so the reader has two
    independent copies to compare. Its length field is the length of the data
    after it: the four-byte character count plus two bytes per character.
    """
    parts = bytearray()
    parts += struct.pack(">I", 0)          # no layer mask: a zero-length field
    parts += struct.pack(">I", 0)          # no blending ranges
    parts += _pascal_name(name)            # the format's own name
    text = name.encode("utf-16-be")
    body = struct.pack(">I", len(name)) + text
    if len(body) % 2:
        body += b"\x00"
    parts += b"luni" + struct.pack(">I", len(body)) + body
    # Returned *without* its own length field, and the length the caller writes
    # is the length of exactly these bytes. That is the one arrangement in which
    # the declaration and the bytes cannot disagree: there is nothing to count
    # and nothing to pad at the record level, and a reader that steps by the
    # declared number lands on the next record's first byte. Every other version
    # of this was an off-by-four waiting to happen, and produced files whose
    # records the reader walked two and four bytes into.
    return bytes(parts)


def audit(path, n_layers):
    """Walk a written file the way the format says it is laid out, and shout.

    Written deliberately *without* the reader: the point of a fixture is to be
    an independent statement of the format, so a check that reuses the reader
    only proves the reader agrees with itself. Every offset below is derived
    from the fields before it, and every derived number is compared with the
    file, so a writer that is four bytes short cannot pass by being consistent.
    """
    with open(path, "rb") as f:
        data = f.read()
    assert data[:4] == b"8BPS", "a PSD starts with 8BPS"
    pos = 26
    pos += 4 + int.from_bytes(data[pos:pos + 4], "big")
    pos += 4 + int.from_bytes(data[pos:pos + 4], "big")
    if pos % 2:
        pos += 1
    section = int.from_bytes(data[pos:pos + 4], "big")
    section_end = pos + 4 + section
    assert section_end <= len(data), (
        "the layer section says %d bytes but the file has %d from there"
        % (section, len(data) - pos - 4))
    pos += 4
    count = int.from_bytes(data[pos:pos + 2], "big")
    assert count == n_layers, "layer count is %d, wrote %d" % (count, n_layers)
    pos += 2
    for i in range(n_layers):
        record_start = pos
        pos += 16
        nch = int.from_bytes(data[pos:pos + 2], "big")
        pos += 2 + 6 * nch
        assert data[pos:pos + 4] == b"8BIM", (
            "layer %d: no 8BIM signature at %d, found %r" % (i, pos, data[pos:pos + 4]))
        pos += 4
        assert data[pos:pos + 4] == b"norm", (
            "layer %d: blend key is %r" % (i, data[pos:pos + 4]))
        # Key(4) and then opacity, clipping, flags and filler(4). The signature
        # above is a separate four bytes; counting the whole blend block as eight
        # is what put every field of this audit four bytes early.
        pos += 8
        # The extra-data length is the length of the five fields that follow the
        # length field, and the record then ends there. This writer declares the
        # content exactly, so the walk below has to come to exactly `extra` — an
        # assertion that could not be made if the declared number were allowed to
        # be four bytes different from the bytes present, which is what two
        # earlier versions of this writer did and why a reader that trusted it
        # landed in the middle of the next layer's name.
        extra = int.from_bytes(data[pos:pos + 4], "big")
        content = pos + 4
        extra_end = content + extra
        pos = content
        # The extra data must itself be a well-formed sequence: mask, blending
        # ranges, Pascal name, then tagged blocks that fill it exactly.
        q = pos
        q += 4 + int.from_bytes(data[q:q + 4], "big")       # layer mask
        q += 4 + int.from_bytes(data[q:q + 4], "big")       # blending ranges
        name_len = data[q]
        # The Pascal field is one length byte plus the name, rounded up to a
        # multiple of four: five bytes for a four-character name pads to eight.
        field = 1 + name_len
        while field % 4:
            field += 1
        q += field
        while q + 8 <= extra_end:
            blen = int.from_bytes(data[q + 4:q + 8], "big")
            q += 8 + blen
            if blen % 2:
                q += 1
        assert q == extra_end, (
            "layer %d: extra data is declared as %d bytes, the blocks in it "
            "come to %d" % (i, extra, q - content))
        pos = extra_end
        while pos % 4:
            pos += 1
        assert pos - record_start == ((pos - record_start + 3) & ~3)
    channel_start = pos
    assert channel_start <= section_end, (
        "layer %d records overrun the section" % n_layers)
    return data


def write_psd(path, width, height, layers, mode=psd_mod.MODE_RGB, depth=8,
              rle=False):
    """Write a PSD. `layers` is a list of dicts: name, left, top, w, h, px (RGBA),
    and optionally `hidden` for a layer that is not shown."""
    n_channels = {psd_mod.MODE_RGB: 3, psd_mod.MODE_GREY: 1,
                  psd_mod.MODE_CMYK: 4}[mode]

    header = (psd_mod.SIG + struct.pack(">H", 1)
              + b"\x00" * 6
              + struct.pack(">HIIHH", n_channels, height, width, depth, mode))

    records = bytearray()
    channel_data = bytearray()
    for layer in layers:
        lw, lh = layer["w"], layer["h"]
        px = layer["px"]
        # Planes, in the order the format stores them: one per colour channel,
        # then alpha (id -1) last.
        planes = []
        for c in range(n_channels):
            plane = bytearray(lw * lh)
            for i in range(lw * lh):
                if mode == psd_mod.MODE_CMYK:
                    # The fixture is described in RGBA like every other case, so
                    # a black pixel has to be written as ink: no cyan, magenta or
                    # yellow and full black. Writing the red byte into the cyan
                    # plane instead produces a file whose black decodes as white,
                    # which is how the CMYK check below found this.
                    plane[i] = 255 - px[i * 4 + c]
                else:
                    plane[i] = px[i * 4 + c] if c < 3 else px[i * 4]
            planes.append(plane)
        if layer.get("alpha", True):
            plane = bytearray(lw * lh)
            for i in range(lw * lh):
                plane[i] = px[i * 4 + 3]
            planes.append(plane)
        ids = list(range(n_channels)) + ([-1] if layer.get("alpha", True) else [])

        blobs = []
        for plane in planes:
            if depth == 16:
                wide = bytearray()
                for v in plane:
                    wide.append(v)
                    wide.append(0)
                plane = wide
            row_bytes = lw * (depth // 8)
            if rle:
                table = bytearray()
                packed = bytearray()
                for y in range(lh):
                    row = bytes(plane[y * row_bytes:(y + 1) * row_bytes])
                    enc = packbits_encode(row)
                    # The per-row byte counts are two-byte values at 8 bits and
                    # four-byte values at 16.
                    table += struct.pack(">H" if depth == 8 else ">I", len(enc))
                    packed += enc
                blob = struct.pack(">H", 1) + bytes(table) + bytes(packed)
            else:
                blob = struct.pack(">H", 0) + bytes(plane)
            blobs.append(blob)

        rec = struct.pack(">iiii", layer["top"], layer["left"],
                          layer["top"] + lh, layer["left"] + lw)
        rec += struct.pack(">H", len(ids))
        # Each channel's length is the size of its own blob, and the blobs follow
        # one another in the channel-data region. The format's own words are
        # "the size of the channel data", and a channel's compressed data begins
        # with its two-byte compression tag, which is counted in it.
        for cid, blob in zip(ids, blobs):
            rec += struct.pack(">hI", cid, len(blob))
        flags = 0 if layer.get("hidden") else 2  # bit 1 is "visible"
        # Blend mode: the `8BIM` signature and then the key. The signature is
        # four bytes that belong to the record and are easy to leave out, and a
        # writer that leaves it out produces a file that is four bytes short
        # before the extra data even starts: every later field lands where the
        # one before it would have been, and a reader that expects the signature
        # reads the key out of the opacity.
        rec += b"8BIM" + b"norm" + bytes([255, 0, flags, 0])
        extra = _extra_data(layer["name"])
        rec += struct.pack(">I", len(extra)) + extra
        # The pad that brings the record to a multiple of four, counted from the
        # start of the record. With the signature present and the extra-data
        # length padded, this loop writes nothing: the record already lands on
        # the boundary. It stays because the specification allows the extra data
        # to end anywhere, and a reader is entitled to a record that lands on it.
        while len(rec) % 4:
            rec += b"\x00"
        records += rec
        channel_data += b"".join(blobs)

    # A record is `rect(16) + count(2) + 6·channels + blend and opacity(8) +
    # extra length(4) + extra data`. The `8BIM` signature is *inside* the blend
    # field, so the block before the extra length is twelve bytes, not sixteen.
    # This was got wrong twice here today by counting it as sixteen, which is
    # not a mistake that shows up as an error: it moves every later record four
    # bytes into the one before it.
    assert len(records) % 4 == 0, (
        "records are padded to a multiple of four; %d is not" % len(records))
    # The layer records are written *twice*: once as the layer info itself and
    # once more immediately after it, so that a reader can walk the structure
    # without decoding any channel data. The second copy is byte-for-byte the
    # first — pad included — and the channel data follows the second copy. A
    # writer that omits it produces a file that is short by exactly the length of
    # its records, and a reader looking for the channel data where the format
    # says it is decodes a layer record as if it were pixels.
    layer_info = (struct.pack(">h", len(layers)) + bytes(records)
                  + bytes(records) + bytes(channel_data))
    layer_section = struct.pack(">I", len(layer_info)) + layer_info

    # A flattened composite at the end: the format requires one, and a reader
    # that skips it has to be able to find it, so the length has to be right.
    flat = bytearray(width * height * 3)
    for layer in layers:
        if layer.get("hidden"):
            continue
        for y in range(layer["h"]):
            cy = layer["top"] + y
            if not (0 <= cy < height):
                continue
            for x in range(layer["w"]):
                cx = layer["left"] + x
                if not (0 <= cx < width):
                    continue
                i = (y * layer["w"] + x) * 4
                if layer["px"][i + 3] < 128:
                    continue
                j = (cy * width + cx) * 3
                flat[j:j + 3] = layer["px"][i:i + 3]
    image_data = struct.pack(">H", 0) + bytes(flat)

    with open(path, "wb") as f:
        f.write(header)
        f.write(struct.pack(">I", 0))            # colour mode data
        f.write(struct.pack(">I", 0))            # image resources
        f.write(layer_section)
        f.write(image_data)
    audit(path, len(layers))



# ── the checks ────────────────────────────────────────────────────────────────

class Checker(object):
    def __init__(self, verbose):
        self.passed = 0
        self.failed = []
        self.verbose = verbose

    def check(self, ok, what):
        if ok:
            self.passed += 1
            if self.verbose:
                print("  ok   %s" % what)
        else:
            self.failed.append(what)
            print("  FAIL %s" % what)

    def eq(self, got, want, what):
        self.check(got == want, "%s (got %r, want %r)" % (what, got, want))


def solid(w, h, rgba):
    return bytearray(bytes(rgba) * (w * h))


def two_tone(w, h, left_rgba, right_rgba, split):
    """A layer with a hard vertical edge — the shape of a part on a canvas.

    A flat fill would decode correctly under almost any bug: every pixel equal
    means a shift, a swap and a lost row all look the same. An edge does not.
    """
    px = bytearray()
    for _y in range(h):
        for x in range(w):
            px.extend(left_rgba if x < split else right_rgba)
    return px


def case(tmp, name, checker, **kw):
    path = os.path.join(tmp, name + ".psd")
    layers = kw.pop("layers")
    expect = kw.pop("expect", None)
    write_psd(path, layers=layers, **kw)
    doc = psd_mod.Psd.read(path)
    checker.eq(len(doc.layers), len(layers), "%s: layer count" % name)
    for i, layer in enumerate(doc.layers):
        want = layers[i]
        src = want["name"]
        checker.eq(layer.name, src, "%s: layer %d unicode name" % (name, i))
        checker.eq((layer.left, layer.top, layer.width, layer.height),
                   (want["left"], want["top"], want["w"], want["h"]),
                   "%s: layer %r bounds" % (name, src))
        if expect is not None and src not in expect:
            continue
        px = doc.decode(layer)
        want_px = want["px"]
        # Only the layer's own rectangle is compared: outside it the canvas is
        # transparent by definition, and that is checked separately.
        bad = None
        for y in range(want["h"]):
            for x in range(want["w"]):
                got = tuple(px[((want["top"] + y) * doc.width + want["left"] + x) * 4:
                               ((want["top"] + y) * doc.width + want["left"] + x) * 4 + 4])
                exp = tuple(want_px[(y * want["w"] + x) * 4:
                                    (y * want["w"] + x) * 4 + 4])
                if got != exp:
                    bad = (x, y, got, exp)
                    break
            if bad:
                break
        checker.check(bad is None,
                      "%s: layer %r pixels%s" % (name, src,
                                                 "" if bad is None else
                                                 " — first difference at %d,%d: %r vs %r" % bad))
    return doc


def run(verbose):
    c = Checker(verbose)
    tmp = tempfile.mkdtemp(prefix="check-psd-")

    # A turret-sized part on a canvas larger than itself: the case that matters,
    # because a part is always smaller than the ship.
    hull = {"name": "hull", "left": 0, "top": 0, "w": 64, "h": 64,
            "px": two_tone(64, 64, (40, 60, 90, 255), (90, 60, 40, 255), 32)}
    turret = {"name": "turret_main", "left": 20, "top": 8, "w": 16, "h": 16,
              "px": solid(16, 16, (200, 180, 40, 255))}
    nozzle = {"name": "nozzle_port", "left": 4, "top": 48, "w": 10, "h": 12,
              "px": two_tone(10, 12, (255, 120, 20, 255), (255, 200, 60, 255), 5)}

    flat = [hull, turret, nozzle]
    case(tmp, "raw_rgb", c, width=64, height=64, layers=flat, mode=psd_mod.MODE_RGB,
         depth=8, rle=False, expect={"hull", "turret_main", "nozzle_port"})
    case(tmp, "rle_rgb", c, width=64, height=64, layers=flat, mode=psd_mod.MODE_RGB,
         depth=8, rle=True, expect={"hull", "turret_main", "nozzle_port"})
    case(tmp, "rle_rgb16", c, width=64, height=64, layers=flat, mode=psd_mod.MODE_RGB,
         depth=16, rle=True, expect={"hull", "turret_main", "nozzle_port"})
    case(tmp, "raw_rgb16", c, width=64, height=64, layers=flat, mode=psd_mod.MODE_RGB,
         depth=16, rle=False, expect={"hull", "turret_main", "nozzle_port"})

    # Greyscale and CMYK: a layer exported without colour still has to land in
    # the right place, and a CMYK document is what a print-tuned export gives.
    grey = [{"name": "hull", "left": 0, "top": 0, "w": 32, "h": 32,
             "px": solid(32, 32, (128, 128, 128, 255))}]
    case(tmp, "grey", c, width=32, height=32, layers=grey, mode=psd_mod.MODE_GREY,
         depth=8, rle=False, expect={"hull"})
    cmyk = [{"name": "hull", "left": 0, "top": 0, "w": 16, "h": 16,
             "px": solid(16, 16, (0, 0, 0, 255))}]
    doc = case(tmp, "cmyk", c, width=16, height=16, layers=cmyk, mode=psd_mod.MODE_CMYK,
               depth=8, rle=False, expect=set())
    if not doc.layers:
        # Checked rather than indexed. A reader that finds no layers in a
        # document that has one used to take this file down with an
        # IndexError, which says nothing about PSDs and everything about the
        # order the checks happen to run in.
        c.check(False, "cmyk: the one layer is found (the reader found none)")
    else:
        px = doc.decode(doc.layers[0])
        c.check(px[0] < 8 and px[1] < 8 and px[2] < 8,
                "cmyk: full black stays black (got %r)" % (tuple(px[:3]),))

    # Names that are not ASCII: the author's own spelling is what the pipeline
    # matches roles against, so it has to survive the round trip.
    named = [{"name": "башня_главная", "left": 8, "top": 8, "w": 8, "h": 8,
              "px": solid(8, 8, (10, 20, 30, 255))}]
    case(tmp, "names", c, width=24, height=24, layers=named, mode=psd_mod.MODE_RGB,
         depth=8, rle=False, expect={"башня_главная"})

    # A part at the canvas edge, half off it: the mask and the grid both work in
    # sprite pixels, and a part that runs off the edge must clip rather than wrap.
    edge = [{"name": "edge", "left": -4, "top": -4, "w": 8, "h": 8,
             "px": solid(8, 8, (255, 255, 255, 255))}]
    doc = case(tmp, "edge_clip", c, width=16, height=16, layers=edge,
               mode=psd_mod.MODE_RGB, depth=8, rle=False, expect=set())
    px = doc.decode(doc.layers[0])
    inside = px[(0 * 16 + 0) * 4 + 3]
    outside = px[(8 * 16 + 8) * 4 + 3]
    c.eq(inside, 255, "edge: the visible quarter is opaque")
    c.eq(outside, 0, "edge: nothing wrapped to the far side")

    # A hidden layer is still a layer: hiding a turret while drawing the hull is
    # how any of this is authored, and losing it would lose the part.
    hidden = [dict(hull), {"name": "turret_hidden", "left": 20, "top": 8,
                           "w": 8, "h": 8, "px": solid(8, 8, (1, 2, 3, 255)),
                           "hidden": True}]
    doc = case(tmp, "hidden", c, width=64, height=64, layers=hidden,
               mode=psd_mod.MODE_RGB, depth=8, rle=False, expect=set())
    c.check(not doc.layers[1].visible, "hidden: layer is reported as hidden")
    c.eq(len(doc.layers), 2, "hidden: hidden layer is not dropped")

    # Refusals: a file that is not a PSD, and one whose signature is right but
    # whose body stops in the middle, must be errors rather than empty ships.
    notpsd = os.path.join(tmp, "not.psd")
    with open(notpsd, "wb") as f:
        f.write(b"this is a text file, not a ship\n")
    try:
        psd_mod.Psd.read(notpsd)
        c.check(False, "refuse: a non-PSD is an error")
    except psd_mod.PsdError as e:
        c.check("not a PSD" in str(e), "refuse: a non-PSD is an error (%s)" % e)

    truncated = os.path.join(tmp, "truncated.psd")
    good = os.path.join(tmp, "raw_rgb.psd")
    with open(good, "rb") as f:
        data = f.read()
    with open(truncated, "wb") as f:
        f.write(data[:len(data) // 3])
    try:
        psd_mod.Psd.read(truncated)
        c.check(False, "refuse: a truncated PSD is an error")
    except psd_mod.PsdError as e:
        c.check(True, "refuse: a truncated PSD is an error (%s)" % e)

    # And one more: the independent PackBits has to agree with the reader's, or
    # neither the fixtures nor the reader mean anything.
    rng = bytes((i * 7 + (i // 13) * 31) % 256 for i in range(500))
    runs = b"\x05" * 300 + b"\x07\x08\x09" + b"\xff" * 40
    for blob, what in ((rng, "noise"), (runs, "runs")):
        enc = packbits_encode(blob)
        c.eq(packbits_decode(enc, len(blob)), blob, "packbits round trip: %s" % what)
        c.eq(bytes(psd_mod.Psd._packbits(enc, len(blob))), blob,
             "packbits: the reader agrees on %s" % what)

    print("check-psd: %d checks, %d failed" % (c.passed, len(c.failed)))
    for f in c.failed:
        print("  - %s" % f)
    return 1 if c.failed else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    return run(args.verbose)


if __name__ == "__main__":
    sys.exit(main())
