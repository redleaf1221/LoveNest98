#!/usr/bin/env python3
"""Convert a 16-color indexed PNG into PC-98 4-plane graphics data.

PC-9801/PC-9821 640x400 16-color graphics use four bitplanes (B, R, G, E)
of 80 bytes per scanline.  This script reads the PNG, validates that it is
a 400x250, 8-bit indexed image with a 16-entry palette, and emits C arrays
for the four planes plus the quantized PC-98 GRB palette.
"""

from __future__ import annotations

import hashlib
import struct
import sys
import zlib
from pathlib import Path

EXPECTED_WIDTH = 400
EXPECTED_HEIGHT = 250
EXPECTED_COLORS = 16


def read_png(path: Path) -> tuple[int, int, bytes, list[tuple[int, int, int]], bytes]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG file")

    pos = 8
    width = height = None
    palette = None
    trns = None
    idat = bytearray()
    seen_iend = False

    while pos < len(data):
        if pos + 8 > len(data):
            raise ValueError("truncated PNG chunk header")
        length, ctype = struct.unpack(">I4s", data[pos:pos + 8])
        pos += 8
        chunk = data[pos:pos + length]
        if len(chunk) != length:
            raise ValueError("truncated PNG chunk")
        pos += length
        crc = data[pos:pos + 4]
        if len(crc) != 4:
            raise ValueError("truncated PNG CRC")
        if zlib.crc32(ctype + chunk) & 0xFFFFFFFF != struct.unpack(">I", crc)[0]:
            raise ValueError(f"bad CRC on PNG chunk {ctype!r}")
        pos += 4

        if ctype == b"IHDR":
            (width, height, bit_depth, color_type, compression,
             filter_method, interlace) = struct.unpack(">IIBBBBB", chunk)
            if bit_depth != 8:
                raise ValueError(f"unsupported PNG bit depth {bit_depth}")
            if color_type != 3:
                raise ValueError(f"PNG is not indexed color (color type {color_type})")
            if compression != 0 or filter_method != 0:
                raise ValueError("unsupported PNG compression/filter method")
            if interlace != 0:
                raise ValueError("interlaced PNGs are not supported")
        elif ctype == b"PLTE":
            if length % 3 != 0:
                raise ValueError("invalid PNG palette length")
            palette = [tuple(chunk[i:i + 3]) for i in range(0, length, 3)]
        elif ctype == b"tRNS":
            trns = chunk
        elif ctype == b"IDAT":
            idat.extend(chunk)
        elif ctype == b"IEND":
            seen_iend = True
            break

    if not seen_iend:
        raise ValueError("PNG has no IEND chunk")
    if width is None or height is None or palette is None:
        raise ValueError("PNG is missing IHDR or PLTE")

    if (width, height) != (EXPECTED_WIDTH, EXPECTED_HEIGHT):
        raise ValueError(
            f"expected {EXPECTED_WIDTH}x{EXPECTED_HEIGHT}, got {width}x{height}"
        )
    if len(palette) != EXPECTED_COLORS:
        raise ValueError(
            f"expected a {EXPECTED_COLORS}-entry palette, got {len(palette)}"
        )
    if trns is not None and any(v != 255 for v in trns):
        raise ValueError("transparent palette entries are not supported")

    raw = zlib.decompress(bytes(idat))
    stride = width + 1
    if len(raw) != stride * height:
        raise ValueError("unexpected decompressed PNG data size")

    pixels = bytearray(width * height)
    prev = bytearray(width)

    for y in range(height):
        base = y * stride
        flt = raw[base]
        line = bytearray(raw[base + 1:base + stride])
        if flt == 0:
            pass
        elif flt == 1:  # Sub
            for x in range(1, width):
                line[x] = (line[x] + line[x - 1]) & 0xFF
        elif flt == 2:  # Up
            for x in range(width):
                line[x] = (line[x] + prev[x]) & 0xFF
        elif flt == 3:  # Average
            for x in range(width):
                left = line[x - 1] if x else 0
                line[x] = (line[x] + ((left + prev[x]) >> 1)) & 0xFF
        elif flt == 4:  # Paeth
            for x in range(width):
                a = line[x - 1] if x else 0
                b = prev[x]
                c = prev[x - 1] if x else 0
                p = a + b - c
                pa = abs(p - a)
                pb = abs(p - b)
                pc = abs(p - c)
                pred = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pred) & 0xFF
        else:
            raise ValueError(f"unsupported PNG filter type {flt} on row {y}")

        if any(v >= EXPECTED_COLORS for v in line):
            raise ValueError(f"row {y} contains a palette index >= {EXPECTED_COLORS}")
        pixels[y * width:(y + 1) * width] = line
        prev = line

    return width, height, bytes(pixels), palette, data


