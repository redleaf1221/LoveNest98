#!/usr/bin/env python3
"""Compile the small assembly-like LoveNest story script into the story VM.

Source file: text/scene01.scene.

The script compiler intentionally does not read GameCreator JSON.  It accepts
the hand-authored language documented in DESIGN.md and emits:

  src/scene_script.c/h   VM commands, text tokens, choice targets
  src/font_data.c/h     12px glyph subset used by the script

Text tags:
  {k}        wait for a key (and show the Skip/heart icon)
  {p}        300 ms pause
  {date}     system date, formatted as X月X日
  {player}   C constant (redleaf)
  {pronoun}  C constant (他)
Newlines are written as \\n in source strings.
"""

from __future__ import annotations

from pathlib import Path
import argparse
import re

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "src"
TEXT = ROOT / "text" / "scene01.scene"
FONT_PATH = ROOT / "fonts" / "pixel_12px.ttf"
FONT_SIZE = 12
# The bundled RoundPix face is missing U+612B (愫) and U+66A7 (暧), both used
# by the source text.  Use the Windows 12px SimSun face only for glyphs that
# RoundPix does not contain; all other glyphs stay in the pixel face.
FALLBACK_FONT_PATH = Path("C:/Windows/Fonts/simsun.ttc")
CHAPTER_TEXT = ("~第00幕~", "与她的『终末』")

# Values emitted into the upper half of the unsigned-short token space.
TOK_PAUSE = 0xFFF0
TOK_WAIT = 0xFFF1
TOK_DATE = 0xFFF4
TOK_NEWLINE = 0xFFF5
TOK_PLAYER = 0xFFF6
TOK_PRONOUN = 0xFFF7
SPECIAL_TOKENS = {TOK_PAUSE, TOK_WAIT, TOK_DATE, TOK_NEWLINE, TOK_PLAYER, TOK_PRONOUN}

# Character codepoints used by C-side interpolations and by the name line.
PLAYER_TEXT = "redleaf"
PRONOUN_TEXT = "他"
FIXED_TEXT = "月日【】： "
FIXED_CHARS = set(PLAYER_TEXT + PRONOUN_TEXT + FIXED_TEXT + "0123456789")

# Background order must match tools/build_story_assets.py BG_FILES.
BG_IDS = {
    "back_room": 0,
    "back_xm": 1,
    "back_mk": 2,
    "back_zl": 3,
    "back_litang": 4,
    "back_mk2": 5,
    "back_xm1": 6,
    "back_qz1": 7,
    # Runtime-only sentinel: an all-black background, used for wipe-to-black.
    "black": 0xFF,
}

STORY_OPS = [
    "STORY_OP_END",
    "STORY_OP_FRAME",
    "STORY_OP_LOGO",
    "STORY_OP_WAIT",
    "STORY_OP_CHAPTER",
    "STORY_OP_ROOM",
    "STORY_OP_SCENE",
    "STORY_OP_SHOW_AVATAR",
    "STORY_OP_HIDE_AVATAR",
    "STORY_OP_AVATAR_ACTION",
    "STORY_OP_AVATAR_BLUSH",
    "STORY_OP_NAME",
    "STORY_OP_SAY",
    "STORY_OP_CHOICE",
    "STORY_OP_JUMP",
    "STORY_OP_PLAY_BGM",
    "STORY_OP_STOP_BGM",
    "STORY_OP_PLAY_SE",
    "STORY_OP_STOP_SE",
]
OP = {name: i for i, name in enumerate(STORY_OPS)}

TAG_TOKENS = {
    "k": TOK_WAIT,
    "p": TOK_PAUSE,
    "date": TOK_DATE,
    "player": TOK_PLAYER,
    "pronoun": TOK_PRONOUN,
}


class CompileError(Exception):
    pass


