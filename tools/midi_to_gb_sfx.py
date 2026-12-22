#!/usr/bin/env python3
"""Convert the GB-style item jingle MIDI into YM2608 SSG note events.

This is an offline build step.  The generated header holds a short table of
quantized SSG tone-period changes; no MIDI parsing happens in the DOS program.
The leading silent beats are trimmed and times are quantized to 10 ms ticks.
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path

from midi_to_bgm import collect_notes, parse_midi

PROJECT = Path(__file__).resolve().parent.parent
DEFAULT_MID = PROJECT / "mus" / "GB-Action01-09(Item).mid"
DEFAULT_OUT = PROJECT / "src" / "gb_sfx_data.h"

TICK_US = 10_000
SSG_TONE_CLOCK = 3_993_600.0   # YM2608 SSG clock = 7.9872 MHz / 2
SSG_DIVIDER = 32.0             # tone frequency = clock / (32 * period)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("midi", nargs="?", default=str(DEFAULT_MID))
    parser.add_argument("output", nargs="?", default=str(DEFAULT_OUT))
    args = parser.parse_args(argv)

    mid_path = Path(args.midi).resolve()
    out_path = Path(args.output).resolve()
    _fmt, division, events = parse_midi(mid_path)
    notes, tick_to_us, tempo_us = collect_notes(events, division)
    first_tick = min(n.start_tick for n in notes)
    t0 = tick_to_us(first_tick)

    def quantize(tick: int) -> int:
        return (tick_to_us(tick) - t0 + TICK_US // 2) // TICK_US

    rows = []
    for n in sorted(notes, key=lambda x: (x.start_tick, x.pitch)):
        start = quantize(n.start_tick)
        end = quantize(n.end_tick)
        if end <= start:
            end = start + 1
        freq = 440.0 * (2.0 ** ((n.pitch - 69) / 12.0))
        period = int(round(SSG_TONE_CLOCK / (SSG_DIVIDER * freq)))
        if not (1 <= period <= 0xFFF):
            raise ValueError(f"note {n.pitch} gives invalid SSG period {period}")
        rows.append((end, 0, 0, n.pitch))       # note off first at equal ticks
        rows.append((start, 1, period, n.pitch))
    rows.sort(key=lambda r: (r[0], r[1]))
    loop_ticks = max(r[0] for r in rows)

    body = "\n".join(
        f"    {{ {t:3d}, {kind}, {period:4d}, {pitch:3d} }},"
        for t, kind, period, pitch in rows
    )
    text = f"""\
/*
 * GB-style item jingle generated from {mid_path.name}
 * by tools/midi_to_gb_sfx.py.  Do not edit by hand.
 *
 * Leading silence trimmed; times quantized to {TICK_US // 1000} ms ticks.
 * YM2608 SSG square-wave tone periods: period = 3993600 / (32 * frequency).
 * Event kind: 0 = note off, 1 = note on.
 */

#ifndef GB_SFX_DATA_H
#define GB_SFX_DATA_H

#define GB_SFX_EVENT_COUNT {len(rows)}
#define GB_SFX_LAST_TICK   {loop_ticks}

typedef struct {{
    unsigned short time;
    unsigned char kind;
    unsigned short period;
    unsigned char midi_note;
}} GbSfxEvent;

static const GbSfxEvent gb_sfx_events[GB_SFX_EVENT_COUNT] = {{
{body}
}};

#endif /* GB_SFX_DATA_H */
"""
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(text, encoding="utf-8", newline="\n")

    print(f"source: {mid_path}")
    print(f"tempo {60_000_000.0 / tempo_us:.2f} BPM, {len(notes)} notes, "
          f"{len(rows)} events, last tick {loop_ticks}")
    for n in sorted(notes, key=lambda x: x.start_tick):
        start = quantize(n.start_tick)
        end = quantize(n.end_tick)
        freq = 440.0 * (2.0 ** ((n.pitch - 69) / 12.0))
        period = int(round(SSG_TONE_CLOCK / (SSG_DIVIDER * freq)))
        print(f"  ticks {start:3d}..{end:3d}  pitch {n.pitch:3d}  "
              f"{freq:7.2f} Hz  period {period}")
    print(f"wrote: {out_path}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv[1:]))
    except (OSError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(1)
