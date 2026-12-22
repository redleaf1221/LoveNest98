#!/usr/bin/env python3
"""Convert Standard MIDI Files into quantized FM note events for bgm.c.

By default this regenerates ``src/bgm_data.h`` for every story track:

* title BGM   - Hotaru_No_Hikari-MB01.mid (kept on the existing music-box patch)
* gate BGM    - Ojousama's Daily Life.mid
* hall BGM    - Hotaru_No_Hikari-MB02.mid
* logo cue    - PC98_zhuanchang.mid
* chapter cue - kaichang5-1.mid

The MIDI is parsed only at build time.  The generated header contains flat,
time-quantized event lists for the YM2608 (PC-9801-86 OPNA) FM synth:

* The leading silent beats before the first note are trimmed.
* Times are quantized to 10 ms ticks (the PC-98 interval-timer unit).
* Overlapping notes are assigned to separate FM voices offline.
* A MIDI note carries the FM patch selected from its channel's GM program.
* Channel program changes are read from the MIDI, so GM instruments are
  followed per note rather than guessed globally.

Only the Python standard library is used.
"""

from __future__ import annotations

import argparse
import math
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path

PROJECT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = PROJECT / "src" / "bgm_data.h"

TICK_MS = 10
TICK_US = TICK_MS * 1000
MAX_VOICE_COUNT = 6

# YM2608 master clock (the PC-9801-86 uses a 7.9872 MHz crystal; FM uses
# the internally divided 3.9936 MHz clock in the F-number formula).
OPNA_CLOCK = 3_993_600.0
OPN_FNUM_MAX = 2047

EVENT_OFF = 0
EVENT_ON = 1

# Patch IDs shared with the patch table in src/bgm.c.  Keep these in the
# same order as fm_patches[] there.
PATCH_MUSICBOX = 0
PATCH_PIANO = 1
PATCH_MARIMBA = 2
PATCH_SQUARE = 3
PATCH_SAW = 4
PATCH_BASS = 5
PATCH_FX8 = 6

GM_PATCH_MAP = {
    0: PATCH_PIANO,
    12: PATCH_MARIMBA,
    80: PATCH_SQUARE,
    81: PATCH_SAW,
    98: PATCH_FX8,
}

# General MIDI family fallbacks for MIDI files whose exact program is not in
# the table above.  The five story MIDI files only use the exact entries, but
# keeping the families makes future edits to those MIDI files safe.
GM_PROGRAM_FALLBACKS = (
    (range(0, 8), PATCH_PIANO),       # piano family
    (range(8, 16), PATCH_MARIMBA),    # chromatic percussion family
    (range(32, 40), PATCH_BASS),      # bass family
    (range(80, 82), PATCH_SAW),       # synth lead family
    (range(96, 104), PATCH_FX8),      # synth effects family
)


@dataclass(frozen=True)
class SongSpec:
    symbol: str
    midi: str
    voice_count: int = MAX_VOICE_COUNT
    loop: bool = True
    polyphony_ducking: bool = False
    program_overrides: dict[int, int] = field(default_factory=dict)


# Order must match BGM_SONG_* in src/bgm.h.
PROJECT_SONGS = (
    SongSpec(
        "title",
        "Hotaru_No_Hikari-MB01.mid",
        voice_count=3,
        loop=True,
        polyphony_ducking=True,
        program_overrides={0: PATCH_MUSICBOX},
    ),
    SongSpec("ojousama", "Ojousama's Daily Life.mid"),
    SongSpec(
        "mb02",
        "Hotaru_No_Hikari-MB02.mid",
        program_overrides={0: PATCH_MUSICBOX},
    ),
    SongSpec("logo", "PC98_zhuanchang.mid", loop=False),
    SongSpec("chapter", "kaichang5-1.mid", loop=False),
)


@dataclass
class MidiNote:
    start_tick: int
    end_tick: int
    pitch: int
    velocity: int
    channel: int
    program: int = 0
    volume: int = 127


