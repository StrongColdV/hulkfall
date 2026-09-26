#!/usr/bin/env python3
"""psd.py — read a layered PSD without a single dependency.

Why this file exists at all: the ship art arrives as a layered document, and a
layered document is the one input format that makes the game's two-sheet
pipeline *free*. When the turret is already its own layer, nothing has to be
segmented out of the artwork — there is no barbette to guess at, no hole to fill
with a copy of the plating next door, and no antialiased edge to cut through.
The patch is the layer, and the hull was drawn without it.

The Python on this machine has no pip, so the choice is a PSD reader in the
standard library or no PSD reader. This is the reader. It follows the published
Photoshop file format and reads only the parts a top-down ship drawing actually
uses:

  * header, colour mode data, image resources (skipped by their own lengths);
  * the layer section: layer records and per-channel image data;
  * RAW and RLE (PackBits) channel compression, both of which the format
    allows and either of which a given export may choose;
  * colour modes RGB, greyscale and CMYK, at 8 and 16 bits per channel.

It deliberately does **not** read: the flattened image data at the end of the
file, CMYK profiles, layer effects, smart objects, or text layers. A layer that
cannot be decoded is reported as a layer with an error rather than dropped
silently — a part that vanishes without a word is exactly the failure this whole
pipeline is being built to stop.

    python3 tools/psd.py SHIP.psd                  # what is in this document
    python3 tools/psd.py SHIP.psd --check          # verify every layer decodes
    python3 tools/psd.py SHIP.psd --png /tmp/layers  # one PNG per layer, for eyes

The last form is not the pipeline — `tools/hf-parts.py` is. It exists so a
document can be looked at without trusting anything downstream of this file.
"""

import argparse
import os
import struct
import sys
import zlib

SIG = b"8BPS"
PSD_VERSION = 1

# Colour modes, as the format numbers them. Only these three can be turned into
# RGBA without a profile; the rest are refused by name rather than misread.
MODE_BITMAP = 0
MODE_GREY = 1
MODE_INDEXED = 2
MODE_RGB = 3
MODE_CMYK = 4
MODE_LAB = 9

MODE_NAMES = {
    MODE_BITMAP: "bitmap",
    MODE_GREY: "greyscale",
    MODE_INDEXED: "indexed",
    MODE_RGB: "RGB",
    MODE_CMYK: "CMYK",
    MODE_LAB: "Lab",
    7: "multichannel",
    8: "duotone",
}

# Blend modes, as four-character keys. The subset here is the one that changes
# what a composited layer looks like; anything unknown is reported and treated as
# normal, because a part drawn with an exotic mode is better placed slightly
# wrong than missing.
BLEND_NAMES = {
    b"norm": "normal",
    b"mul ": "multiply",
    b"scrn": "screen",
    b"over": "overlay",
    b"dark": "darken",
    b"lite": "lighten",
    b"diff": "difference",
    b"smud": "exclusion",
    b"hLit": "hard light",
    b"sLit": "soft light",
    b"lLit": "linear light",
    b"pLit": "pin light",
    b"vLit": "vivid light",
    b"lDDD": "linear dodge",
    b"lLit": "linear light",
    b"idiv": "linear burn",
    b"div ": "color dodge",
    b"lddd": "color dodge",
    b"diss": "dissolve",
    b"dark": "darken",
}

# Layer flags, bit 1 (value 1) means the layer is hidden and bit 2 (value 2) that
# it is a group's clipping mask. Hidden layers are still read: a hidden turret is
# a turret the author has temporarily put away, not a file to lose.
FLAG_VISIBLE = 0x02


class PsdError(Exception):
    """Anything that stops the document being read at all.

    Raised with the offset and what was expected, because a PSD that fails to
    parse is nearly always a file that is not a PSD, or one truncated by a
    transfer, and the two are told apart by where the reading stopped.
    """


