#!/usr/bin/env python3
"""Build the 8-bit PCM sound-effect resource for the PC-9801-86 PCM FIFO.

The five story sound effects are decoded from their MP3 source files with
ffmpeg, trimmed/faded and stored as signed 8-bit mono samples at 11025 Hz.
The same resource also contains short synthesized, formant-based "girl voice"
blips used by Aoi's typewriter.  The game streams the effects and mixes the
blips in software while writing to the 86-PCM FIFO.

Outputs:
  LOVENEST.SND   raw signed 8-bit sample data
  src/sfx_data.h generated descriptors (offsets/lengths) for pcm86.c

Only the Python standard library, numpy and ffmpeg are used.
"""

from __future__ import annotations

import argparse
import math
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np

PROJECT = Path(__file__).resolve().parent.parent
DEFAULT_SOUND = PROJECT / "LOVENEST.SND"
DEFAULT_HEADER = PROJECT / "src" / "sfx_data.h"

SR = 11025
TARGET_PEAK = 0.70
VOICE_PEAK = 0.30
VOICE_DURATION = 0.045


@dataclass(frozen=True)
class SeSpec:
    symbol: str
    filename: str


# This order must match PCM_SAMPLE_* in src/pcm86.h.
SE_SPECS = (
    SeSpec("clock_bell", "clock_bell.mp3"),
    SeSpec("switch1", "switch1.mp3"),
    SeSpec("walk", "walk.mp3"),
    SeSpec("walk_2", "walk_2.mp3"),
    SeSpec("church_bell", "Church_Bell03-05(Far-High-Mid).mp3"),
)


@dataclass(frozen=True)
class VoiceVariant:
    name: str
    f0_start: float
    f0_end: float
    # (centre Hz, bandwidth Hz, relative amplitude) for F1, F2 and F3.
    formants: tuple[tuple[float, float, float], ...]


# One bright, high-pitched syllable is enough for the typewriter; a single
# repeated blip stays consistent rather than cycling through vowel colours.
VOICE_VARIANTS = (
    VoiceVariant("voice", 420.0, 380.0,
                 ((900.0, 110.0, 1.0), (1600.0, 150.0, 0.60),
                  (3100.0, 200.0, 0.25))),
)