@dataclass
class TimedNote:
    start: int          # quantized ticks, relative to first note
    end: int
    pitch: int
    velocity: int
    channel: int
    program: int
    patch: int
    level: int = 100    # amplitude percentage (100 or 50)
    tl_add: int = 0     # extra OPNA total-level attenuation
    voice: int = 0
    block: int = 0
    fnum: int = 0


@dataclass
class BgmEvent:
    time: int
    kind: int
    voice: int
    patch: int
    block: int
    fnum: int
    tl_add: int


def read_vlq(data: bytes, pos: int) -> tuple[int, int]:
    value = 0
    for _ in range(4):
        byte = data[pos]
        pos += 1
        value = (value << 7) | (byte & 0x7F)
        if not (byte & 0x80):
            return value, pos
    raise ValueError("variable-length quantity is too long")


def parse_midi(path: Path) -> tuple[int, int, list[tuple[int, int, int, int, bytes]]]:
    """Return (format, division, events).

    Each event is (abs_tick, kind, value, velocity, raw_data).  ``kind`` is
    one of 0x51 (tempo), 0x80 (note off), 0x90 (note on) or 0xC0 (program
    change).  ``raw_data`` holds the MIDI channel for channel messages.
    """

    data = path.read_bytes()
    if data[:4] != b"MThd":
        raise ValueError(f"{path}: not a Standard MIDI File")
    header_len = struct.unpack(">I", data[4:8])[0]
    if header_len < 6:
        raise ValueError("invalid MThd header length")
    fmt, track_count, division = struct.unpack(">HHH", data[8:14])
    if fmt not in (0, 1):
        raise ValueError(f"unsupported SMF format {fmt}")
    if division & 0x8000:
        raise ValueError("SMPTE time divisions are not supported")

    pos = 8 + header_len
    tracks: list[list[tuple[int, int, int, int, bytes]]] = []
    for _ in range(track_count):
        if data[pos:pos + 4] != b"MTrk":
            raise ValueError("expected MTrk chunk")
        track_len = struct.unpack(">I", data[pos + 4:pos + 8])[0]
        track = data[pos + 8:pos + 8 + track_len]
        pos += 8 + track_len

        i = 0
        tick = 0
        running = None
        events: list[tuple[int, int, int, int, bytes]] = []
        while i < len(track):
            delta, i = read_vlq(track, i)
            tick += delta
            status = track[i]
            if status & 0x80:
                i += 1
                if status < 0xF0:
                    running = status
            else:
                if running is None:
                    raise ValueError("running status without a previous status")
                status = running

            if status == 0xFF:
                meta_type = track[i]
                i += 1
                length, i = read_vlq(track, i)
                meta = track[i:i + length]
                i += length
                running = None
                if meta_type == 0x51 and length == 3:
                    tempo = int.from_bytes(meta, "big")
                    events.append((tick, 0x51, tempo, 0, b""))
                elif meta_type == 0x2F:
                    break
            elif status in (0xF0, 0xF7):
                length, i = read_vlq(track, i)
                i += length
                running = None
            else:
                kind = status & 0xF0
                channel = status & 0x0F
                if kind in (0xC0, 0xD0):
                    value = track[i]
                    i += 1
                    if kind == 0xC0:
                        events.append((tick, 0xC0, value, 0, bytes([channel])))
                else:
                    pitch = track[i]
                    velocity = track[i + 1]
                    i += 2
                    if kind == 0x90 and velocity != 0:
                        events.append((tick, 0x90, pitch, velocity, bytes([channel])))
                    elif kind == 0x80 or (kind == 0x90 and velocity == 0):
                        events.append((tick, 0x80, pitch, 0, bytes([channel])))
                    elif kind == 0xB0:
                        # Controller number and value.  The converter only
                        # uses CC 7 (channel volume), but keeping the event
                        # makes the parser complete for other uses.
                        events.append((tick, 0xB0, pitch, velocity, bytes([channel])))
        tracks.append(events)

    merged: list[tuple[int, int, int, int, bytes]] = []
    for track in tracks:
        merged.extend(track)
    merged.sort(key=lambda ev: ev[0])  # stable, keeps track/file order per tick
    return fmt, division, merged