def parse_quoted_prefix(text):
    """Return (decoded string, remainder) for a double-quoted literal."""
    if not text.startswith('"'):
        raise CompileError(f"expected quoted string: {text!r}")
    out = []
    i = 1
    while i < len(text):
        ch = text[i]
        if ch == "\\":
            if i + 1 >= len(text):
                raise CompileError(f"trailing backslash in string: {text!r}")
            nxt = text[i + 1]
            if nxt == "n":
                out.append("\n")
            elif nxt == '"':
                out.append('"')
            elif nxt == "\\":
                out.append("\\")
            elif nxt == "t":
                out.append("\t")
            else:
                raise CompileError(f"unknown escape \\{nxt} in {text!r}")
            i += 2
            continue
        if ch == '"':
            return "".join(out), text[i + 1:]
        out.append(ch)
        i += 1
    raise CompileError(f"unterminated string: {text!r}")


def string_to_tokens(text, allow_tags=True):
    tokens = []
    i = 0
    while i < len(text):
        ch = text[i]
        if ch == "\n":
            tokens.append(TOK_NEWLINE)
            i += 1
            continue
        if ch == "{" and allow_tags:
            j = text.find("}", i + 1)
            if j < 0:
                raise CompileError(f"unterminated text tag in {text!r}")
            tag = text[i + 1:j]
            if tag not in TAG_TOKENS:
                raise CompileError(f"unknown text tag {{{tag}}}")
            tokens.append(TAG_TOKENS[tag])
            i = j + 1
            continue
        tokens.append(ord(ch))
        i += 1
    return tokens