def ffmpeg_decode_mono(path: Path) -> np.ndarray:
    """Decode *path* to mono 11025 Hz s16 and return normalized float samples."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise RuntimeError("ffmpeg was not found on PATH")
    if not path.is_file():
        raise FileNotFoundError(f"source audio not found: {path}")
    result = subprocess.run(
        [
            ffmpeg, "-v", "error", "-i", str(path),
            "-ac", "1", "-ar", str(SR), "-f", "s16le", "-",
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    if result.returncode != 0:
        message = result.stderr.decode("utf-8", "replace").strip()
        raise RuntimeError(f"ffmpeg failed for {path.name}: {message}")
    raw = np.frombuffer(result.stdout, dtype="<i2")
    if raw.size == 0:
        raise RuntimeError(f"ffmpeg produced no samples for {path.name}")
    return raw.astype(np.float64) / 32768.0


def trim_silence(x: np.ndarray, head_ms: float = 20.0,
                 tail_ms: float = 30.0,
                 threshold_db: float = -55.0) -> np.ndarray:
    """Trim leading/trailing silence, keeping a small margin around content."""
    window = max(1, SR // 100)                 # 10 ms RMS windows
    count = x.size // window
    if count == 0:
        return x
    blocks = x[:count * window].reshape(count, window)
    rms = np.sqrt(np.mean(blocks * blocks, axis=1))
    threshold = 10.0 ** (threshold_db / 20.0)
    active = np.flatnonzero(rms > threshold)
    if active.size == 0:
        raise RuntimeError("sound effect contains only silence")
    first = int(active[0])
    last = int(active[-1])
    start = max(0, (first - 2) * window)
    end = min(x.size, (last + 3) * window)
    # Keep the requested margins, but do not throw away an existing fade.
    start = max(0, start - int(SR * head_ms / 1000.0))
    end = min(x.size, end + int(SR * tail_ms / 1000.0))
    return x[start:end]


def apply_fades(x: np.ndarray, fade_in_ms: float = 3.0,
                fade_out_ms: float = 20.0) -> np.ndarray:
    y = x.copy()
    fade_in = min(int(SR * fade_in_ms / 1000.0), y.size // 4)
    fade_out = min(int(SR * fade_out_ms / 1000.0), y.size // 4)
    if fade_in > 0:
        y[:fade_in] *= np.linspace(0.0, 1.0, fade_in, endpoint=False)
    if fade_out > 0:
        y[-fade_out:] *= np.linspace(1.0, 0.0, fade_out, endpoint=False)
    return y


def normalize_peak(x: np.ndarray, target: float) -> np.ndarray:
    peak = float(np.max(np.abs(x))) if x.size else 0.0
    if peak <= 0.0:
        raise RuntimeError("cannot normalize a silent sample")
    return x * (target / peak)


def encode_s8(x: np.ndarray) -> bytes:
    """Convert normalized float samples to signed 8-bit PCM."""
    q = np.rint(np.clip(x, -1.0, 1.0) * 127.0)
    return q.astype(np.int8).tobytes()


def make_voice_blips() -> tuple[list[bytes], list[tuple[int, int]]]:
    rng = np.random.default_rng(0x5A17)
    blips: list[bytes] = []
    descriptors: list[tuple[int, int]] = []
    total = 0
    for index, variant in enumerate(VOICE_VARIANTS):
        n = int(SR * VOICE_DURATION)
        t = np.arange(n, dtype=np.float64) / SR
        u = t / VOICE_DURATION
        f0 = variant.f0_start + (variant.f0_end - variant.f0_start) * u
        # Very light vibrato keeps the short vowel from sounding static.
        f0 *= 1.0 + 0.008 * np.sin(2.0 * math.pi * 31.0 * t + index)
        phase = 2.0 * math.pi * np.cumsum(f0) / SR

        # The first part glides from a neutral schwa-like position into the
        # target vowel.  It gives the blip a speech-like onset.
        glide = np.clip(u / 0.32, 0.0, 1.0)
        glide = glide * glide * (3.0 - 2.0 * glide)
        neutral = (520.0, 1350.0, 2700.0)
        formants = []
        for (target_f, bandwidth, amplitude), neutral_f in zip(
                variant.formants, neutral):
            formants.append((neutral_f + (target_f - neutral_f) * glide,
                             bandwidth, amplitude))

        y = np.zeros(n, dtype=np.float64)
        max_k = int(4600.0 / float(np.min(f0)))
        for k in range(1, max_k + 1):
            f = k * f0
            weight = np.zeros(n, dtype=np.float64)
            for centres, bandwidth, amplitude in formants:
                weight += amplitude / (1.0 + ((f - centres) / bandwidth) ** 2)
            y += (weight / (k ** 1.10)) * np.sin(k * phase)

        # Tiny band-limited breath noise, only at the start of the syllable.
        noise = rng.standard_normal(n)
        # A simple high-pass difference and low-pass smoothing keep this out
        # of the low frequency region.
        noise = np.diff(noise, prepend=noise[0])
        smooth = 0.0
        for i in range(n):
            smooth += 0.45 * (noise[i] - smooth)
            noise[i] = smooth
        burst = np.exp(-t / 0.006)
        y += 0.025 * noise * burst

        envelope = np.ones(n, dtype=np.float64)
        attack = int(SR * 0.004)
        release = int(SR * 0.012)
        envelope[:attack] = np.linspace(0.0, 1.0, attack, endpoint=False)
        envelope[-release:] *= np.linspace(1.0, 0.0, release, endpoint=False)
        y *= envelope
        y -= float(np.mean(y))
        y = normalize_peak(y, VOICE_PEAK)
        data = encode_s8(y)
        blips.append(data)
        descriptors.append((total, len(data)))
        total += len(data)
    return blips, descriptors


def build_se_samples() -> tuple[list[bytes], list[tuple[int, int]]]:
    samples: list[bytes] = []
    lengths: list[int] = []
    for spec in SE_SPECS:
        path = PROJECT / "mus" / spec.filename
        x = ffmpeg_decode_mono(path)
        x = trim_silence(x)
        x = x - float(np.mean(x))
        x = apply_fades(x)
        x = normalize_peak(x, TARGET_PEAK)
        data = encode_s8(x)
        samples.append(data)
        lengths.append(len(data))
        print(f"{spec.symbol}: {len(data) / SR:.3f} s, "
              f"{len(data)} bytes, peak {TARGET_PEAK:.2f}")
    return samples, lengths


def write_header(voice_lengths: list[int], voice_offsets: list[int],
                 voice_total: int,
                 sample_lengths: list[int], sample_offsets: list[int],
                 file_total: int, out_path: Path) -> None:
    lines: list[str] = []
    lines.append("/*\n")
    lines.append(" * Generated by tools/build_sfx_samples.py.  Do not edit.\n")
    lines.append(" *\n")
    lines.append(" * Signed 8-bit mono samples at 11025 Hz.  Voice blips occupy\n")
    lines.append(" * file offset 0 and are preloaded by pcm86_init(); the five story\n")
    lines.append(" * effects are streamed from LOVENEST.SND by pcm86.c.\n")
    lines.append(" */\n\n")
    lines.append("#ifndef SFX_DATA_H\n")
    lines.append("#define SFX_DATA_H\n\n")
    lines.append(f"#define SFX_SAMPLE_RATE_HZ        {SR}u\n")
    lines.append(f"#define SFX_SAMPLE_COUNT          {len(SE_SPECS)}u\n")
    lines.append(f"#define SFX_VOICE_BLIP_COUNT      {len(voice_lengths)}u\n")
    lines.append(f"#define SFX_VOICE_BLIP_BYTES      {voice_total}u\n")
    lines.append(f"#define SFX_DATA_TOTAL_BYTES      {file_total}u\n\n")
    lines.append("typedef struct {\n")
    lines.append("    unsigned long offset;\n")
    lines.append("    unsigned long length;\n")
    lines.append("} SfxSampleDesc;\n\n")
    lines.append("/* Voice blip offsets are relative to the loaded blip buffer. */\n")
    lines.append("static const SfxSampleDesc sfx_voice_blip_descs[] = {\n")
    for offset, length in zip(voice_offsets, voice_lengths):
        lines.append(f"    {{ {offset:6d}UL, {length:5d}UL }},\n")
    lines.append("};\n\n")
    lines.append("/* Story effect offsets are absolute LOVENEST.SND file offsets. */\n")
    lines.append("static const SfxSampleDesc sfx_sample_descs[] = {\n")
    for offset, length in zip(sample_offsets, sample_lengths):
        lines.append(f"    {{ {offset:6d}UL, {length:5d}UL }},\n")
    lines.append("};\n\n")
    lines.append("#endif /* SFX_DATA_H */\n")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("".join(lines), encoding="utf-8", newline="\n")


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sound", nargs="?", default=str(DEFAULT_SOUND),
                        help="output LOVENEST.SND path")
    parser.add_argument("header", nargs="?", default=str(DEFAULT_HEADER),
                        help="output generated header path")
    args = parser.parse_args(argv)
    sound_path = Path(args.sound).resolve()
    header_path = Path(args.header).resolve()

    voice_blips, voice_desc = make_voice_blips()
    se_samples, se_lengths = build_se_samples()

    voice_chunks: list[bytes] = []
    for data in voice_blips:
        voice_chunks.append(data)
    voice_total = sum(len(d) for d in voice_chunks)
    voice_offsets = [off for off, _ in voice_desc]
    voice_lengths = [length for _, length in voice_desc]

    sample_offsets: list[int] = []
    cursor = voice_total
    for data in se_samples:
        sample_offsets.append(cursor)
        cursor += len(data)
    file_total = cursor

    with sound_path.open("wb") as f:
        for data in voice_chunks:
            f.write(data)
        for data in se_samples:
            f.write(data)

    write_header(voice_lengths, voice_offsets, voice_total,
                 se_lengths, sample_offsets, file_total, header_path)
    print(f"voice blips: {len(voice_chunks)} clips, {voice_total} bytes")
    print(f"story effects: {sum(se_lengths)} bytes")
    print(f"wrote {sound_path} ({file_total} bytes)")
    print(f"wrote {header_path}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv[1:]))
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(1)