def collect_notes(events, division: int):
    tempo_events = sorted((e[0], e[2]) for e in events if e[1] == 0x51)
    if not tempo_events:
        tempo_events = [(0, 500000)]

    def tick_to_us(tick: int) -> int:
        tempo = 500000
        last_tick = 0
        last_us = 0
        for change_tick, change_tempo in tempo_events:
            if change_tick > tick:
                break
            last_us += (change_tick - last_tick) * tempo // division
            last_tick = change_tick
            tempo = change_tempo
        return last_us + (tick - last_tick) * tempo // division

    # Pair note-ons with note-offs per (channel, pitch).  At equal ticks,
    # close notes before opening new ones.
    order = sorted(
        (e for e in events if e[1] in (0x80, 0x90)),
        key=lambda e: (e[0], 0 if e[1] == 0x80 else 1),
    )
    active: dict[tuple[int, int], list[tuple[int, int]]] = {}
    notes: list[MidiNote] = []
    for tick, kind, pitch, velocity, raw in order:
        channel = raw[0] if raw else 0
        key = (channel, pitch)
        if kind == 0x90:
            active.setdefault(key, []).append((tick, velocity))
        else:
            pending = active.get(key)
            if pending:
                start_tick, start_velocity = pending.pop(0)
                notes.append(MidiNote(start_tick, tick, pitch, start_velocity,
                                      channel))
                if not pending:
                    del active[key]
    if active:
        raise ValueError(f"{len(active)} note(s) have no matching note-off")
    if not notes:
        raise ValueError("the MIDI contains no notes")

    # Resolve each note's GM program from the last program change at or
    # before its start.  The story MIDI files put one program per channel at
    # tick 0, but this also handles later program changes correctly.
    changes: dict[int, list[tuple[int, int]]] = {}
    for tick, kind, value, _velocity, raw in events:
        if kind == 0xC0:
            changes.setdefault(raw[0], []).append((tick, value))
    for channel_changes in changes.values():
        channel_changes.sort()

    def program_at(channel: int, tick: int) -> int:
        program = 0
        for change_tick, change_program in changes.get(channel, ()):
            if change_tick > tick:
                break
            program = change_program
        return program

    volumes: dict[int, list[tuple[int, int]]] = {}
    for tick, kind, controller, value, raw in events:
        if kind == 0xB0 and controller == 7:
            volumes.setdefault(raw[0], []).append((tick, value))
    for channel_changes in volumes.values():
        channel_changes.sort()

    def volume_at(channel: int, tick: int) -> int:
        volume = 127
        for change_tick, change_volume in volumes.get(channel, ()):
            if change_tick > tick:
                break
            volume = change_volume
        return volume

    for note in notes:
        note.program = program_at(note.channel, note.start_tick)
        note.volume = volume_at(note.channel, note.start_tick)
    return notes, tick_to_us, tempo_events[0][1]


def opna_block_fnum(pitch: int) -> tuple[int, int]:
    freq = 440.0 * (2.0 ** ((pitch - 69) / 12.0))
    for block in range(8):
        fnum = int(round(freq * 72.0 * (1 << (21 - block)) / OPNA_CLOCK))
        if 0 <= fnum <= OPN_FNUM_MAX:
            return block, fnum
    raise ValueError(f"pitch {pitch} is outside the OPNA range")


def volume_to_tl(volume: int) -> int:
    """Convert MIDI CC7 channel volume (0..127) to OPNA TL attenuation."""
    if volume <= 0:
        return 127
    if volume >= 127:
        return 0
    return int(round(-20.0 * math.log10(volume / 127.0) / 0.75))


def patch_for_program(program: int, overrides: dict[int, int] | None = None) -> int:
    if overrides and program in overrides:
        return overrides[program]
    if program in GM_PATCH_MAP:
        return GM_PATCH_MAP[program]
    for family, patch in GM_PROGRAM_FALLBACKS:
        if program in family:
            if patch == PATCH_SAW:
                return PATCH_SAW if program == 81 else PATCH_SQUARE
            return patch
    return PATCH_PIANO