class Compiler:
    def __init__(self):
        self.commands = []       # mutable [op, arg, a, b]
        self.labels = {}
        self.pending_jumps = []
        self.pending_options = []  # (option list, target label)
        self.text_tokens = []
        self.choices = []        # list of dicts: {"options": [[start, length, target]]}
        self.bgm_ids = {}
        self.se_ids = {}

    # ---- emission helpers -------------------------------------------------
    def add_op(self, name, arg=0, a=0, b=0):
        self.commands.append([OP[name], arg, a, b])
        return len(self.commands) - 1

    def add_text(self, tokens):
        start = len(self.text_tokens)
        self.text_tokens.extend(tokens)
        return start, len(tokens)

    def add_string(self, text, allow_tags=True):
        return self.add_text(string_to_tokens(text, allow_tags))

    def audio_id(self, table, name):
        if name not in table:
            table[name] = len(table) + 1
        return table[name]

    # ---- parser -----------------------------------------------------------
    @staticmethod
    def prepare_lines(raw_lines):
        lines = []
        for lineno, original in enumerate(raw_lines, 1):
            stripped = original.rstrip("\r\n").strip()
            if not stripped or stripped.startswith("#"):
                continue
            # Indentation is only for humans.  Every statement has the same
            # syntactic level; control flow comes from labels and goto.
            lines.append((0, stripped, lineno))
        return lines

    def parse(self, raw_lines):
        lines = self.prepare_lines(raw_lines)

        # Fixed opening: frame -> logo -> chapter -> room.
        self.add_op("STORY_OP_FRAME")
        self.add_op("STORY_OP_LOGO")
        self.add_op("STORY_OP_WAIT", a=30)
        self.add_op("STORY_OP_CHAPTER")
        self.add_op("STORY_OP_WAIT", a=30)
        self.add_op("STORY_OP_ROOM")

        index = 0
        while index < len(lines):
            try:
                index = self.parse_statement(lines, index)
            except CompileError as exc:
                raise CompileError(f"line {lines[index][2]}: {exc}") from None

        self.add_op("STORY_OP_END")

        # Resolve hand-written labels.
        for instr_index, label in self.pending_jumps:
            if label not in self.labels:
                raise CompileError(f"unknown jump target {label!r}")
            self.commands[instr_index][2] = self.labels[label]
        for option, label in self.pending_options:
            if label not in self.labels:
                raise CompileError(f"unknown option target {label!r}")
            option[2] = self.labels[label]

    def parse_statement(self, lines, index):
        _, text, lineno = lines[index]

        if text == "choice" or text == "choice:":
            return self.parse_choice(lines, index)

        if text == "menu:":
            raise CompileError("menu blocks are not supported; use choice + labels + goto")

        if text.startswith("label "):
            match = re.match(r"^label\s+([A-Za-z_][A-Za-z0-9_]*)\s*:\s*$", text)
            if not match:
                raise CompileError(f"bad label syntax: {text!r}")
            name = match.group(1)
            if name in self.labels:
                raise CompileError(f"duplicate label {name!r}")
            self.labels[name] = len(self.commands)
            return index + 1

        if text.startswith("jump ") or text.startswith("goto "):
            name = text.split(None, 1)[1].strip()
            if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", name):
                raise CompileError(f"bad goto target: {name!r}")
            instr = self.add_op("STORY_OP_JUMP", a=0)
            self.pending_jumps.append((instr, name))
            return index + 1

        if text == "return":
            self.add_op("STORY_OP_END")
            return index + 1

        if text.startswith('"'):
            value, rest = parse_quoted_prefix(text)
            if rest.strip() != "":
                raise CompileError(f"unexpected text after dialogue string: {rest!r}")
            start, length = self.add_string(value)
            self.add_op("STORY_OP_SAY", a=start, b=length)
            return index + 1

        if text == "name" or text.startswith("name "):
            rest = text[4:].strip()
            if not rest:
                self.add_op("STORY_OP_NAME", a=0, b=0)
            else:
                if rest.startswith('"'):
                    value, tail = parse_quoted_prefix(rest)
                    if tail.strip():
                        raise CompileError(f"unexpected text after name string: {tail!r}")
                else:
                    value = rest
                start, length = self.add_string(value, allow_tags=False)
                self.add_op("STORY_OP_NAME", a=start, b=length)
            return index + 1

        if text.startswith("show "):
            match = re.match(r"^show\s+晴(?:\s+with\s+(\w+))?\s*$", text)
            if not match:
                raise CompileError(f"bad show statement: {text!r}")
            effect = 0
            if match.group(1):
                if match.group(1) in ("reveal", "slide"):
                    effect = 1
                else:
                    raise CompileError(f"unknown show transition {match.group(1)!r}")
            self.add_op("STORY_OP_SHOW_AVATAR", arg=effect)
            return index + 1

        if text == "hide 晴":
            self.add_op("STORY_OP_HIDE_AVATAR")
            return index + 1

        match = re.match(r"^action\s+晴\s+(\d+)\s*$", text)
        if match:
            self.add_op("STORY_OP_AVATAR_ACTION", a=int(match.group(1)))
            return index + 1

        match = re.match(r"^blush\s+晴\s+(on|off)\s*$", text)
        if match:
            self.add_op("STORY_OP_AVATAR_BLUSH", arg=1 if match.group(1) == "on" else 0)
            return index + 1

        match = re.match(r"^scene\s+(\w+)(?:\s+with\s+(\w+))?\s*$", text)
        if match:
            bg_name = match.group(1)
            if bg_name not in BG_IDS:
                raise CompileError(f"unknown background {bg_name!r}")
            effect = 0
            if match.group(2):
                if match.group(2) == "wipe":
                    effect = 1
                elif match.group(2) == "fade":
                    effect = 2
                else:
                    raise CompileError(f"unknown scene transition {match.group(2)!r}")
            self.add_op("STORY_OP_SCENE", arg=effect, a=BG_IDS[bg_name])
            return index + 1

        if text.startswith("play music "):
            rest = text[len("play music "):].strip()
            value, tail = parse_quoted_prefix(rest)
            if tail.strip():
                raise CompileError(f"unexpected text after music id: {tail!r}")
            self.add_op("STORY_OP_PLAY_BGM", a=self.audio_id(self.bgm_ids, value))
            return index + 1

        if text == "stop music":
            self.add_op("STORY_OP_STOP_BGM")
            return index + 1

        if text.startswith("play sound "):
            rest = text[len("play sound "):].strip()
            value, tail = parse_quoted_prefix(rest)
            if tail.strip():
                raise CompileError(f"unexpected text after sound id: {tail!r}")
            self.add_op("STORY_OP_PLAY_SE", a=self.audio_id(self.se_ids, value))
            return index + 1

        if text == "stop sound":
            self.add_op("STORY_OP_STOP_SE")
            return index + 1

        match = re.match(r"^wait\s+(\d+)\s*$", text)
        if match:
            self.add_op("STORY_OP_WAIT", a=int(match.group(1)))
            return index + 1

        raise CompileError(f"unknown statement: {text!r}")

    def parse_choice(self, lines, index):
        """Parse `choice` plus following `option "text" goto label` lines."""
        index += 1
        options = []
        while index < len(lines) and lines[index][1].startswith("option "):
            text, lineno = lines[index][1], lines[index][2]
            rest = text[len("option "):].strip()
            value, tail = parse_quoted_prefix(rest)
            match = re.match(r"^(?:goto|->)\s+([A-Za-z_][A-Za-z0-9_]*)\s*$",
                             tail.strip())
            if not match:
                raise CompileError(
                    f"line {lineno}: expected `option \"text\" goto label`: {text!r}")
            start, length = self.add_string(value, allow_tags=False)
            option = [start, length, 0]
            options.append(option)
            self.pending_options.append((option, match.group(1)))
            index += 1
        if not options:
            raise CompileError("choice without option lines")
        choice_index = len(self.choices)
        self.choices.append({"options": options})
        self.add_op("STORY_OP_CHOICE", a=choice_index)
        return index