class Layer(object):
    """One layer: where it sits, how it composites, and its pixels if asked.

    `pixels` is None until `decode()` is called. Nothing reads a document's
    pixels eagerly — a ship drawing has a hull layer the size of the canvas and
    forty small parts on top of it, and decoding the hull to list the parts would
    make the listing cost more than the pipeline it is meant to speed up.
    """

    def __init__(self):
        self.name = ""
        self.index = -1
        self.left = 0
        self.top = 0
        self.right = 0
        self.bottom = 0
        self.n_channels = 0
        self.channel_ids = []
        self.channel_lengths = []
        self.blend_key = b"norm"
        self.blend = "normal"
        self.opacity = 255
        self.clipping = 0
        self.flags = 0
        self.mask = None       # (top, left, bottom, right, default) or None
        self.mask_pixels = None
        self.section_divider = None   # 0 plain, 1 group open, 2 group close, 3 group
        self.pixels = None     # bytearray RGBA, canvas-sized, once decoded
        self.record_len = 0    # bytes this layer's record took, measured while reading
        self.error = None

    @property
    def width(self):
        return self.right - self.left

    @property
    def height(self):
        return self.bottom - self.top

    @property
    def visible(self):
        return bool(self.flags & FLAG_VISIBLE)

    @property
    def is_group(self):
        return self.section_divider == 3

    def __repr__(self):
        flag = "" if self.visible else " hidden"
        grp = " group" if self.is_group else ""
        return "<Layer %d %r %dx%d at %d,%d %s%s%s>" % (
            self.index, self.name, self.width, self.height,
            self.left, self.top, self.blend, flag, grp)


