#!/usr/bin/env python3
"""Build the PC-98 story assets and the avatar part tables.

Layout and palette
------------------
The scene is authored in the 720x450 design space and sampled to the
640x400 PC-98 screen with nearest neighbour (8/9 scale).

Palette (indices 0..15):
  0       black / transparent
  1..4    frame colours (no dithering, no opaque black pixels)
  5..13   shared background / character / choice colours
  14      Skip.png colour (#940000)
  15      text (#cdbac4); chapter title temporarily uses #b02757

The general palette is hand-picked so that cyan eyes, green foliage and
golden ornaments survive alongside the pink frame and backgrounds.  The
frame palette is still derived automatically from 90galback.png.

Avatar structure
----------------
The original GC standAvatar1004 face art is decomposed by comparing every
face image with the base face crop (98,81,90x80).  The changed pixels are
split into connected components and classified into left/right brow,
left/right eye, mouth and other parts.  Each part variant is deduplicated
by patch content; each action compiles to a small table of part IDs.

The runtime receives only the flat parts.  It never receives a completed
expression face, and never follows GC's action/avatar propagation chain.
"""

from __future__ import annotations

from pathlib import Path
import argparse
import hashlib
import json

import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage

ROOT = Path(__file__).resolve().parent.parent
IMGS = ROOT / "imgs"
SRC = ROOT / "src"
BUILD = ROOT / "build"
GC_ROOT = Path(r"C:\UserData\projects\GameCreator\LoveNest~V0.098~")

SW, SH = 640, 400
DW, DH = 720, 450