def collect_chars(compiler):
    chars = set()
    for tok in compiler.text_tokens:
        if tok not in SPECIAL_TOKENS:
            chars.add(tok)
    chars.update(ord(ch) for ch in FIXED_CHARS)
    for line in CHAPTER_TEXT:
        chars.update(ord(ch) for ch in line)
    return sorted(chars)


def build_font(chars):
    font = ImageFont.truetype(str(FONT_PATH), FONT_SIZE)
    ascent, descent = font.getmetrics()
    if ascent + descent != 12:
        raise RuntimeError(f"unexpected font metrics: {ascent}+{descent}")
    if not FALLBACK_FONT_PATH.is_file():
        raise RuntimeError(f"fallback font not found: {FALLBACK_FONT_PATH}")
    fallback = ImageFont.truetype(str(FALLBACK_FONT_PATH), FONT_SIZE, index=0)
    glyphs = []
    bitmaps = []
    from fontTools.ttLib import TTFont
    cmap = set(TTFont(str(FONT_PATH)).getBestCmap().keys())
    fallback_cmap = set(TTFont(str(FALLBACK_FONT_PATH), fontNumber=0).getBestCmap().keys())
    for cp in chars:
        ch = chr(cp)
        use_fallback = cp not in cmap
        if use_fallback and cp not in fallback_cmap:
            raise CompileError(f"glyph U+{cp:04X} ({ch!r}) missing from font and fallback")
        use_font = fallback if use_fallback else font
        use_ascent = use_font.getmetrics()[0]
        img = Image.new("L", (32, 12), 0)
        draw = ImageDraw.Draw(img)
        draw.text((4, use_ascent), ch, font=use_font, fill=255, anchor="ls")
        arr = np.array(img) > 127
        ys, xs = np.where(arr)
        if len(xs) and (xs.min() - 4 < 0 or xs.max() - 4 >= 12):
            raise CompileError(f"glyph U+{cp:04X} exceeds the 12px cell horizontally")
        if len(ys) and (ys.min() < 0 or ys.max() >= 12):
            raise CompileError(f"glyph U+{cp:04X} exceeds the 12px cell vertically")
        advance = int(round(use_font.getlength(ch)))
        if advance not in (6, 12):
            raise CompileError(f"unexpected advance {advance} for U+{cp:04X}")
        rows = []
        for y in range(12):
            word = 0
            for x in range(12):
                if xs.size and arr[y, 4 + x]:
                    word |= 1 << (15 - x)
            rows.append((word >> 8) & 0xFF)
            rows.append(word & 0xFF)
        glyphs.append((cp, advance))
        bitmaps.append(rows)
    return glyphs, bitmaps