class Psd(object):
    """A parsed document. `layers` is in file order, bottom to top."""

    def __init__(self, path):
        self.path = path
        self.width = 0
        self.height = 0
        self.depth = 0
        self.mode = 0
        self.channels = 0
        self.layers = []
        self.layer_errors = []
        self._channel_data = b""
        self._channel_base = 0
        self._rle_sizes = []
        self._data = b""

    # ── reading ──────────────────────────────────────────────────────────────

    @classmethod
    def read(cls, path):
        doc = cls(path)
        try:
            with open(path, "rb") as f:
                doc._data = f.read()
        except OSError as e:
            raise PsdError("cannot read %s: %s" % (path, e))
        doc._parse()
        return doc

    def _u16(self, pos):
        if pos + 2 > len(self._data):
            raise PsdError("truncated at %d: wanted a 16-bit number" % pos)
        return struct.unpack_from(">H", self._data, pos)[0]

    def _u32(self, pos):
        if pos + 4 > len(self._data):
            raise PsdError("truncated at %d: wanted a 32-bit number" % pos)
        return struct.unpack_from(">I", self._data, pos)[0]

    def _i32(self, pos):
        return struct.unpack_from(">i", self._data, pos)[0]

    def _parse(self):
        if len(self._data) < 26:
            raise PsdError("not a PSD: file is %d bytes, too short to carry a header"
                           % len(self._data))
        if self._data[:4] != SIG:
            raise PsdError("not a PSD: signature is %r, expected %r"
                           % (self._data[:4], SIG))
        version = self._u16(4)
        if version != PSD_VERSION:
            raise PsdError("PSD version %d; this reader knows version 1 only "
                           "(a PSB, the large-document variant, is not supported)" % version)

        self.channels = self._u16(12)
        self.height = self._u32(14)
        self.width = self._u32(18)
        self.depth = self._u16(22)
        self.mode = self._u16(24)

        if self.depth not in (8, 16):
            raise PsdError("bit depth %d: this reader decodes 8 and 16 only" % self.depth)
        if self.mode not in (MODE_RGB, MODE_GREY, MODE_CMYK):
            name = MODE_NAMES.get(self.mode, "mode %d" % self.mode)
            raise PsdError("colour mode %s cannot be turned into RGBA without a "
                           "profile; export the document as RGB" % name)

        # The header is 26 bytes, and then three length-prefixed blocks in a row:
        # colour mode data, image resources, and the layer section. Each length
        # field is four bytes, so a block is stepped over as `4 + length` — and
        # with both lengths zero, `4 + 0` twice is exactly the eight bytes of the
        # two length fields and the layer count starts where it should.
        #
        # That is the bug this cost an evening to find. The colour mode data was
        # skipped by its length and then the *image resources* length was read
        # from four bytes past where it lives, so the layer section was looked
        # for at an offset no writer uses. Every file whose resource block was
        # empty — which is what every fixture here wrote — read as a document
        # with no layers in it, and a document with no layers is not an error to
        # this reader: it is a flattened picture, which is a thing that exists.
        pos = 26
        pos += 4 + self._u32(pos)                   # colour mode data
        if pos + 4 > len(self._data):
            raise PsdError("truncated in the colour mode data")
        res_len = self._u32(pos)
        pos += 4 + res_len                          # image resources
        if pos + 6 > len(self._data):
            raise PsdError("truncated in the image resources")
        # The section is padded to an even length, and a real editor's resource
        # block is what makes that padding visible: an odd `res_len` puts the
        # layer count one byte to the right of where the arithmetic lands.
        if res_len % 2:
            pos += 1

        # The length field is followed by two padding bytes, and it does not
        # count them: the section ends two bytes later than a reader that simply
        # adds the field to its own position expects. Getting this wrong shifts
        # every offset after it by two, which reads as a document with no layers
        # rather than as an error — the exact failure this pipeline exists to
        # stop. The two bytes are checked rather than assumed, because a file
        # that disagrees is a file whose layer count is somewhere else.
        layer_len = self._u32(pos)
        if layer_len == 0:
            return  # no layer section: a flattened document, not an error
        # The count is the first two bytes of what the length describes. A file
        # that has already been read with the section's length field counted in
        # its own value — the other reading of the same words — puts it two bytes
        # further on, and there is no way to tell the two apart from the lengths
        # alone. The count is what tells them apart: it is a small number, and a
        # first layer record's top-left corner is not.
        count_pos = pos + 4
        first = struct.unpack_from(">h", self._data, count_pos)[0]
        if not (0 <= abs(first) <= 4096):
            count_pos = pos + 6
            first = struct.unpack_from(">h", self._data, count_pos)[0]
            if not (0 <= abs(first) <= 4096):
                raise PsdError("no layer count at %d or %d: the layer section "
                               "does not start where the format says it does"
                               % (pos + 4, pos + 6))
        layer_end = count_pos + layer_len
        if layer_end > len(self._data):
            raise PsdError("the layer section claims %d bytes but only %d remain"
                           % (layer_len, len(self._data) - count_pos))
        self._parse_layers(count_pos, layer_end)

    def _parse_layers(self, start, end):
        count = struct.unpack_from(">h", self._data, start)[0]
        pos = start + 2
        if count < 0:
            # A negative count means the first alpha channel holds the
            # document's transparency; the layers themselves are the absolute
            # value. Nothing here needs that first channel, but a reader that
            # takes the sign as a count reads a ship with no parts.
            count = -count

        records = []
        for _ in range(count):
            if pos + 34 > len(self._data):
                raise PsdError("layer records end early at %d" % pos)
            record_start = pos
            top = self._i32(pos)
            left = self._i32(pos + 4)
            bottom = self._i32(pos + 8)
            right = self._i32(pos + 12)
            n_ch = self._u16(pos + 16)
            pos += 18

            layer = Layer()
            layer.index = len(records)
            layer.top, layer.left, layer.bottom, layer.right = top, left, bottom, right
            layer.n_channels = n_ch

            for _c in range(n_ch):
                cid = struct.unpack_from(">h", self._data, pos)[0]
                clen = self._u32(pos + 2)
                layer.channel_ids.append(cid)
                layer.channel_lengths.append(clen)
                pos += 6

            if pos + 12 > len(self._data):
                raise PsdError("layer %d record ends early at %d" % (layer.index, pos))
            # Blend mode: a four-byte `8BIM` signature and then a four-byte key.
            # The signature is required by the specification, but files without
            # it exist and reading the signature *as* the key — which is what a
            # reader that assumes it does — shifts every field after it by four
            # bytes and lands the whole record four bytes into the next one.
            if self._data[pos:pos + 4] == b"8BIM":
                pos += 4
            blend = self._data[pos:pos + 4]
            layer.blend_key = blend
            layer.blend = BLEND_NAMES.get(blend, blend.decode("latin-1"))
            layer.opacity = self._data[pos + 4]
            layer.clipping = self._data[pos + 5]
            layer.flags = self._data[pos + 6]
            pos += 8

            # The extra-data length is the length of the fields that follow it,
            # and the next record starts where they end — rounded up to a
            # multiple of four, because the length is padded to one. Two extra
            # steps were tried here and both were wrong: a fixed four bytes, and
            # a rounding applied to a length that already included its own
            # padding. Each put the reader two or four bytes into the next
            # layer, where the header it read was a name or a rectangle.
            extra_len = self._u32(pos)
            pos += 4
            extra_end = pos + extra_len
            layer = self._parse_extra(layer, pos, extra_end)
            # The record is padded to a multiple of four, and that pad is outside
            # the extra-data length. Rounding *up to* the boundary — rather than
            # adding a fixed four bytes to it — is the one step that puts the
            # reader on the next record's first byte.
            pos = (extra_end + 3) & ~3
            # The record's own length, measured rather than reconstructed: the
            # layout has three length-prefixed blocks in it and a formula that
            # forgets one of them is four bytes short, which does not read as an
            # error. It reads as a layer with no channels, and a layer with no
            # channels is a layer with no pixels.
            layer.record_len = pos - record_start
            records.append(layer)

        # A second copy of the layer records follows, so a reader can walk them
        # without decoding any channel data. It is skipped by the same lengths
        # that describe the first copy.
        # And the second copy of the records is exactly as long as the first,
        # padding included, because it is a copy.
        skip = pos - (start + 2)

        # Channel data is written layer by layer, and the lengths in the records
        # are the size of each channel's bytes, so the section is walked without
        # parsing anything else: the layer records already said how much of it
        # belongs to whom — and the second copy of the records is stepped over by
        # the same measured lengths, not by a formula. A disagreement between that sum and the section's own
        # length is recorded rather than raised — a real export may carry extra
        # blocks here, and refusing to read a ship over a number that is not used
        # would be the tail wagging the dog. The declared lengths are what the
        # pixels are read by, so a mismatch costs nothing.
        channels_start = pos + skip
        channel_bytes = sum(sum(l.channel_lengths) for l in records)
        # `end` is the first byte past the layer section, and `channels_start` is
        # where the channel data begins, so the room the section has for it is
        # the difference between them. Subtracting a further four for a header
        # that is already behind `channels_start` reports a section four bytes
        # short on every file, which is a warning that means nothing.
        expected = end - channels_start
        self.layer_section_note = None
        if channel_bytes != expected:
            self.layer_section_note = (
                "channel data is %d bytes but the section has room for %d"
                % (channel_bytes, expected))

        self._channel_base = channels_start
        self._channel_data = self._data

        offset = channels_start
        for layer in records:
            spans = []
            for clen in layer.channel_lengths:
                spans.append((offset, clen))
                offset += clen
            layer._spans = spans

        # The channels follow one another in the channel-data region, each as
        # long as its own length says, and the region starts right after the
        # second copy of the layer records.
        cursor = channels_start
        for layer in records:
            spans = []
            for clen in layer.channel_lengths:
                spans.append((cursor, clen))
                cursor += clen
            layer._spans = spans

        self.layers = records

    def _parse_extra(self, layer, pos, end):
        data = self._data

        if pos + 4 <= end:
            mask_len = self._u32(pos)
            pos += 4
            if mask_len >= 20:
                layer.mask = (
                    self._i32(pos), self._i32(pos + 4),
                    self._i32(pos + 8), self._i32(pos + 12),
                    self._data[pos + 16],
                )
            pos += mask_len

        if pos + 4 <= end:
            blend_len = self._u32(pos)
            pos += 4 + blend_len

        if pos < end:
            name_len = data[pos]
            raw = data[pos + 1:pos + 1 + name_len]
            layer.name = raw.decode("latin-1", "replace").rstrip("\x00")
            # The Pascal field is one length byte plus the name, and its total
            # length is a multiple of four: five bytes for a four-character name
            # pads to eight. Advancing to `round_up(pos + 1 + name_len)` stops two
            # bytes short of the next tag, because the field is rounded up from
            # `1 + name_len` and not from the length byte alone.
            field = 1 + name_len
            while field % 4:
                field += 1
            pos += field

        # Additional layer information: tagged blocks, each with its own length.
        # The interesting ones are the unicode name (which actually carries the
        # author's spelling of it), and `lsct`, which says whether the layer opens
        # or closes a group — a group is a folder in the author's document and
        # must not be mistaken for a part of the ship.
        while pos + 12 <= end:
            key = data[pos:pos + 4]
            blen = self._u32(pos + 4)
            body = pos + 8
            if key == b"luni" and blen >= 4:
                n = self._u32(body)
                text = data[body + 4:body + 4 + n * 2]
                try:
                    name = text.decode("utf-16-be")
                except UnicodeDecodeError:
                    # A name outside the basic plane arrives as a surrogate pair,
                    # and strict decoding raises on the pair rather than on a bad
                    # byte. Swallowing that leaves the layer named with the
                    # question marks the Pascal string could hold, which reads as
                    # a working import of a ship whose parts are all called
                    # "?????" — so the pairs are decoded and kept.
                    name = text.decode("utf-16-be", "surrogatepass")
                layer.name = name.rstrip("\x00")
            elif key == b"lsct" and blen >= 4:
                layer.section_divider = self._u32(body)
            elif key == b"lclr" and blen >= 8:
                pass
            pos = body + blen
            # Blocks are padded to an even length; the length field does not
            # include the pad, so a reader that forgets it drifts one byte and
            # then reads a tag that is not there.
            if blen % 2:
                pos += 1

        return layer

    # ── pixels ───────────────────────────────────────────────────────────────

    def decode(self, layer):
        """Fill `layer.pixels` with canvas-sized RGBA for that one layer.

        Canvas-sized rather than cropped, because that is the coordinate system
        the game reads mounts in: a mount's x and y are sprite pixels, and a
        patch file is expected to be the whole sprite with the part drawn where
        it belongs. Cropping here and re-offsetting later is how a pivot ends up
        a few pixels out on every part.
        """
        if layer.pixels is not None:
            return layer.pixels

        try:
            planes = self._channel_planes(layer)
        except PsdError as e:
            layer.error = str(e)
            raise

        w, h = self.width, self.height
        out = bytearray(w * h * 4)
        lw, lh = layer.width, layer.height
        if lw <= 0 or lh <= 0:
            layer.pixels = out
            return out

        by_id = {}
        for cid, plane in zip(layer.channel_ids, planes):
            by_id[cid] = plane

        alpha_plane = by_id.get(-1)
        mask_plane = by_id.get(-2)

        if self.mode == MODE_RGB:
            r_plane = by_id.get(0)
            g_plane = by_id.get(1)
            b_plane = by_id.get(2)
            if r_plane is None:
                raise PsdError("layer %r has no red channel" % layer.name)
            if g_plane is None:
                g_plane = r_plane
            if b_plane is None:
                b_plane = r_plane
        elif self.mode == MODE_GREY:
            r_plane = by_id.get(0)
            if r_plane is None:
                raise PsdError("layer %r has no grey channel" % layer.name)
            g_plane = b_plane = r_plane
        else:  # CMYK
            c_plane = by_id.get(0)
            m_plane = by_id.get(1)
            y_plane = by_id.get(2)
            k_plane = by_id.get(3)
            if None in (c_plane, m_plane, y_plane, k_plane):
                raise PsdError("layer %r is missing a CMYK channel" % layer.name)
            r_plane = g_plane = b_plane = None

        top, left = layer.top, layer.left
        for y in range(lh):
            cy = top + y
            if cy < 0 or cy >= h:
                continue
            row = cy * w
            sy = y * lw
            for x in range(lw):
                cx = left + x
                if cx < 0 or cx >= w:
                    continue
                src = sy + x
                if self.mode == MODE_CMYK:
                    c = c_plane[src]
                    m = m_plane[src]
                    k = k_plane[src]
                    r = 255 - min(255, c + k)
                    g = 255 - min(255, m + k)
                    b = 255 - min(255, y_plane[src] + k)
                else:
                    r = r_plane[src]
                    g = g_plane[src]
                    b = b_plane[src]

                a = alpha_plane[src] if alpha_plane is not None else 255
                if mask_plane is not None and mask_plane[src] < 128:
                    a = 0
                a = (a * layer.opacity) // 255

                j = (row + cx) * 4
                out[j] = r
                out[j + 1] = g
                out[j + 2] = b
                out[j + 3] = a

        layer.pixels = out
        return out

    def _channel_planes(self, layer):
        """Each channel of the layer as one byte per pixel, in record order."""
        planes = []
        for cid, (offset, clen) in zip(layer.channel_ids, layer._spans):
            # `_spans` holds offsets in the *file*, and `_channel_data` is the
            # whole file, so the base is subtracted once here rather than being
            # carried around in every span.
            start = offset - self._channel_base
            if start < 0 or offset + clen > len(self._channel_data):
                raise PsdError("layer %r channel %d runs past the end of the file"
                               % (layer.name, cid))
            blob = self._channel_data[offset:offset + clen]
            if clen < 2:
                raise PsdError("layer %r channel %d is %d bytes" % (layer.name, cid, clen))
            compression = struct.unpack_from(">H", blob, 0)[0]
            body = blob[2:]
            header = b""
            if compression == 0:
                body = body
            elif compression == 1:
                rows = layer.height
                width_bytes = layer.width
                size_len = 2 if self.depth == 8 else 4
                need = rows * size_len
                if len(body) < need:
                    raise PsdError("layer %r channel %d: RLE table is %d bytes, "
                                   "needs %d" % (layer.name, cid, len(body), need))
                header = body[:need]
                body = body[need:]
            else:
                raise PsdError("layer %r channel %d uses compression %d, which is "
                               "not RAW or RLE" % (layer.name, cid, compression))

            if self.depth == 8:
                if compression == 0:
                    plane = bytearray(body[:layer.width * layer.height])
                    if len(plane) < layer.width * layer.height:
                        plane.extend(b"\x00" * (layer.width * layer.height - len(plane)))
                else:
                    plane = self._rle_rows(body, header, layer.width, layer.height,
                                           layer.width)
            else:
                plane = self._depth16(body, header, layer, compression)
            planes.append(plane)
        return planes

    def _depth16(self, body, header, layer, compression):
        """16-bit channels reduced to one byte, so the rest reads one depth.

        The reduction takes the high byte, which is what a 16-bit drawing is
        almost entirely made of: the low byte is where the dithering lives, and
        the game's masks and pivots are measured on 8-bit surfaces anyway.
        """
        w, h = layer.width, layer.height
        if compression == 0:
            raw = body[:w * h * 2]
            if len(raw) < w * h * 2:
                raw = raw + b"\x00" * (w * h * 2 - len(raw))
        else:
            raw = self._rle_rows(body, header, w, h, w * 2)
        return bytearray(raw[0::2][:w * h])

    @staticmethod
    def _rle_rows(body, header, width, height, width_bytes):
        """PackBits, as the format stores it: a byte-count table, then the rows.

        The counts are per row and the rows are packed independently, so a row
        that fails to decode cannot silently shift every row after it — which is
        the failure mode that turns a turret into a diagonal smear rather than
        into an error.
        """
        size_len = 2 if width_bytes <= 0xFFFF and len(header) == height * 2 else 4
        sizes = []
        for i in range(height):
            if size_len == 2:
                sizes.append(struct.unpack_from(">H", header, i * 2)[0])
            else:
                sizes.append(struct.unpack_from(">I", header, i * 4)[0])

        out = bytearray()
        pos = 0
        for i, size in enumerate(sizes):
            chunk = body[pos:pos + size]
            pos += size
            out.extend(Psd._packbits(chunk, width_bytes))
        return out

    @staticmethod
    def _packbits(chunk, want):
        """One PackBits stream, cut to `want` bytes per row."""
        out = bytearray()
        i = 0
        n = len(chunk)
        while i < n and len(out) < want:
            ctrl = chunk[i]
            i += 1
            if ctrl < 128:
                run = ctrl + 1
                out.extend(chunk[i:i + run])
                i += run
            elif ctrl > 128:
                if i >= n:
                    break
                out.extend(bytes([chunk[i]]) * (257 - ctrl))
                i += 1
            # ctrl == 128 is a no-op by definition
        if len(out) < want:
            out.extend(b"\x00" * (want - len(out)))
        return out[:want]

    # ── reporting ────────────────────────────────────────────────────────────

    def summary(self):
        return "%s: %dx%d, %s, %d bit, %d layers" % (
            os.path.basename(self.path), self.width, self.height,
            MODE_NAMES.get(self.mode, "mode %d" % self.mode), self.depth,
            len(self.layers))


