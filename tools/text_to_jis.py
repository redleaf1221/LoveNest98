#!/usr/bin/env python3
"""Convert a UTF-8 Japanese text file into PC-98 JIS X 0208 code tokens.

The runtime typewriter reads 16x16 glyphs through the PC-98 BIOS font call
(INT 18h AH=14h, DX=JIS code), so the text is stored as 16-bit JIS row/cell
codes.  Two control tokens are reserved:

  0xFFFE  newline
  0xFFFF  wait for a click

Markup: literal "{wait}" in the source file becomes the wait token.  A
newline becomes the newline token.  A single trailing newline at EOF is
ignored.  Only full-width JIS X 0208 characters are accepted for now.
"""

from __future__ import annotations

import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_INPUT = ROOT / "text" / "scene01.txt"
DEFAULT_OUTPUT = ROOT / "src" / "typewriter_text.h"

WAIT = 0xFFFF
NEWLINE = 0xFFFE


def shiftjis_to_jis(first: int, second: int) -> int:
    if 0x81 <= first <= 0x9F:
        row = (first - 0x81) * 2 + 0x21
    elif 0xE0 <= first <= 0xEF:
        row = (first - 0xE0) * 2 + 0x5F
    else:
        raise ValueError(f"not a Shift-JIS lead byte: 0x{first:02X}")

    if second >= 0x9F:
        row += 1
        cell = second - 0x9F + 0x21
    elif second >= 0x80:
        cell = second - 0x41 + 0x21
    else:
        cell = second - 0x40 + 0x21
    return (row << 8) | cell


def convert(text: str) -> list[int]:
    if text.endswith("\n"):
        text = text[:-1]
    tokens: list[int] = []
    i = 0
    while i < len(text):
        if text.startswith("{wait}", i):
            tokens.append(WAIT)
            i += len("{wait}")
            continue
        ch = text[i]
        i += 1
        if ch == "\r":
            continue
        if ch == "\n":
            tokens.append(NEWLINE)
            continue
        raw = ch.encode("shift_jis")
        if len(raw) == 1:
            raise ValueError(
                f"half-width character {ch!r} (0x{raw[0]:02X}) is not supported; "
                "use full-width JIS X 0208 characters"
            )
        if len(raw) != 2:
            raise ValueError(f"character {ch!r} is not a JIS X 0208 character")
        tokens.append(shiftjis_to_jis(raw[0], raw[1]))
    return tokens


def format_tokens(tokens: list[int]) -> str:
    lines = []
    for i in range(0, len(tokens), 8):
        chunk = tokens[i:i + 8]
        parts = []
        for token in chunk:
            if token == WAIT:
                parts.append("TW_TOKEN_WAIT")
            elif token == NEWLINE:
                parts.append("TW_TOKEN_NEWLINE")
            else:
                parts.append(f"0x{token:04X}")
        lines.append("    " + ", ".join(parts) + ",")
    return "\n".join(lines)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", nargs="?", default=str(DEFAULT_INPUT))
    parser.add_argument("output", nargs="?", default=str(DEFAULT_OUTPUT))
    args = parser.parse_args(argv)

    source = Path(args.input).resolve()
    target = Path(args.output).resolve()
    text = source.read_text(encoding="utf-8")
    tokens = convert(text)
    header = f"""\
/* Generated from {source.name} by tools/text_to_jis.py.  Do not edit. */
#ifndef TYPEWRITER_TEXT_H
#define TYPEWRITER_TEXT_H

#include "typewriter.h"

static const unsigned short typewriter_text[] = {{
{format_tokens(tokens)}
}};

#define TYPEWRITER_TEXT_LENGTH {len(tokens)}u

#endif /* TYPEWRITER_TEXT_H */
"""
    target.write_text(header, encoding="utf-8", newline="\n")
    print(f"source: {source}")
    print(f"tokens: {len(tokens)} (newlines {tokens.count(NEWLINE)}, waits {tokens.count(WAIT)})")
    print(f"wrote:  {target}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
