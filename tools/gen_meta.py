#!/usr/bin/env python3
"""Generate crisp 16-bit pixel-art Aroma metadata textures for Mt. Hood 'Squatch Hunter (Wii U)."""

import math
import os
from PIL import Image, ImageDraw

OUT_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "meta")
os.makedirs(OUT_DIR, exist_ok=True)

# Simple 5x7 crisp bitmap font
FONT_5X7 = {
    'A': ["01110","10001","10001","11111","10001","10001","10001"],
    'B': ["11110","10001","10001","11110","10001","10001","11110"],
    'C': ["01111","10000","10000","10000","10000","10000","01111"],
    'D': ["11110","10001","10001","10001","10001","10001","11110"],
    'E': ["11111","10000","10000","11110","10000","10000","11111"],
    'F': ["11111","10000","10000","11110","10000","10000","10000"],
    'G': ["01111","10000","10000","10111","10001","10001","01110"],
    'H': ["10001","10001","10001","11111","10001","10001","10001"],
    'I': ["01110","00100","00100","00100","00100","00100","01110"],
    'J': ["00111","00010","00010","00010","10010","10010","01100"],
    'K': ["10001","10010","10100","11000","10100","10010","10001"],
    'L': ["10000","10000","10000","10000","10000","10000","11111"],
    'M': ["10001","11011","10101","10101","10001","10001","10001"],
    'N': ["10001","11001","10101","10011","10001","10001","10001"],
    'O': ["01110","10001","10001","10001","10001","10001","01110"],
    'P': ["11110","10001","10001","11110","10000","10000","10000"],
    'Q': ["01110","10001","10001","10001","10101","10010","01101"],
    'R': ["11110","10001","10001","11110","10100","10010","10001"],
    'S': ["01111","10000","10000","01110","00001","00001","11110"],
    'T': ["11111","00100","00100","00100","00100","00100","00100"],
    'U': ["10001","10001","10001","10001","10001","10001","01110"],
    'V': ["10001","10001","10001","10001","10001","01010","00100"],
    'W': ["10001","10001","10001","10101","10101","11011","10001"],
    'X': ["10001","10001","01010","00100","01010","10001","10001"],
    'Y': ["10001","10001","01010","00100","00100","00100","00100"],
    'Z': ["11111","00001","00010","00100","01000","10000","11111"],
    '0': ["01110","10011","10101","10101","11001","10001","01110"],
    '1': ["00100","01100","00100","00100","00100","00100","01110"],
    '2': ["01110","10001","00001","00110","01000","10000","11111"],
    '3': ["11110","00001","00001","01110","00001","00001","11110"],
    '4': ["00010","00110","01010","10010","11111","00010","00010"],
    '5': ["11111","10000","11110","00001","00001","10001","01110"],
    '6': ["01110","10000","11110","10001","10001","10001","01110"],
    '7': ["11111","00001","00010","00100","01000","01000","01000"],
    '8': ["01110","10001","10001","01110","10001","10001","01110"],
    '9': ["01110","10001","10001","01111","00001","00001","01110"],
    "'": ["00100","00100","01000","00000","00000","00000","00000"],
    '.': ["00000","00000","00000","00000","00000","01100","01100"],
    '-': ["00000","00000","00000","11111","00000","00000","00000"],
    '!': ["00100","00100","00100","00100","00100","00000","00100"],
    '/': ["00001","00010","00010","00100","01000","01000","10000"],
    '+': ["00000","00100","00100","11111","00100","00100","00000"],
    ':': ["00000","01100","01100","00000","01100","01100","00000"],
    ' ': ["00000","00000","00000","00000","00000","00000","00000"],
}