def to_pc98_nibble(value: int) -> int:
    """Quantize an 8-bit RGB component to the PC-98 4-bit DAC range."""
    return (value * 15 + 127) // 255


def format_bytes(values: bytes, indent: str = "    ") -> str:
    lines = []
    for i in range(0, len(values), 16):
        chunk = values[i:i + 16]
        lines.append(indent + ", ".join(f"0x{v:02X}" for v in chunk) + ",")
    return "\n".join(lines)


def write_outputs(
    png_path: Path,
    width: int,
    height: int,
    pixels: bytes,
    palette: list[tuple[int, int, int]],
    png_bytes: bytes,
    out_c: Path,
    out_h: Path,
) -> None:
    row_bytes = width // 8
    plane_bytes = row_bytes * height
    planes = [bytearray(plane_bytes) for _ in range(4)]

    for y in range(height):
        row_base = y * row_bytes
        for x in range(width):
            color = pixels[y * width + x]
            offset = row_base + (x >> 3)
            mask = 0x80 >> (x & 7)
            if color & 0x01:
                planes[0][offset] |= mask  # B
            if color & 0x02:
                planes[1][offset] |= mask  # R
            if color & 0x04:
                planes[2][offset] |= mask  # G
            if color & 0x08:
                planes[3][offset] |= mask  # E

    grb = [
        (to_pc98_nibble(rgb[1]), to_pc98_nibble(rgb[0]), to_pc98_nibble(rgb[2]))
        for rgb in palette
    ]
    sha = hashlib.sha256(png_bytes).hexdigest()

    header = f"""\
/* Generated from {png_path.name} by tools/png_to_pc98.py. Do not edit. */
#ifndef TITLE_SCREEN_H
#define TITLE_SCREEN_H

#define TITLE_WIDTH       {width}
#define TITLE_HEIGHT      {height}
#define TITLE_ROW_BYTES   {row_bytes}
#define TITLE_PLANE_BYTES {plane_bytes}

/* Each plane is 1bpp, MSB = leftmost pixel, rows top to bottom. */
extern const unsigned char __far title_plane_b[TITLE_PLANE_BYTES];
extern const unsigned char __far title_plane_r[TITLE_PLANE_BYTES];
extern const unsigned char __far title_plane_g[TITLE_PLANE_BYTES];
extern const unsigned char __far title_plane_e[TITLE_PLANE_BYTES];

/* PC-98 analog palette, quantized to 4 bits per component: {{ G, R, B }}. */
extern const unsigned char __far title_palette[16][3];

#endif /* TITLE_SCREEN_H */
"""
    source_parts = [f"""\
/*
 * PC-98 graphics data generated from {png_path.name} by tools/png_to_pc98.py.
 * Source SHA-256: {sha}
 *
 * Plane order: B (bit 0), R (bit 1), G (bit 2), E (bit 3).
 */

#include "title_screen.h"

"""]
    names = ("b", "r", "g", "e")
    for name, plane in zip(names, planes):
        source_parts.append(
            f"const unsigned char __far title_plane_{name}[TITLE_PLANE_BYTES] = {{\n"
            f"{format_bytes(bytes(plane))}\n"
            "};\n\n"
        )
    source_parts.append(
        "const unsigned char __far title_palette[16][3] = {\n"
        + "".join(f"    {{ {g:2d}, {r:2d}, {b:2d} }},\n" for g, r, b in grb)
        + "};\n"
    )

    out_h.parent.mkdir(parents=True, exist_ok=True)
    out_c.parent.mkdir(parents=True, exist_ok=True)
    out_h.write_text(header, encoding="utf-8", newline="\n")
    out_c.write_text("".join(source_parts), encoding="utf-8", newline="\n")

    print(f"source: {png_path}")
    print(f"image:  {width}x{height}, 16 colors")
    print("palette (PNG RGB -> PC-98 GRB 4-bit):")
    for index, (rgb, (g, r, b)) in enumerate(zip(palette, grb)):
        print(f"  {index:2d}: {rgb} -> G={g:X} R={r:X} B={b:X}")
    print(f"wrote:  {out_c}")
    print(f"wrote:  {out_h}")


def main(argv: list[str]) -> int:
    root = Path(__file__).resolve().parent.parent
    png_path = Path(argv[1]).resolve() if len(argv) > 1 else root / "imgs" / "title_screen.png"
    out_c = Path(argv[2]).resolve() if len(argv) > 2 else root / "src" / "title_screen.c"
    out_h = Path(argv[3]).resolve() if len(argv) > 3 else root / "src" / "title_screen.h"

    width, height, pixels, palette, png_bytes = read_png(png_path)
    write_outputs(png_path, width, height, pixels, palette, png_bytes, out_c, out_h)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv))
    except (OSError, ValueError, zlib.error) as exc:
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(1)