def preprocess(mid_path: Path, spec: SongSpec | None = None,
               voice_count: int | None = None, duck: bool | None = None,
               loop: bool | None = None):
    spec = spec or SongSpec("single", mid_path.name)
    if voice_count is None:
        voice_count = spec.voice_count
    if duck is None:
        duck = spec.polyphony_ducking
    if loop is None:
        loop = spec.loop
    if not 1 <= voice_count <= MAX_VOICE_COUNT:
        raise ValueError(f"voice count {voice_count} is outside 1..{MAX_VOICE_COUNT}")

    fmt, division, events = parse_midi(mid_path)
    notes, tick_to_us, first_tempo = collect_notes(events, division)

    first_tick = min(n.start_tick for n in notes)
    last_tick = max(n.end_tick for n in notes)
    t0 = tick_to_us(first_tick)

    def quantize_tick(tick: int) -> int:
        us = tick_to_us(tick) - t0
        return (us + TICK_US // 2) // TICK_US

    timed: list[TimedNote] = []
    for n in notes:
        start = quantize_tick(n.start_tick)
        end = quantize_tick(n.end_tick)
        if end <= start:
            end = start + 1
        timed.append(TimedNote(start, end, n.pitch, n.velocity, n.channel,
                              n.program,
                              patch_for_program(n.program,
                                                spec.program_overrides),
                              tl_add=volume_to_tl(n.volume)))

    loop_ticks = max(n.end for n in timed)

    # Optional legacy polyphony balance: a note with a higher-pitched
    # overlapping note plays at 50% amplitude (about 6 dB quieter -> +8 OPNA
    # TL steps).  The title music-box uses this; the GM songs keep their
    # original chord balance.
    if duck:
        for a in timed:
            higher = any(
                b is not a and b.pitch > a.pitch and b.start < a.end and a.start < b.end
                for b in timed
            )
            if higher:
                a.level = 50
                a.tl_add = min(127, a.tl_add +
                               int(round(-20.0 * math.log10(a.level / 100.0) / 0.75)))

    # Offline voice separation.  Give each simultaneously sounding note a
    # different FM voice.  Among free voices, reuse the one idle the longest
    # so the previous release tail gets as much time as possible.
    by_start = sorted(timed, key=lambda n: (n.start, -n.pitch, n.end))
    voice_end = [0] * voice_count
    max_polyphony = 0
    for n in by_start:
        free = [v for v in range(voice_count) if voice_end[v] <= n.start]
        if free:
            v = min(free, key=lambda x: voice_end[x])
        else:
            v = min(range(voice_count), key=lambda x: voice_end[x])
        n.voice = v
        voice_end[v] = n.end
        active_now = sum(1 for x in timed if x.start <= n.start < x.end)
        max_polyphony = max(max_polyphony, active_now)

    for n in timed:
        n.block, n.fnum = opna_block_fnum(n.pitch)

    # Build note-off/note-on events; note-offs at a tick come before note-ons.
    evs: list[BgmEvent] = []
    for n in timed:
        evs.append(BgmEvent(n.end, EVENT_OFF, n.voice, n.patch, 0, 0, 0))
        evs.append(BgmEvent(n.start, EVENT_ON, n.voice, n.patch, n.block,
                            n.fnum, n.tl_add))
    evs.sort(key=lambda e: (e.time, e.kind, e.voice))

    # Sanity checks on the generated schedule.
    if max_polyphony > voice_count:
        raise ValueError(f"polyphony {max_polyphony} exceeds {voice_count} voices")
    for a in timed:
        for b in timed:
            if a is b:
                continue
            if a.voice == b.voice and a.start < b.end and b.start < a.end:
                raise ValueError("overlapping notes were assigned to the same voice")
    if min(e.time for e in evs) != 0:
        raise ValueError("quantization did not place the first event at tick 0")
    if max(e.time for e in evs) != loop_ticks:
        raise ValueError("loop length does not match the final event")

    patch_usage: dict[int, int] = {}
    for n in timed:
        patch_usage[n.patch] = patch_usage.get(n.patch, 0) + 1

    return {
        "format": fmt,
        "division": division,
        "tempo_us": first_tempo,
        "first_tick": first_tick,
        "last_tick": last_tick,
        "loop_ticks": loop_ticks,
        "bpm": 60_000_000.0 / first_tempo,
        "notes": timed,
        "events": evs,
        "max_polyphony": max_polyphony,
        "voice_count": voice_count,
        "loop": loop,
        "patch_usage": patch_usage,
        "spec": spec,
        "midi_name": mid_path.name,
    }


def format_events(events: list[BgmEvent]) -> str:
    lines = []
    for e in events:
        if e.kind == EVENT_OFF:
            lines.append(
                f"    {{ {e.time:4d}, 0, {e.voice}, 0, 0,    0, 0 }},"
            )
        else:
            lines.append(
                f"    {{ {e.time:4d}, 1, {e.voice}, {e.patch}, {e.block}, "
                f"{e.fnum:4d}, {e.tl_add:2d} }},"
            )
    return "\n".join(lines)


def song_comment(info) -> str:
    spec = info["spec"]
    midi_name = info["midi_name"]
    patch_text = ", ".join(
        f"{patch}:{count}" for patch, count in sorted(info["patch_usage"].items())
    )
    return f"""\
/*
 * {spec.symbol}: {midi_name}
 *   Tempo:         {info['bpm']:.2f} BPM, {info['tempo_us']} us/quarter
 *   Source PPQ:    {info['division']}
 *   Leading rest:  trimmed (first note at tick {info['first_tick']} moved to 0)
 *   Length:        {info['loop_ticks']} ticks ({info['loop_ticks'] * TICK_MS / 1000.0:.2f} s)
 *   Loop:          {'yes' if info['loop'] else 'no (one-shot cue)'}
 *   Notes:         {len(info['notes'])}
 *   Max polyphony: {info['max_polyphony']} ({info['voice_count']} FM voices available)
 *   Patch usage:   {patch_text}
 *   Polyphony:     {'lower overlapping notes use 50% amplitude (+8 TL)' if spec.polyphony_ducking else 'original chord balance'}
 */
"""


def write_project_header(infos: list[dict], out_path: Path) -> None:
    parts: list[str] = []
    parts.append(f"""\
/*
 * BGM data generated by tools/midi_to_bgm.py.  Do not edit by hand.
 *
 * Quantization: {TICK_MS} ms ticks
 * Song order:   title, ojousama, mb02, logo, chapter
 *               (must match BGM_SONG_* in src/bgm.h)
 */

#ifndef BGM_DATA_H
#define BGM_DATA_H

typedef struct {{
    unsigned short time;      /* quantized ticks from loop start */
    unsigned char kind;       /* 0 = note off, 1 = note on */
    unsigned char voice;      /* FM voice 0..5 */
    unsigned char patch;      /* GM patch id, see the table in src/bgm.c */
    unsigned char block;      /* note-on: FM block */
    unsigned short fnum;      /* note-on: FM F-number (0..2047) */
    unsigned char tl_add;     /* note-on: extra TL attenuation */
}} BgmEvent;

typedef struct {{
    const BgmEvent __far *events;
    unsigned short event_count;
    unsigned short loop_ticks;
    unsigned char loop;
}} BgmSong;

""")
    for info in infos:
        spec = info["spec"]
        parts.append(song_comment(info))
        parts.append(f"static const BgmEvent bgm_events_{spec.symbol}[] = {{\n")
        parts.append(format_events(info["events"]))
        parts.append("\n};\n\n")
    parts.append("static const BgmSong __far bgm_songs[] = {\n")
    for info in infos:
        spec = info["spec"]
        parts.append(
            f"    {{ bgm_events_{spec.symbol}, {len(info['events'])}, "
            f"{info['loop_ticks']}, {1 if info['loop'] else 0} }},\n"
        )
    parts.append("};\n\n#endif /* BGM_DATA_H */\n")
    out_path.write_text("".join(parts), encoding="utf-8", newline="\n")


def write_header(info, out_path: Path, mid_path: Path) -> None:
    """Write the old single-MIDI header form (useful for debugging)."""
    evs = info["events"]
    header = f"""\
/*
 * BGM data generated from {mid_path.name} by tools/midi_to_bgm.py.
 * Do not edit by hand.  This is the single-song debugging form; the game
 * uses the multi-song src/bgm_data.h generated by the default no-argument
 * invocation.
 *
 * Source:        {mid_path.name}
 * Tempo:         {info['bpm']:.2f} BPM, {info['tempo_us']} us/quarter
 * Source PPQ:    {info['division']}
 * Quantization:  {TICK_MS} ms ticks
 * Leading rest:  trimmed (first note at tick {info['first_tick']} moved to 0)
 * Loop length:   {info['loop_ticks']} ticks ({info['loop_ticks'] * TICK_MS / 1000.0:.2f} s)
 * Notes:         {len(info['notes'])}
 * Max polyphony: {info['max_polyphony']} (offline voice separation, {info['voice_count']} FM voices)
 */

#ifndef BGM_DATA_H
#define BGM_DATA_H

typedef struct {{
    unsigned short time;      /* quantized ticks from loop start */
    unsigned char kind;       /* 0 = note off, 1 = note on */
    unsigned char voice;      /* FM voice 0..5 */
    unsigned char patch;      /* GM patch id, see the table in src/bgm.c */
    unsigned char block;      /* note-on: FM block */
    unsigned short fnum;      /* note-on: FM F-number (0..2047) */
    unsigned char tl_add;     /* note-on: extra TL attenuation */
}} BgmEvent;

typedef struct {{
    const BgmEvent __far *events;
    unsigned short event_count;
    unsigned short loop_ticks;
    unsigned char loop;
}} BgmSong;

static const BgmEvent bgm_events_single[] = {{
{format_events(evs)}
}};

static const BgmSong __far bgm_songs[] = {{
    {{ bgm_events_single, {len(evs)}, {info['loop_ticks']}, 1 }},
}};

#endif /* BGM_DATA_H */
"""
    out_path.write_text(header, encoding="utf-8", newline="\n")


def print_info(info, out_path: Path) -> None:
    spec = info["spec"]
    print(f"[{spec.symbol}] source: {PROJECT / 'mus' / info['midi_name']}")
    print(f"  format {info['format']}, PPQ {info['division']}, tempo {info['bpm']:.2f} BPM")
    print(f"  trimmed leading silence: {info['first_tick']} ticks (now at 0)")
    print(f"  quantized to {TICK_MS} ms: {len(info['notes'])} notes, "
          f"{len(info['events'])} events, length {info['loop_ticks']} ticks "
          f"({info['loop_ticks'] * TICK_MS / 1000.0:.2f} s), "
          f"{'loop' if info['loop'] else 'one-shot'}")
    print(f"  maximum polyphony: {info['max_polyphony']}, FM voices used: {info['voice_count']}")
    print(f"  patch usage: {info['patch_usage']}")
    lower = [n for n in info["notes"] if n.level == 50]
    print(f"  notes at 50% amplitude: {len(lower)}")
    print(f"  wrote: {out_path}")


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("midi", nargs="?", default=None,
                        help="convert only this MIDI (debugging form)")
    parser.add_argument("output", nargs="?", default=None,
                        help="output header for the single-MIDI form")
    args = parser.parse_args(argv)

    if args.midi:
        mid_path = Path(args.midi).resolve()
        out_path = Path(args.output).resolve() if args.output else DEFAULT_OUT
        spec = SongSpec("single", mid_path.name)
        info = preprocess(mid_path, spec)
        write_header(info, out_path, mid_path)
        print_info(info, out_path)
        return 0

    infos = []
    for spec in PROJECT_SONGS:
        mid_path = PROJECT / "mus" / spec.midi
        info = preprocess(mid_path, spec)
        infos.append(info)
    write_project_header(infos, DEFAULT_OUT)
    for info in infos:
        print_info(info, DEFAULT_OUT)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv[1:]))
    except (OSError, ValueError, struct.error) as exc:
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(1)