def draw_text(img, x, y, text, color, scale=2, shadow=(10, 12, 20)):
    draw = ImageDraw.Draw(img)
    cx = x
    for ch in text.upper():
        glyph = FONT_5X7.get(ch, FONT_5X7[' '])
        for ry, row in enumerate(glyph):
            for rx, bit in enumerate(row):
                if bit == '1':
                    px = cx + rx * scale
                    py = y + ry * scale
                    if shadow:
                        draw.rectangle([px + scale // 2, py + scale // 2,
                                        px + scale - 1 + scale // 2, py + scale - 1 + scale // 2], fill=shadow)
        cx += 6 * scale
    cx = x
    for ch in text.upper():
        glyph = FONT_5X7.get(ch, FONT_5X7[' '])
        for ry, row in enumerate(glyph):
            for rx, bit in enumerate(row):
                if bit == '1':
                    px = cx + rx * scale
                    py = y + ry * scale
                    draw.rectangle([px, py, px + scale - 1, py + scale - 1], fill=color)
        cx += 6 * scale

def text_width(text, scale):
    return max(0, len(text) * 6 * scale - scale)

def lerp_color(c0, c1, t):
    t = max(0.0, min(1.0, t))
    return tuple(int(c0[i] + (c1[i] - c0[i]) * t) for i in range(3))

def draw_mt_hood(draw, cx, peak_y, base_y, half_w, dark_mode=False):
    h = max(1, base_y - peak_y)
    for y in range(peak_y, base_y):
        t = (y - peak_y) / h
        w_l = int(half_w * (t ** 1.05))
        w_r = int(half_w * 1.08 * (t ** 1.02))
        if 0.35 < t < 0.58:
            w_l += int(half_w * 0.08 * math.sin((t - 0.35) / 0.23 * math.pi))
        ridge_x = cx - int(w_l * 0.14) + int(math.sin(t * 7.0) * 3)
        snow_line = 0.62 + 0.06 * math.sin(y * 0.25)
        for x in range(cx - w_l, cx + w_r + 1):
            if x < ridge_x:
                if dark_mode:
                    c = (32, 48, 78) if t < snow_line else (18, 26, 44)
                else:
                    c = (155, 195, 232) if t < 0.34 else ((70, 108, 160) if t < 0.72 else (46, 68, 108))
            else:
                if dark_mode:
                    c = (118, 142, 178) if t < snow_line else (36, 48, 72)
                else:
                    c = (252, 246, 240) if t < snow_line else (106, 98, 118)
            draw.point((x, y), fill=c)

def draw_pine_silhouette(draw, cx, top_y, bot_y, half_w, color):
    h = max(1, bot_y - top_y)
    for y in range(top_y, bot_y):
        t = (y - top_y) / h
        tier = ((y - top_y) % max(4, h // 6)) / max(4, h // 6)
        w = max(1, int(half_w * (0.14 + 0.86 * t) * (0.68 + 0.36 * tier)))
        draw.line([(cx - w, y), (cx + w, y)], fill=color)

def draw_squatch_badge(draw, cx, cy, scale=1, fur=(112, 62, 34), shade=(62, 32, 18), face=(222, 178, 134)):
    art = [
        "....111111....",
        "...12222221...",
        "..1222222221..",
        "..1211111121..",
        "..1213113121..",
        "..1233333321..",
        "..1223333221..",
        ".112222222211.",
        "12221222212221",
        "1221.2222.1221",
        "121..2222..121",
        "131..2222..131",
        ".....2222.....",
        "....222222....",
        "...222..222...",
        "..222....222..",
        "..221....122..",
        ".2221....1222.",
    ]
    ox = cx - (len(art[0]) * scale) // 2
    oy = cy - (len(art) * scale) // 2
    cmap = {'1': shade, '2': fur, '3': face}
    for ry, row in enumerate(art):
        for rx, ch in enumerate(row):
            if ch in cmap:
                draw.rectangle([ox + rx * scale, oy + ry * scale,
                                ox + (rx + 1) * scale - 1, oy + (ry + 1) * scale - 1], fill=cmap[ch])

def make_icon():
    img = Image.new("RGB", (128, 128), (18, 30, 54))
    draw = ImageDraw.Draw(img)
    for y in range(128):
        t = y / 127.0
        c = lerp_color((28, 52, 96), (235, 138, 92), min(1.0, t * 1.1)) if y < 86 else lerp_color((26, 62, 42), (12, 34, 24), (y - 86) / 42.0)
        draw.line([(0, y), (127, y)], fill=c)
    draw_mt_hood(draw, 64, 20, 88, 54)
    for x, top, w in [(12, 62, 14), (28, 70, 12), (100, 68, 12), (116, 60, 14)]:
        draw_pine_silhouette(draw, x, top, 98, w, (18, 58, 36))
    draw_squatch_badge(draw, 64, 72, scale=3)
    # Crisp gold frame
    draw.rectangle([2, 2, 125, 125], outline=(242, 198, 92), width=3)
    t = "MT. HOOD"
    draw_text(img, (128 - text_width(t, 2)) // 2, 102, t, (255, 240, 190), scale=2)
    img.save(os.path.join(OUT_DIR, "icon.png"))

def make_boot_drc():
    img = Image.new("RGB", (854, 480), (16, 26, 48))
    draw = ImageDraw.Draw(img)
    # Render at 427x240 logical and upscale crisp 2x!
    low = Image.new("RGB", (427, 240), (16, 26, 48))
    ld = ImageDraw.Draw(low)
    for y in range(240):
        if y < 146:
            c = lerp_color((26, 44, 88), (226, 134, 92), (y / 146.0) ** 1.35)
        else:
            c = lerp_color((22, 66, 42), (10, 30, 20), (y - 146) / 94.0)
        ld.line([(0, y), (426, y)], fill=c)
    # Twinkling stars
    for sx, sy in [(22,18),(58,28),(96,14),(156,22),(268,18),(324,14),(366,28),(402,20),(38,48),(388,44)]:
        ld.point((sx, sy), fill=(255, 250, 232))
    draw_mt_hood(ld, 214, 52, 152, 138)
    for x, top, w in [(24, 102, 22), (56, 118, 18), (370, 116, 18), (402, 98, 22)]:
        draw_pine_silhouette(ld, x, top, 166, w, (16, 54, 34))
    draw_squatch_badge(ld, 118, 146, scale=2)
    # Gold title plate
    ld.rectangle([42, 16, 385, 62], fill=(18, 24, 36), outline=(238, 192, 86), width=2)
    t1 = "MT. HOOD"
    t2 = "'SQUATCH HUNTER"
    draw_text(low, (427 - text_width(t1, 2)) // 2, 22, t1, (255, 226, 132), scale=2)
    draw_text(low, (427 - text_width(t2, 2)) // 2, 41, t2, (255, 248, 232), scale=2)
    sub = "WII U GAMEPAD + WII REMOTE EDITION"
    draw_text(low, (427 - text_width(sub, 1)) // 2, 206, sub, (240, 218, 166), scale=1)
    img = low.resize((854, 480), Image.Resampling.NEAREST)
    img.save(os.path.join(OUT_DIR, "bootDrcTex.png"))
    img.save(os.path.join(OUT_DIR, "bootDrcTex.tga"))

def make_boot_tv():
    low = Image.new("RGB", (640, 360), (10, 14, 24))
    ld = ImageDraw.Draw(low)
    for y in range(360):
        t = y / 359.0
        c = lerp_color((10, 14, 26), (18, 24, 38), t)
        ld.line([(0, y), (639, y)], fill=c)
    draw_mt_hood(ld, 320, 76, 200, 138, dark_mode=True)
    for x, top, w in [(140, 160, 24), (176, 174, 20), (464, 174, 20), (500, 160, 24)]:
        draw_pine_silhouette(ld, x, top, 212, w, (18, 28, 42))
    t1 = "MT. HOOD 'SQUATCH HUNTER"
    t2 = "PLAY ON WII U GAMEPAD"
    t3 = "OR POINT A WII REMOTE AT THE TV"
    draw_text(low, (640 - text_width(t1, 3)) // 2, 224, t1, (242, 198, 96), scale=3)
    draw_text(low, (640 - text_width(t2, 2)) // 2, 266, t2, (226, 232, 244), scale=2)
    draw_text(low, (640 - text_width(t3, 2)) // 2, 294, t3, (148, 162, 188), scale=2)
    img = low.resize((1280, 720), Image.Resampling.NEAREST)
    img.save(os.path.join(OUT_DIR, "bootTvTex.png"))
    img.save(os.path.join(OUT_DIR, "bootTvTex.tga"))

if __name__ == "__main__":
    make_icon()
    make_boot_drc()
    make_boot_tv()
    print("Generated Aroma metadata assets in", OUT_DIR)