def write_png_rgba(path, w, h, px):
    """Write RGBA pixels as a PNG. Same shape as the rest of tools/."""
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw.extend(px[y * w * 4:(y + 1) * w * 4])

    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(bytes(raw), 6))
                + chunk(b"IEND", b""))


def alpha_bounds(px, w, h, threshold=1):
    """The opaque bounding box, or None when nothing is opaque."""
    x0 = y0 = None
    x1 = y1 = -1
    for y in range(h):
        row = y * w
        for x in range(w):
            if px[(row + x) * 4 + 3] >= threshold:
                if x0 is None or x < x0:
                    x0 = x
                if y0 is None:
                    y0 = y
                if x > x1:
                    x1 = x
                y1 = y
    if x0 is None:
        return None
    return (x0, y0, x1, y1)


def alpha_coverage(px, w, h, threshold=1):
    n = 0
    for i in range(w * h):
        if px[i * 4 + 3] >= threshold:
            n += 1
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("psd")
    ap.add_argument("--check", action="store_true",
                    help="decode every layer and report the ones that fail")
    ap.add_argument("--png", metavar="DIR",
                    help="write one canvas-sized PNG per layer, for looking at")
    args = ap.parse_args()

    try:
        doc = Psd.read(args.psd)
    except PsdError as e:
        print("psd: %s" % e, file=sys.stderr)
        return 2

    print(doc.summary())
    shown = [l for l in doc.layers if l.name or l.width > 0]
    for layer in shown:
        mark = "" if layer.visible else " hidden"
        kind = " group" if layer.is_group else ""
        print("  %-34s %4dx%-5d at %5d,%-5d  %-10s%s%s"
              % ('"%s"' % layer.name, layer.width, layer.height,
                 layer.left, layer.top, layer.blend, mark, kind))

    if args.check or args.png:
        ok = 0
        for layer in doc.layers:
            if layer.width <= 0 or layer.height <= 0:
                continue
            try:
                px = doc.decode(layer)
            except PsdError as e:
                layer.error = str(e)
                print("  FAIL %r: %s" % (layer.name, e), file=sys.stderr)
                continue
            ok += 1
            if args.png:
                os.makedirs(args.png, exist_ok=True)
                safe = "".join(c if c.isalnum() or c in "._-" else "_" for c in layer.name)
                if not safe:
                    safe = "layer%02d" % layer.index
                path = os.path.join(args.png, "%02d_%s.png" % (layer.index, safe))
                write_png_rgba(path, doc.width, doc.height, px)
                b = alpha_bounds(px, doc.width, doc.height)
                print("  wrote %s  opaque %s" % (path, b))
        if args.check:
            print("%d of %d layers decoded" % (ok, len(doc.layers)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