TEXT_COLOR_RGB = (0xCD, 0xBA, 0xC4)
CHAPTER_COLOR_RGB = (0xB0, 0x27, 0x57)
SKIP_COLOR_RGB = (0x94, 0x00, 0x00)
CHAPTER_FONT = ROOT / "fonts" / "pixel_12px.ttf"
CHAPTER_FONT_SIZE = 24
CHAPTER_LINE_PITCH = 32
CHAPTER_CENTER = (SW // 2, 136)
CHAPTER_TEXT = ("~第00幕~", "与她的『终末』")

# 720x450 design positions.
FRAME_POS = (0, 0)
BG_POS = (151, 0)
LOGO_SCALE = 2
LOGO_POS = ((DW - 115 * LOGO_SCALE) // 2, 153 - (72 * LOGO_SCALE) // 2)
CHAR_POS = (220, -6)          # base desuwa0 top-left in design space
ARM_OFFSET = (100, 177)       # desuwa_2 relative to the base
FACE_OFFSET = (98, 81)
TALK_OFFSET = (138, 131)
CHOICE_POS = (583, 128)

AVATAR_CATEGORIES = ("brow_l", "brow_r", "eye_l", "eye_r", "mouth", "other")
AVATAR_BASE_IMAGE = "desuwa0.png"
AVATAR_ARM_IMAGE = "desuwa_2.png"
GENERAL_PALETTE_RGB = [
    (255, 238, 255),
    (255, 187, 204),
    (153, 170, 221),
    (102, 187, 204),
    (119, 153, 119),
    (187, 170, 136),
    (238, 204, 102),
    (136, 85, 85),
    (85, 51, 68),
]

BG_FILES = [
    ("room", "back_room.png"),
    ("xm", "back_xm.png"),
    ("mk", "back_mk.png"),
    ("zl", "back_zl.png"),
    ("litang", "back_litang.png"),
    ("mk2", "back_mk2.png"),
    ("xm1", "back_xm1.png"),
    ("qz1", "back_qz1.png"),
]

PALETTE: list[tuple[int, int, int]] = []


def q4_from_rgb(rgb):
    r, g, b = rgb
    return ((g * 15 + 127) // 255,
            (r * 15 + 127) // 255,
            (b * 15 + 127) // 255)


def rgb_from_q4(grb):
    g, r, b = grb
    return (r * 17, g * 17, b * 17)


def rgb4(rgb):
    """Round an 8-bit RGB colour to what a 4-bit-per-channel DAC shows."""
    return rgb_from_q4(q4_from_rgb(rgb))


def design_grid():
    gx = np.floor((np.arange(SW) + 0.5) * DW / SW).astype(int)
    gy = np.floor((np.arange(SH) + 0.5) * DH / SH).astype(int)
    return gx, gy


GX, GY = design_grid()


def design_to_final(arr):
    return arr[np.ix_(GY, GX)]


def design_canvas_rgba(img, pos):
    c = np.zeros((DH, DW, img.shape[2]), dtype=np.uint8)
    x, y = pos
    h, w = img.shape[:2]
    x0 = max(0, x)
    y0 = max(0, y)
    x1 = min(DW, x + w)
    y1 = min(DH, y + h)
    if x1 > x0 and y1 > y0:
        c[y0:y1, x0:x1] = img[y0 - y:y1 - y, x0 - x:x1 - x]
    return c


def final_from_design_tile(tile, dx, dy):
    """Sample a design-space RGBA tile to final screen pixels.

    Returns (rgba_final, final_x, final_y).  The sampled design coordinates
    are the same ones a full design canvas would use, so separately sampled
    parts line up exactly with the base.
    """
    cols = np.where((GX >= dx) & (GX < dx + tile.shape[1]))[0]
    rows = np.where((GY >= dy) & (GY < dy + tile.shape[0]))[0]
    if len(cols) == 0 or len(rows) == 0:
        return np.zeros((0, 0, tile.shape[2]), dtype=np.uint8), 0, 0
    sx = GX[cols] - dx
    sy = GY[rows] - dy
    return tile[np.ix_(sy, sx)], int(cols[0]), int(rows[0])


def design_rect_to_final(x0, y0, x1, y1):
    cols = np.where((GX >= x0) & (GX < x1))[0]
    rows = np.where((GY >= y0) & (GY < y1))[0]
    if len(cols) == 0 or len(rows) == 0:
        return (0, 0, 0, 0)
    return int(cols[0]), int(rows[0]), int(cols[-1]) + 1, int(rows[-1]) + 1


def load_rgba(path):
    im = Image.open(path).convert("RGBA")
    return np.array(im)


def load_design_part(path):
    return np.array(Image.open(path).convert("RGBA"))


def require_shape(arr, shape, label):
    if arr.shape[:2] != shape:
        raise RuntimeError(f"{label} is expected to be {shape[1]}x{shape[0]}, got {arr.shape[1]}x{arr.shape[0]}")


def median_cut_colors(pixels, count):
    p = pixels.astype(np.int32)
    q4 = np.stack([(p[:, 1] * 15 + 127) // 255,
                   (p[:, 0] * 15 + 127) // 255,
                   (p[:, 2] * 15 + 127) // 255], axis=1)
    pixels = pixels[q4.sum(axis=1) > 0]
    for extra in range(6):
        wanted = count + extra
        im = Image.fromarray(pixels.reshape(-1, 1, 3).astype(np.uint8), "RGB")
        quant = im.quantize(colors=wanted, method=Image.Quantize.MEDIANCUT,
                            dither=Image.Dither.NONE)
        raw = quant.getpalette()[:3 * wanted]
        result = []
        for i in range(0, len(raw), 3):
            color = rgb4(tuple(raw[i:i + 3]))
            if color == (0, 0, 0) or color in result:
                continue
            result.append(color)
        if len(result) >= count:
            return result[:count]
    raise RuntimeError("palette rounding collapsed colours")


def nearest_index(rgb, palette):
    p = np.asarray(palette, dtype=np.int32)
    d = ((rgb[..., None, :].astype(np.int32) -
          p[None, None, :, :]) ** 2).sum(axis=3)
    return d.argmin(axis=2).astype(np.uint8)


def quantize_nodither(rgb, palette):
    return nearest_index(rgb, palette)


def quantize_floyd(rgb, palette, allowed):
    flat = [0] * 768
    for i in allowed:
        flat[i * 3:i * 3 + 3] = palette[i]
    pim = Image.new("P", (1, 1))
    pim.putpalette(flat)
    arr = np.ascontiguousarray(rgb[:, :, :3]).astype(np.uint8)
    return np.array(Image.fromarray(arr, "RGB").quantize(
        palette=pim, dither=Image.Dither.FLOYDSTEINBERG), dtype=np.uint8)


def mask_to_planes(idx, x_byte, y, width_bytes, height):
    planes = [np.zeros((height, width_bytes), dtype=np.uint8) for _ in range(4)]
    x_start = x_byte * 8
    for row in range(height):
        ysrc = y + row
        for col in range(width_bytes):
            for bit in range(8):
                x = x_start + col * 8 + bit
                if x < 0 or x >= SW:
                    continue
                value = int(idx[ysrc, x])
                if value == 0:
                    continue
                code = 0x80 >> bit
                if value & 0x01:
                    planes[0][row, col] |= code
                if value & 0x02:
                    planes[1][row, col] |= code
                if value & 0x04:
                    planes[2][row, col] |= code
                if value & 0x08:
                    planes[3][row, col] |= code
    return planes


def mask_to_bits(mask, x_byte, y, width_bytes, height):
    out = np.zeros((height, width_bytes), dtype=np.uint8)
    x_start = x_byte * 8
    for row in range(height):
        ysrc = y + row
        for col in range(width_bytes):
            for bit in range(8):
                x = x_start + col * 8 + bit
                if x < 0 or x >= SW:
                    continue
                if mask[ysrc, x]:
                    out[row, col] |= 0x80 >> bit
    return out


def open_region(mask):
    ys, xs = np.where(mask)
    if len(xs) == 0:
        raise RuntimeError("empty layer")
    x0, y0, x1, y1 = int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1
    x_byte = x0 // 8
    width_bytes = (x1 - x_byte * 8 + 7) // 8
    return x_byte, y0, width_bytes, y1 - y0


def format_bytes(data, indent="    "):
    flat = np.asarray(data, dtype=np.uint8).reshape(-1)
    lines = []
    for i in range(0, len(flat), 16):
        lines.append(indent + ", ".join(f"0x{int(v):02X}" for v in flat[i:i + 16]) + ",")
    return "\n".join(lines)


class Sprite:
    def __init__(self, tag, planes, x_byte, y, width_bytes, height, mask_plane):
        self.tag = tag
        self.planes = planes
        self.x_byte = x_byte
        self.y = y
        self.width_bytes = width_bytes
        self.height = height
        self.mask = mask_plane


def make_sprite(tag, rgba, x0, y0, mask=None, alpha_thresh=128):
    if mask is None:
        mask = rgba[:, :, 3] >= alpha_thresh
    else:
        mask = mask & (rgba[:, :, 3] >= alpha_thresh)
    if not mask.any():
        return None
    ys, xs = np.where(mask)
    y_min, y_max = int(ys.min()), int(ys.max()) + 1
    x_min, x_max = int(xs.min()), int(xs.max()) + 1
    crop_rgb = rgba[y_min:y_max, x_min:x_max, :3]
    crop_mask = mask[y_min:y_max, x_min:x_max]
    idx = quantize_nodither(crop_rgb, PALETTE)
    x_screen = x0 + x_min
    y_screen = y0 + y_min
    x_byte = x_screen >> 3
    bit_shift = x_screen & 7
    width = x_max - x_min
    height = y_max - y_min
    width_bytes = (bit_shift + width + 7) // 8
    planes = [np.zeros((height, width_bytes), dtype=np.uint8) for _ in range(4)]
    mask_plane = np.zeros((height, width_bytes), dtype=np.uint8)
    for row in range(height):
        for col in range(width):
            if not crop_mask[row, col]:
                continue
            code = 0x80 >> ((bit_shift + col) & 7)
            byte_col = (bit_shift + col) >> 3
            mask_plane[row, byte_col] |= code
            value = int(idx[row, col])
            if value & 1:
                planes[0][row, byte_col] |= code
            if value & 2:
                planes[1][row, byte_col] |= code
            if value & 4:
                planes[2][row, byte_col] |= code
            if value & 8:
                planes[3][row, byte_col] |= code
    return Sprite(tag, planes, x_byte, y_screen, width_bytes, height, mask_plane)


def build_frame():
    rgba = load_rgba(IMGS / "90galback.png")
    design_rgb = rgba[:, :, :3]
    opaque = rgba[:, :, 3] >= 128
    final_rgb = design_to_final(np.where(opaque[:, :, None], design_rgb, 0).astype(np.uint8))
    final_mask = design_to_final(opaque.astype(np.uint8)) > 0
    pixels = final_rgb[final_mask]
    frame_colors = median_cut_colors(pixels, 4)
    if len(frame_colors) != 4:
        raise RuntimeError("frame palette did not produce four colours")
    idx = nearest_index(final_rgb, frame_colors).astype(np.uint8) + 1
    idx[~final_mask] = 0
    return final_rgb, final_mask, frame_colors, idx


def build_background(name, filename, frame_mask, room):
    rgba = load_rgba(IMGS / filename)
    if rgba.shape[2] == 3:
        rgba = np.dstack([rgba, np.full(rgba.shape[:2], 255, np.uint8)])
    final = design_to_final(design_canvas_rgba(rgba, BG_POS))
    rgb = final[:, :, :3]
    visible = (final[:, :, 3] >= 128) & (~frame_mask)
    if room:
        allowed = [0] + list(range(5, 15))
        idx = quantize_floyd(rgb, PALETTE, allowed)
    else:
        allowed = list(range(15))
        idx = quantize_floyd(rgb, PALETTE, allowed)
    idx[~visible] = 0
    return idx, visible


def build_logo(frame_mask):
    logo = load_rgba(IMGS / "PC98logo.png")
    logo = np.repeat(np.repeat(logo, LOGO_SCALE, axis=0), LOGO_SCALE, axis=1)
    rgba = logo
    alpha = rgba[:, :, 3] >= 128
    rgb = rgba[:, :, :3]
    colors, counts = np.unique(rgb[alpha].reshape(-1, 3), axis=0, return_counts=True)
    nonblack = [(tuple(int(v) for v in c), int(n)) for c, n in zip(colors, counts)
                if c.sum() != 0]
    nonblack.sort(key=lambda item: (-item[1], item[0]))
    if len(nonblack) != 4:
        raise RuntimeError(f"expected 4 logo colours, got {len(nonblack)}")
    logo_palette = [rgb4(c) for c, _ in nonblack]
    design_idx = np.zeros((DH, DW), dtype=np.uint8)
    lx, ly = LOGO_POS
    for yy in range(logo.shape[0]):
        for xx in range(logo.shape[1]):
            if not alpha[yy, xx]:
                continue
            c = tuple(int(v) for v in rgb[yy, xx])
            if sum(c) == 0:
                continue
            best = min(range(4), key=lambda i: sum((c[k] - logo_palette[i][k]) ** 2 for k in range(3)))
            design_idx[ly + yy, lx + xx] = 10 + best
    final_idx = design_to_final(design_idx.astype(np.uint8))
    if np.any((final_idx != 0) & frame_mask):
        raise RuntimeError("logo overlaps opaque frame pixels")
    return final_idx, logo_palette


def build_chapter(frame_mask):
    font = ImageFont.truetype(str(CHAPTER_FONT), CHAPTER_FONT_SIZE)
    canvas = Image.new("L", (SW, 220), 0)
    draw = ImageDraw.Draw(canvas)
    for i, line in enumerate(CHAPTER_TEXT):
        width = draw.textlength(line, font=font)
        draw.text(((SW - width) / 2, i * CHAPTER_LINE_PITCH), line, font=font, fill=255)
    arr = np.array(canvas) > 127
    ys, xs = np.where(arr)
    if len(xs) == 0:
        raise RuntimeError("chapter title is empty")
    bbox = (int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1)
    crop = arr[bbox[1]:bbox[3], bbox[0]:bbox[2]]
    out = np.zeros((SH, SW), dtype=bool)
    cx, cy = CHAPTER_CENTER
    x0 = cx - crop.shape[1] // 2
    y0 = cy - crop.shape[0] // 2
    out[y0:y0 + crop.shape[0], x0:x0 + crop.shape[1]] = crop
    if np.any(out & frame_mask):
        raise RuntimeError("chapter title overlaps opaque frame pixels")
    return out


def load_action_faces():
    path = GC_ROOT / "asset" / "json" / "standAvatar" / "data" / "standAvatar1004.json"
    data = json.load(open(path, encoding="utf-8"))
    mapping = {}
    for act in data.get("actionListArr", []):
        face = None
        for ori in act.get("frameImageInfo", []):
            for img in ori:
                if img.get("alpha", 1) == 0:
                    continue
                url = data["picUrls"][img["picUrlIndex"]]
                base = Path(url).name
                if base.startswith("desuwa") and base.endswith(".png"):
                    face = int(base[len("desuwa"):-4])
                    break
            if face is not None:
                break
        mapping[int(act["id"])] = face
    return mapping


def classify_component(area, x0, x1, y0, y1):
    cx = (x0 + x1) / 2.0
    if area > 60 and cx < 45 and y0 >= 24:
        return "eye_l"
    if area > 60 and cx >= 45 and y0 >= 16:
        return "eye_r"
    if cx < 45 and y0 <= 30:
        return "brow_l"
    if cx >= 45 and y0 <= 20:
        return "brow_r"
    if x0 >= 42 and x1 <= 65 and y0 >= 50:
        return "mouth"
    if x0 >= 65 and y0 >= 45:
        return "other"
    if cx < 45 and y0 >= 35:
        return "eye_l"
    if cx >= 45 and y0 >= 25:
        return "eye_r"
    return "other"


def build_avatar(frame_mask):
    base = load_design_part(IMGS / "chr" / AVATAR_BASE_IMAGE)
    require_shape(base, (400, 280), "desuwa0.png")
    arm = load_design_part(IMGS / "chr" / AVATAR_ARM_IMAGE)
    require_shape(arm, (65, 65), AVATAR_ARM_IMAGE)
    base_face_rgb = base[81:161, 98:188, :3].astype(np.int16)

    action_faces = load_action_faces()
    used_faces = sorted({v for v in action_faces.values() if v is not None})

    face_design = {}
    for n in used_faces:
        path = IMGS / "chr" / "expression" / f"desuwa{n}.png"
        face = load_design_part(path)
        require_shape(face, (80, 90), path.name)
        face_design[n] = face

    # Build the category patches in design space and deduplicate them.
    variants = {cat: {} for cat in AVATAR_CATEGORIES}
    variant_order = {cat: [] for cat in AVATAR_CATEGORIES}
    face_parts = {}
    base_face_idx = quantize_nodither(base_face_rgb.astype(np.uint8), PALETTE)

    for n, face in face_design.items():
        rgb = face[:, :, :3].astype(np.int16)
        diff = (np.abs(rgb - base_face_rgb).max(axis=2) > 0)
        face_idx = quantize_nodither(face[:, :, :3], PALETTE)
        labels, count = ndimage.label(diff, structure=np.ones((3, 3), dtype=int))
        masks = {cat: np.zeros((80, 90), dtype=bool) for cat in AVATAR_CATEGORIES}
        for lab in range(1, count + 1):
            ys, xs = np.where(labels == lab)
            if len(xs) == 0:
                continue
            x0, x1 = int(xs.min()), int(xs.max()) + 1
            y0, y1 = int(ys.min()), int(ys.max()) + 1
            cat = classify_component(len(xs), x0, x1, y0, y1)
            masks[cat][labels == lab] = True

        parts = {}
        for cat in AVATAR_CATEGORIES:
            m = masks[cat]
            if not m.any():
                parts[cat] = -1
                continue
            digest = hashlib.sha256()
            digest.update(cat.encode())
            digest.update(m.tobytes())
            digest.update(face_idx[m].tobytes())
            key = digest.hexdigest()
            if key not in variants[cat]:
                variant_index = len(variant_order[cat])
                variants[cat][key] = {
                    "index": variant_index,
                    "rgb": face[:, :, :3].copy(),
                    "mask": m.copy(),
                }
                variant_order[cat].append(key)
            parts[cat] = variants[cat][key]["index"]
        face_parts[n] = parts

        # Make sure the flat part combination really reconstructs this face.
        recon = base_face_idx.copy()
        for cat in AVATAR_CATEGORIES:
            recon[masks[cat]] = face_idx[masks[cat]]
        mismatch = int((recon != face_idx).sum())
        if mismatch:
            raise RuntimeError(f"face {n} reconstruction mismatch: {mismatch} pixels")

    # Rasterise base, arm, every unique part variant, talk, kira and blush.
    sprites = []
    sprite_ids = {}

    def add_sprite(tag, sprite):
        if sprite is None:
            return None
        index = len(sprites) + 1  # 0 is reserved as "no sprite"
        sprite_ids[tag] = index
        sprites.append(sprite)
        return index

    base_final, bx, by = final_from_design_tile(base, *CHAR_POS)
    add_sprite("body", make_sprite("body", base_final, bx, by))
    arm_tile = design_canvas_rgba(arm, (CHAR_POS[0] + ARM_OFFSET[0], CHAR_POS[1] + ARM_OFFSET[1]))
    arm_final, ax, ay = final_from_design_tile(arm, CHAR_POS[0] + ARM_OFFSET[0], CHAR_POS[1] + ARM_OFFSET[1])
    add_sprite("arm", make_sprite("arm", arm_final, ax, ay))

    for cat in AVATAR_CATEGORIES:
        for key in variant_order[cat]:
            v = variants[cat][key]
            tile = np.zeros((80, 90, 4), dtype=np.uint8)
            tile[:, :, :3] = v["rgb"]
            tile[:, :, 3] = np.where(v["mask"], 255, 0).astype(np.uint8)
            final, fx, fy = final_from_design_tile(tile, CHAR_POS[0] + FACE_OFFSET[0],
                                                  CHAR_POS[1] + FACE_OFFSET[1])
            add_sprite(f"{cat}:{v['index']}",
                       make_sprite(f"{cat}:{v['index']}", final, fx, fy))

    # talk frames
    talk_ids = []
    for i in range(1, 4):
        talk_path = IMGS / "chr" / f"desuwa_talk{i}.png"
        talk = load_design_part(talk_path)
        require_shape(talk, (15, 20), talk_path.name)
        final, tx, ty = final_from_design_tile(
            talk, CHAR_POS[0] + TALK_OFFSET[0], CHAR_POS[1] + TALK_OFFSET[1])
        talk_ids.append(add_sprite(f"talk:{i}", make_sprite(f"talk:{i}", final, tx, ty)))

    # kira frames (eye / tear effect sequence in the GC data)
    kira_ids = []
    for i in range(1, 6):
        kira_path = IMGS / "chr" / f"desuwa_kira{i}.png"
        kira = load_design_part(kira_path)
        require_shape(kira, (80, 90), kira_path.name)
        final, kx, ky = final_from_design_tile(
            kira, CHAR_POS[0] + FACE_OFFSET[0], CHAR_POS[1] + FACE_OFFSET[1])
        kira_ids.append(add_sprite(f"kira:{i}", make_sprite(f"kira:{i}", final, kx, ky)))

    # red blush (semi-transparent in the source; keep any non-zero alpha)
    red_path = IMGS / "chr" / "desuwa_red.png"
    red = load_design_part(red_path)
    require_shape(red, (80, 90), red_path.name)
    final, rx, ry = final_from_design_tile(
        red, CHAR_POS[0] + FACE_OFFSET[0], CHAR_POS[1] + FACE_OFFSET[1])
    add_sprite("red", make_sprite("red", final, rx, ry, alpha_thresh=1))

    # Action table: action ID -> [brow_l, brow_r, eye_l, eye_r, mouth, other].
    action_entries = []
    for action in sorted(action_faces):
        face = action_faces[action]
        ids = []
        for cat in AVATAR_CATEGORIES:
            if face is None or face not in face_parts:
                ids.append(0)
            else:
                variant_index = face_parts[face].get(cat, -1)
                if variant_index is None or variant_index < 0:
                    ids.append(0)
                else:
                    key = variant_order[cat][variant_index]
                    ids.append(sprite_ids[f"{cat}:{variants[cat][key]['index']}"])
        action_entries.append((action, ids))

    # Kira-triggering actions from the original 1009 part.
    kira_actions = []
    kira_json = GC_ROOT / "asset" / "json" / "standAvatar" / "data" / "standAvatar1009.json"
    if kira_json.exists():
        kd = json.load(open(kira_json, encoding="utf-8"))
        kira_actions = sorted(int(a["id"]) for a in kd.get("actionListArr", []))

    # Character x range used to restore the background cleanly.
    all_ids = [sprite_ids["body"], sprite_ids["arm"]] + list(kira_ids) + \
              [sprite_ids["red"]] + list(talk_ids)
    for cat in AVATAR_CATEGORIES:
        for key in variant_order[cat]:
            v = variants[cat][key]
            all_ids.append(sprite_ids[f"{cat}:{v['index']}"])
    x_byte_min = min(sprites[i - 1].x_byte for i in all_ids)
    x_byte_max = max(sprites[i - 1].x_byte + sprites[i - 1].width_bytes for i in all_ids)
    y_min = min(sprites[i - 1].y for i in all_ids)
    y_max = max(sprites[i - 1].y + sprites[i - 1].height for i in all_ids)
    opening_x_ranges = []
    for y in range(14, 308):
        row = np.where(~frame_mask[y])[0]
        if len(row):
            opening_x_ranges.append((int(row.min()), int(row.max()) + 1))
    opening_x_min = max(r[0] for r in opening_x_ranges)
    opening_x_max = min(r[1] for r in opening_x_ranges)
    if x_byte_min * 8 < opening_x_min or x_byte_max * 8 > opening_x_max:
        raise RuntimeError(
            f"avatar restore rectangle {x_byte_min * 8}..{x_byte_max * 8} "
            f"does not fit the frame opening {opening_x_min}..{opening_x_max}")

    return {
        "sprites": sprites,
        "sprite_ids": sprite_ids,
        "actions": action_entries,
        "kiro_ids": kira_ids,
        "kira_actions": kira_actions,
        "talk_ids": talk_ids,
        "red": sprite_ids["red"],
        "action_faces": action_faces,
        "opening_x_range": (opening_x_min, opening_x_max),
        "avatar_x_range": (x_byte_min * 8, x_byte_max * 8),
        "avatar_y_range": (y_min, y_max),
    }


def build_choice(frame_mask):
    box = load_design_part(IMGS / "90galback_c.png")
    final, fx, fy = final_from_design_tile(box, *CHOICE_POS)
    # clip to the screen in case the design box overlaps the right edge
    if fx + final.shape[1] > SW:
        final = final[:, :SW - fx]
    sprite = make_sprite("choice", final, fx, fy)
    if sprite is None:
        raise RuntimeError("empty choice box")
    # Option text rectangles, relative to the box in design space.
    slot1_design = (CHOICE_POS[0] + 44, CHOICE_POS[1] + 68,
                    CHOICE_POS[0] + 97, CHOICE_POS[1] + 132)
    slot2_design = (CHOICE_POS[0] + 44, CHOICE_POS[1] + 140,
                    CHOICE_POS[0] + 97, CHOICE_POS[1] + 204)
    slots = [design_rect_to_final(*slot1_design), design_rect_to_final(*slot2_design)]
    return sprite, slots, (fx, fy, final.shape[1], final.shape[0])


def build_skip():
    im = Image.open(IMGS / "Skip.png").convert("RGBA")
    alpha = np.array(im)[:, :, 3] >= 128
    h, w = alpha.shape
    padded_w = ((w + 7) // 8) * 8
    padded = np.zeros((h, padded_w), dtype=bool)
    padded[:, :w] = alpha
    x_byte, y, width_bytes, height = open_region(padded)
    bits = mask_to_bits(padded, x_byte, y, width_bytes, height)
    return bits, (x_byte, y, width_bytes, height), (w, h)


def emit_story_data(frame_idx, bg_indices, bg_region,
                    logo_idx, logo_region, logo_palette, chapter_mask, chapter_region,
                    choice_sprite, choice_screen, choice_slots,
                    skip_bits, skip_size, skip_region):
    head = f"""\
#ifndef STORY_DATA_H
#define STORY_DATA_H

#define STORY_SCREEN_WIDTH        {SW}
#define STORY_SCREEN_HEIGHT       {SH}
#define STORY_FRAME_PLANE_BYTES   {SW * SH // 8}

typedef struct {{
    const unsigned char __far *b;
    const unsigned char __far *r;
    const unsigned char __far *g;
    const unsigned char __far *e;
    const unsigned char __far *mask;
    unsigned short x_byte;
    unsigned short y;
    unsigned short width_bytes;
    unsigned short height;
}} StorySprite;

typedef struct {{
    const unsigned char __far *b;
    const unsigned char __far *r;
    const unsigned char __far *g;
    const unsigned char __far *e;
    unsigned short x_byte;
    unsigned short y;
    unsigned short width_bytes;
    unsigned short height;
}} StoryBackground;

#define STORY_BG_COUNT            {len(BG_FILES)}
#define STORY_BG_ROOM             0
#define STORY_BG_XM               1
#define STORY_BG_MK               2
#define STORY_BG_ZL               3
#define STORY_BG_LITANG           4
#define STORY_BG_MK2              5
#define STORY_BG_XM1              6
#define STORY_BG_QZ1              7
#define STORY_BG_BLACK            0xFF
#define STORY_BG_X_BYTE           {bg_region[0]}
#define STORY_BG_Y                {bg_region[1]}
#define STORY_BG_WIDTH_BYTES      {bg_region[2]}
#define STORY_BG_HEIGHT           {bg_region[3]}
#define STORY_BG_PLANE_BYTES      {bg_region[2] * bg_region[3]}
#define STORY_BG_IMAGE_BYTES      {4 * bg_region[2] * bg_region[3]}
#define STORY_OPENING_TOP         14
#define STORY_OPENING_BOTTOM      308

extern const unsigned char __far story_frame_b[STORY_FRAME_PLANE_BYTES];
extern const unsigned char __far story_frame_r[STORY_FRAME_PLANE_BYTES];
extern const unsigned char __far story_frame_g[STORY_FRAME_PLANE_BYTES];
extern const unsigned char __far story_frame_e[STORY_FRAME_PLANE_BYTES];

extern const unsigned char __far story_palette[16][3];
extern const unsigned char __far story_logo_palette[4][3];
extern const unsigned char __far story_chapter_color[3];

#define STORY_LOGO_ENTRY_FIRST    10
#define STORY_CHAPTER_ENTRY       15

#define STORY_LOGO_X_BYTE         %(logo_x)s
#define STORY_LOGO_Y              %(logo_y)s
#define STORY_LOGO_WIDTH_BYTES    %(logo_w)s
#define STORY_LOGO_HEIGHT         %(logo_h)s
#define STORY_LOGO_PLANE_BYTES    %(logo_pb)s
extern const unsigned char __far story_logo_b[STORY_LOGO_PLANE_BYTES];
extern const unsigned char __far story_logo_r[STORY_LOGO_PLANE_BYTES];
extern const unsigned char __far story_logo_g[STORY_LOGO_PLANE_BYTES];
extern const unsigned char __far story_logo_e[STORY_LOGO_PLANE_BYTES];

#define STORY_CHAPTER_X_BYTE      %(chapter_x)s
#define STORY_CHAPTER_Y           %(chapter_y)s
#define STORY_CHAPTER_WIDTH_BYTES %(chapter_w)s
#define STORY_CHAPTER_HEIGHT      %(chapter_h)s
#define STORY_CHAPTER_PLANE_BYTES %(chapter_pb)s
extern const unsigned char __far story_chapter_mask[STORY_CHAPTER_PLANE_BYTES];

/* Choice box and option text rectangles (final screen pixels). */
extern const StorySprite __far story_choice_sprite;
#define STORY_CHOICE_POS_X        %(choice_x)s
#define STORY_CHOICE_POS_Y        %(choice_y)s
#define STORY_CHOICE_X_BYTE       %(choice_xb)s
#define STORY_CHOICE_Y            %(choice_yb)s
#define STORY_CHOICE_WIDTH_BYTES  %(choice_wb)s
#define STORY_CHOICE_HEIGHT       %(choice_h)s
#define STORY_CHOICE_SLOT1_X0     %(slot1_0)s
#define STORY_CHOICE_SLOT1_Y0     %(slot1_1)s
#define STORY_CHOICE_SLOT1_X1     %(slot1_2)s
#define STORY_CHOICE_SLOT1_Y1     %(slot1_3)s
#define STORY_CHOICE_SLOT2_X0     %(slot2_0)s
#define STORY_CHOICE_SLOT2_Y0     %(slot2_1)s
#define STORY_CHOICE_SLOT2_X1     %(slot2_2)s
#define STORY_CHOICE_SLOT2_Y1     %(slot2_3)s

#define STORY_SKIP_WIDTH          %(skip_w)s
#define STORY_SKIP_HEIGHT         %(skip_h)s
#define STORY_SKIP_WIDTH_BYTES    %(skip_wb)s
extern const unsigned char __far story_skip_mask[STORY_SKIP_WIDTH_BYTES * STORY_SKIP_HEIGHT];

#endif /* STORY_DATA_H */
""" % {
        "logo_x": logo_region[0], "logo_y": logo_region[1],
        "logo_w": logo_region[2], "logo_h": logo_region[3],
        "logo_pb": logo_region[2] * logo_region[3],
        "chapter_x": chapter_region[0], "chapter_y": chapter_region[1],
        "chapter_w": chapter_region[2], "chapter_h": chapter_region[3],
        "chapter_pb": chapter_region[2] * chapter_region[3],
        "choice_x": choice_screen[0], "choice_y": choice_screen[1],
        "choice_xb": choice_sprite["x_byte"], "choice_yb": choice_sprite["y"],
        "choice_wb": choice_sprite["width_bytes"],
        "choice_h": choice_sprite["height"],
        "slot1_0": choice_slots[0][0], "slot1_1": choice_slots[0][1],
        "slot1_2": choice_slots[0][2], "slot1_3": choice_slots[0][3],
        "slot2_0": choice_slots[1][0], "slot2_1": choice_slots[1][1],
        "slot2_2": choice_slots[1][2], "slot2_3": choice_slots[1][3],
        "skip_w": skip_size[0], "skip_h": skip_size[1],
        "skip_wb": skip_region[2],
    }

    parts = []
    parts.append("/* Generated by tools/build_story_assets.py.  Do not edit. */\n\n")
    parts.append('#include "story_data.h"\n\n')
    parts.append(
        "const unsigned char __far story_palette[16][3] = {\n"
        + "".join("    { %2d, %2d, %2d },\n" % q4_from_rgb(c) for c in PALETTE)
        + "};\n\n")
    parts.append(
        "const unsigned char __far story_logo_palette[4][3] = {\n"
        + "".join("    { %2d, %2d, %2d },\n" % q4_from_rgb(c) for c in logo_palette)
        + "};\n\n")
    parts.append(
        "const unsigned char __far story_chapter_color[3] = {\n    %d, %d, %d\n};\n\n"
        % q4_from_rgb(CHAPTER_COLOR_RGB))

    def emit_planes(prefix, planes, size):
        for suffix, plane in zip(("b", "r", "g", "e"), planes):
            parts.append(
                f"const unsigned char __far {prefix}_{suffix}[{size}] = {{\n"
                f"{format_bytes(plane)}\n}};\n\n")

    emit_planes("story_frame", mask_to_planes(frame_idx, 0, 0, SW // 8, SH), SW * SH // 8)

    logo_planes = mask_to_planes(logo_idx, logo_region[0], logo_region[1],
                                 logo_region[2], logo_region[3])
    for suffix, plane in zip(("b", "r", "g", "e"), logo_planes):
        parts.append(
            f"const unsigned char __far story_logo_{suffix}[STORY_LOGO_PLANE_BYTES] = {{\n"
            f"{format_bytes(plane)}\n}};\n\n")

    parts.append(
        "const unsigned char __far story_chapter_mask[STORY_CHAPTER_PLANE_BYTES] = {\n"
        f"{format_bytes(mask_to_bits(chapter_mask, chapter_region[0], chapter_region[1], chapter_region[2], chapter_region[3]))}\n"
        "};\n\n")

    def emit_sprite(prefix, sprite):
        for suffix, plane in zip(("b", "r", "g", "e", "m"), sprite["planes"] + [sprite["mask"]]):
            parts.append(
                f"const unsigned char __far {prefix}_{suffix}[{sprite['width_bytes'] * sprite['height']}] = {{\n"
                f"{format_bytes(plane)}\n}};\n\n")

    choice_planes = choice_sprite["planes"]
    for suffix, plane in zip(("b", "r", "g", "e"), choice_planes):
        parts.append(
            f"const unsigned char __far story_choice_{suffix}[{choice_sprite['width_bytes'] * choice_sprite['height']}] = {{\n"
            f"{format_bytes(plane)}\n}};\n\n")
    parts.append(
        f"const unsigned char __far story_choice_m[{choice_sprite['width_bytes'] * choice_sprite['height']}] = {{\n"
        f"{format_bytes(choice_sprite['mask'])}\n}};\n\n")
    parts.append(
        "const StorySprite __far story_choice_sprite = {\n"
        "    story_choice_b, story_choice_r, story_choice_g, story_choice_e, story_choice_m,\n"
        f"    {choice_sprite['x_byte']}, {choice_sprite['y']}, {choice_sprite['width_bytes']}, {choice_sprite['height']}\n"
        "};\n\n")

    parts.append(
        "const unsigned char __far story_skip_mask[STORY_SKIP_WIDTH_BYTES * STORY_SKIP_HEIGHT] = {\n"
        f"{format_bytes(skip_bits)}\n}};\n")

    return head, "".join(parts)


def emit_avatar(avatar):
    entries = avatar["sprite_ids"]
    sprites = [None] + avatar["sprites"]
    # index 0 is a zero-size dummy
    header = f"""\
#ifndef AVATAR_DATA_H
#define AVATAR_DATA_H

#include "story_data.h"

#define AVATAR_CATEGORY_COUNT     {len(AVATAR_CATEGORIES)}
#define AVATAR_SPRITE_COUNT       {len(sprites)}
#define AVATAR_ACTION_COUNT       {len(avatar['actions'])}
#define AVATAR_KIRA_ACTION_COUNT  {len(avatar['kira_actions'])}
#define AVATAR_SPRITE_BODY        {entries['body']}
#define AVATAR_SPRITE_ARM         {entries['arm']}
#define AVATAR_TALK_FIRST         {min(avatar['talk_ids'])}
#define AVATAR_TALK_COUNT         3
#define AVATAR_KIRA_FIRST         {min(avatar['kiro_ids'])}
#define AVATAR_KIRA_COUNT         5
#define AVATAR_SPRITE_RED         {avatar['red']}
#define AVATAR_BG_X_BYTE          {avatar['avatar_x_range'][0] // 8}
#define AVATAR_BG_Y               {avatar['avatar_y_range'][0]}
#define AVATAR_BG_WIDTH_BYTES     {(avatar['avatar_x_range'][1] - avatar['avatar_x_range'][0] + 7) // 8}
#define AVATAR_BG_HEIGHT          {avatar['avatar_y_range'][1] - avatar['avatar_y_range'][0]}

typedef struct {{
    unsigned short action;
    unsigned short parts[AVATAR_CATEGORY_COUNT];
}} AvatarAction;

extern const StorySprite __far avatar_sprites[AVATAR_SPRITE_COUNT];
extern const AvatarAction __far avatar_actions[AVATAR_ACTION_COUNT];
extern const unsigned short __far avatar_kira_actions[AVATAR_KIRA_ACTION_COUNT];

#endif /* AVATAR_DATA_H */
"""
    parts = ["/* Generated by tools/build_story_assets.py.  Do not edit. */\n\n",
             '#include "avatar_data.h"\n\n']
    # Dummy sprite at index 0.
    parts.append("const unsigned char __far avatar_dummy[1] = { 0 };\n\n")
    for i, sprite in enumerate(sprites):
        if sprite is None:
            continue
        prefix = f"avatar_spr_{i}"
        for suffix, plane in zip(("b", "r", "g", "e", "m"),
                                 sprite.planes + [sprite.mask]):
            parts.append(
                f"const unsigned char __far {prefix}_{suffix}[{sprite.width_bytes * sprite.height}] = {{\n"
                f"{format_bytes(plane)}\n}};\n\n")
    parts.append("const StorySprite __far avatar_sprites[AVATAR_SPRITE_COUNT] = {\n")
    parts.append("    { avatar_dummy, avatar_dummy, avatar_dummy, avatar_dummy, avatar_dummy, 0, 0, 0, 0 },\n")
    for i, sprite in enumerate(sprites):
        if sprite is None:
            continue
        prefix = f"avatar_spr_{i}"
        parts.append(
            f"    {{ {prefix}_b, {prefix}_r, {prefix}_g, {prefix}_e, {prefix}_m, "
            f"{sprite.x_byte}, {sprite.y}, {sprite.width_bytes}, {sprite.height} }},\n")
    parts.append("};\n\n")

    parts.append("const AvatarAction __far avatar_actions[AVATAR_ACTION_COUNT] = {\n")
    for action, ids in avatar["actions"]:
        parts.append(
            "    { %d, { %s } },\n" % (action, ", ".join(str(v) for v in ids)))
    parts.append("};\n\n")
    parts.append("const unsigned short __far avatar_kira_actions[AVATAR_KIRA_ACTION_COUNT] = {\n    ")
    parts.append(", ".join(str(v) for v in avatar["kira_actions"]))
    parts.append("\n};\n")
    return header, "".join(parts)


def build_previews(frame_idx, frame_mask, bg_indices, avatar):
    pal = np.array(PALETTE, dtype=np.uint8)
    for i, (bname, _) in enumerate(BG_FILES):
        comp = frame_idx.copy()
        comp = np.where(frame_mask, comp, bg_indices[i])
        Image.fromarray(pal[comp], "RGB").save(BUILD / f"story_preview_{bname}.png")

    # Compose the current school background with body, arm and the parts
    # for actions 2 and 15 so the flat-part assembly can be inspected.
    for action in (2, 15):
        comp = frame_idx.copy()
        comp = np.where(frame_mask, comp, bg_indices[1])
        ids = [avatar["sprite_ids"]["body"], avatar["sprite_ids"]["arm"]]
        action_ids = next((p for a, p in avatar["actions"] if a == action), None)
        if action_ids:
            ids.extend([v for v in action_ids if v])
        for sid in ids:
            sprite = avatar["sprites"][sid - 1]
            for row in range(sprite.height):
                y = sprite.y + row
                if y < 0 or y >= SH:
                    continue
                for col in range(sprite.width_bytes):
                    xbase = sprite.x_byte * 8 + col * 8
                    for bit in range(8):
                        if not (sprite.mask[row, col] & (0x80 >> bit)):
                            continue
                        x = xbase + bit
                        if 0 <= x < SW:
                            comp[y, x] = (int(sprite.planes[0][row, col]) >> (7 - bit) & 1) | \
                                         ((int(sprite.planes[1][row, col]) >> (7 - bit) & 1) << 1) | \
                                         ((int(sprite.planes[2][row, col]) >> (7 - bit) & 1) << 2) | \
                                         ((int(sprite.planes[3][row, col]) >> (7 - bit) & 1) << 3)
        Image.fromarray(pal[comp], "RGB").save(BUILD / f"story_preview_action{action}.png")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preview", action="store_true")
    args = parser.parse_args(argv)
    BUILD.mkdir(exist_ok=True)

    frame_rgb, frame_mask, frame_colors, frame_idx = build_frame()
    global PALETTE
    PALETTE = [(0, 0, 0)] + frame_colors + \
              [rgb4(c) for c in GENERAL_PALETTE_RGB] + \
              [rgb4(SKIP_COLOR_RGB), rgb4(TEXT_COLOR_RGB)]
    if len(PALETTE) != 16:
        raise RuntimeError(f"palette must have 16 entries, got {len(PALETTE)}")
    print("palette:")
    for i, c in enumerate(PALETTE):
        print(f"  {i:2d}: {c}")

    bg_indices = []
    for bname, fname in BG_FILES:
        idx, visible = build_background(bname, fname, frame_mask, bname == "room")
        bg_indices.append(idx)
    # The common background region is the frame opening.
    bg_region = open_region(~frame_mask)
    print("background region (x_byte,y,wbytes,h):", bg_region)

    # Large backgrounds live in an on-disk resource file, not in the EXE.
    resource = bytearray()
    for idx in bg_indices:
        planes = mask_to_planes(idx, *bg_region[:3], bg_region[3])
        for plane in planes:
            resource.extend(plane.tobytes())
    resource_path = ROOT / "LOVENEST.RES"
    resource_path.write_bytes(bytes(resource))
    print(f"wrote {resource_path} ({len(resource)} bytes)")

    logo_idx, logo_palette = build_logo(frame_mask)
    # Region of the logo's nonzero pixels.
    logo_ys, logo_xs = np.where(logo_idx != 0)
    lx0, lx1 = int(logo_xs.min()), int(logo_xs.max()) + 1
    ly0, ly1 = int(logo_ys.min()), int(logo_ys.max()) + 1
    lxb = lx0 // 8
    lwb = (lx1 - lxb * 8 + 7) // 8
    logo_region = (lxb, ly0, lwb, ly1 - ly0)

    chapter_mask = build_chapter(frame_mask)
    chapter_x_byte, chapter_y, chapter_w, chapter_h = open_region(chapter_mask)
    chapter_region = (chapter_x_byte, chapter_y, chapter_w, chapter_h)

    avatar = build_avatar(frame_mask)
    choice_sprite, choice_slots, choice_pos = build_choice(frame_mask)
    skip_bits, skip_region, skip_size = build_skip()

    choice_dict = {
        "x_byte": choice_sprite.x_byte, "y": choice_sprite.y,
        "width_bytes": choice_sprite.width_bytes, "height": choice_sprite.height,
        "planes": choice_sprite.planes, "mask": choice_sprite.mask,
    }
    story_header, story_c = emit_story_data(
        frame_idx, bg_indices, bg_region,
        logo_idx, logo_region, logo_palette, chapter_mask, chapter_region,
        choice_dict, (choice_pos[0], choice_pos[1]), choice_slots,
        skip_bits, skip_size, skip_region)
    avatar_header, avatar_c = emit_avatar(avatar)

    (SRC / "story_data.h").write_text(story_header, encoding="utf-8", newline="\n")
    (SRC / "story_data.c").write_text(story_c, encoding="utf-8", newline="\n")
    (SRC / "avatar_data.h").write_text(avatar_header, encoding="utf-8", newline="\n")
    (SRC / "avatar_data.c").write_text(avatar_c, encoding="utf-8", newline="\n")
    print(f"wrote {SRC / 'story_data.c'} ({len(story_c)} bytes)")
    print(f"wrote {SRC / 'avatar_data.c'} ({len(avatar_c)} bytes)")
    print("avatar x range:", avatar["avatar_x_range"], "opening x range:",
          avatar["opening_x_range"])

    if args.preview:
        build_previews(frame_idx, frame_mask, bg_indices, avatar)
        print("wrote preview images")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