def c_bytes(data, indent="    "):
    data = list(data)
    lines = []
    for i in range(0, len(data), 16):
        lines.append(indent + ", ".join(f"0x{int(v):02X}" for v in data[i:i + 16]) + ",")
    return "\n".join(lines)


def emit(compiler):
    chars = collect_chars(compiler)
    glyphs, bitmaps = build_font(chars)

    option_rows = []
    for choice in compiler.choices:
        for start, length, target in choice["options"]:
            option_rows.append((start, length, target))

    op_lines = "".join(f"    {name},\n" for name in STORY_OPS)
    bgm_lines = "".join(f" *   {v} = {k}\n" for k, v in compiler.bgm_ids.items())
    se_lines = "".join(f" *   {v} = {k}\n" for k, v in compiler.se_ids.items())
    audio_macros = [
        ("STORY_BGM_OJOSAMA_DAILY_LIFE", "bgm", "Ojousama's Daily Life"),
        ("STORY_BGM_HOTARU_MB02", "bgm", "Hotaru_No_Hikari-MB02-3(Dry-Slow)"),
        ("STORY_BGM_HOTARU_MB01", "bgm", "Hotaru_No_Hikari-MB01-3(Dry-Slow)"),
        ("STORY_SE_CLOCK_BELL", "se", "clock_bell"),
        ("STORY_SE_SWITCH1", "se", "switch1"),
        ("STORY_SE_NES_ENTER", "se", "NES-Action01-14(Enter)"),
        ("STORY_SE_WALK", "se", "walk"),
        ("STORY_SE_CHURCH_BELL", "se", "Church_Bell03-05(Far-High-Mid)"),
        ("STORY_SE_WALK2", "se", "walk_2"),
    ]
    audio_lines = ""
    for macro, kind, name in audio_macros:
        table = compiler.bgm_ids if kind == "bgm" else compiler.se_ids
        audio_lines += f"#define {macro:<34} {table.get(name, 0)}u\n"

    header = f"""\
#ifndef SCENE_SCRIPT_H
#define SCENE_SCRIPT_H

/* Generated by tools/compile_scene.py from text/scene01.scene.  Do not edit. */

enum StoryOp {{
{op_lines}}};

#define STORY_TEXT_PAUSE        {TOK_PAUSE}u
#define STORY_TEXT_WAIT         {TOK_WAIT}u
#define STORY_TEXT_DATE         {TOK_DATE}u
#define STORY_TEXT_NEWLINE      {TOK_NEWLINE}u
#define STORY_TEXT_PLAYER       {TOK_PLAYER}u
#define STORY_TEXT_PRONOUN      {TOK_PRONOUN}u

typedef struct {{
    unsigned char op;
    unsigned char arg;
    unsigned short a;
    unsigned short b;
}} StoryCommand;

typedef struct {{
    unsigned short text_start;
    unsigned short text_length;
    unsigned short target;
}} StoryChoiceOption;

typedef struct {{
    unsigned short option_start;
    unsigned short option_count;
}} StoryChoice;

#define STORY_COMMAND_COUNT       {len(compiler.commands)}
#define STORY_TEXT_TOKEN_COUNT    {len(compiler.text_tokens)}
#define STORY_CHOICE_COUNT        {len(compiler.choices)}
#define STORY_CHOICE_OPTION_COUNT {len(option_rows)}
#define STORY_BGM_COUNT           {len(compiler.bgm_ids)}
#define STORY_SE_COUNT            {len(compiler.se_ids)}

/* Named audio IDs used by the runtime.  An ID of 0 means not in the script. */
{audio_lines}
/*
 * Compile-time numeric audio IDs:
 * BGM:
{bgm_lines} * SE:
{se_lines} *
 * The runtime only sees the numeric IDs carried by the VM commands.
 */

extern const StoryCommand __far story_commands[STORY_COMMAND_COUNT];
extern const unsigned short __far story_text_tokens[STORY_TEXT_TOKEN_COUNT];
extern const StoryChoiceOption __far story_choice_options[STORY_CHOICE_OPTION_COUNT];
extern const StoryChoice __far story_choices[STORY_CHOICE_COUNT];

#endif /* SCENE_SCRIPT_H */
"""

    parts = ["/* Generated by tools/compile_scene.py.  Do not edit. */\n\n",
             '#include "scene_script.h"\n\n']
    parts.append("const StoryCommand __far story_commands[STORY_COMMAND_COUNT] = {\n")
    for op, arg, a, b in compiler.commands:
        parts.append(f"    {{ {STORY_OPS[op]}, {arg}, {a}, {b} }},\n")
    parts.append("};\n\n")

    parts.append("const unsigned short __far story_text_tokens[STORY_TEXT_TOKEN_COUNT] = {\n")
    parts.append(c_bytes(compiler.text_tokens) + "\n};\n\n")

    parts.append("const StoryChoiceOption __far story_choice_options[STORY_CHOICE_OPTION_COUNT] = {\n")
    for start, length, target in option_rows:
        parts.append(f"    {{ {start}, {length}, {target} }},\n")
    parts.append("};\n\n")

    parts.append("const StoryChoice __far story_choices[STORY_CHOICE_COUNT] = {\n")
    option_cursor = 0
    for choice in compiler.choices:
        count = len(choice["options"])
        parts.append(f"    {{ {option_cursor}, {count} }},\n")
        option_cursor += count
    parts.append("};\n")

    (SRC / "scene_script.h").write_text(header, encoding="utf-8", newline="\n")
    (SRC / "scene_script.c").write_text("".join(parts), encoding="utf-8", newline="\n")

    font_header = f"""\
#ifndef FONT_DATA_H
#define FONT_DATA_H

/* Generated by tools/compile_scene.py.  Do not edit. */

#define FONT12_GLYPH_COUNT   {len(glyphs)}
#define FONT12_GLYPH_BYTES   {len(glyphs) * 24}

typedef struct {{
    unsigned short codepoint;
    unsigned char advance;
}} FontGlyph;

extern const FontGlyph font12_glyphs[FONT12_GLYPH_COUNT];
extern const unsigned char __far font12_bitmaps[FONT12_GLYPH_BYTES];

#endif /* FONT_DATA_H */
"""
    flat = []
    for rows in bitmaps:
        flat.extend(rows)
    font_c = ["/* Generated by tools/compile_scene.py.  Do not edit. */\n\n",
              '#include "font_data.h"\n\n',
              "const FontGlyph font12_glyphs[FONT12_GLYPH_COUNT] = {\n"]
    for cp, adv in glyphs:
        font_c.append(f"    {{ 0x{cp:04X}, {adv} }},\n")
    font_c.append("};\n\n")
    font_c.append("const unsigned char __far font12_bitmaps[FONT12_GLYPH_BYTES] = {\n")
    font_c.append(c_bytes(flat) + "\n};\n")
    (SRC / "font_data.h").write_text(font_header, encoding="utf-8", newline="\n")
    (SRC / "font_data.c").write_text("".join(font_c), encoding="utf-8", newline="\n")

    print(f"commands: {len(compiler.commands)}, text tokens: {len(compiler.text_tokens)}, "
          f"choices: {len(compiler.choices)}, glyphs: {len(glyphs)}")
    print(f"BGM IDs: {compiler.bgm_ids}")
    print(f"SE IDs: {compiler.se_ids}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="only parse and display statistics")
    parser.add_argument("source", nargs="?", default=str(TEXT),
                        help="story script (default: text/scene01.scene)")
    args = parser.parse_args(argv)
    source_path = Path(args.source)
    raw = source_path.read_text(encoding="utf-8").splitlines()
    compiler = Compiler()
    compiler.parse(raw)
    if args.check:
        print(f"commands: {len(compiler.commands)}")
        print(f"labels: {sorted(compiler.labels)}")
        for i, cmd in enumerate(compiler.commands):
            print(i, cmd)
        return 0
    emit(compiler)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
