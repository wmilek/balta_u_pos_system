#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Draw the recording of record_demo.py as an animated GIF, for the README.

    pip install pillow
    python docs/tools/render_gif.py

Reads docs/_static/demo/demo.js and writes docs/_static/demo/pos-demo.gif.
Fonts are looked up with fontconfig: JetBrains Mono and Inter if they are
installed, DejaVu otherwise.
"""

import json
import os
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
DEMO = os.path.join(HERE, "..", "_static", "demo")

CW, CH = 10, 22                 # one character cell
PAD, BAR, FOOT = 18, 38, 70
COLS, ROWS = 80, 24
W = COLS * CW + 2 * PAD
H = BAR + ROWS * CH + 2 * PAD + FOOT

BG, PANEL, EDGE = "#0b1016", "#121a23", "#243140"
FG, DIMC, BRIGHT = "#c9d4de", "#6f7f8f", "#ffffff"
ACCENT, WARN, MUTED = "#3ddbc0", "#ffb454", "#8a99a8"

BOLD, DIM, REVERSE = 1, 2, 4
# Which arms of the cell a line-drawing character has: up, right, down, left.
ARMS = {"─": "rl", "│": "ud", "┌": "rd", "┐": "ld", "└": "ur", "┘": "ul",
        "├": "urd", "┤": "uld", "┬": "rdl", "┴": "url", "┼": "urdl"}


def font(pattern, size):
    try:
        path = subprocess.run(["fc-match", "-f", "%{file}", pattern],
                              capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        sys.exit("fontconfig (fc-match) is needed to find the fonts")
    return ImageFont.truetype(path, size)


MONO = font("JetBrains Mono,DejaVu Sans Mono:style=Regular", 16.5)
MONO_B = font("JetBrains Mono,DejaVu Sans Mono:bold", 16.5)
SANS = font("Inter,DejaVu Sans:style=Regular", 16)
SANS_B = font("Inter,DejaVu Sans:style=Semi Bold,Bold", 14)
SMALL = font("JetBrains Mono,DejaVu Sans Mono:style=Regular", 13.5)


def mix(a, b, t):
    a, b = (tuple(int(c[i:i + 2], 16) for i in (1, 3, 5)) for c in (a, b))
    return "#%02x%02x%02x" % tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def draw_screen(d, rows, cursor, faded):
    x0, y0 = PAD, BAR + PAD
    for y, runs in enumerate(rows):
        x = 0
        for style, text in runs:
            fg = BRIGHT if style & BOLD else DIMC if style & DIM else FG
            bg = None
            if style & REVERSE:
                fg, bg = PANEL, (BRIGHT if style & BOLD else FG)
            if faded:
                fg = mix(fg, PANEL, 0.72)
                bg = bg and mix(bg, PANEL, 0.72)
            for ch in text:
                px, py = x0 + x * CW, y0 + y * CH
                if bg:
                    d.rectangle([px, py, px + CW - 1, py + CH - 1], fill=bg)
                if ch in ARMS:
                    cx, cy = px + CW // 2, py + CH // 2
                    arms = ARMS[ch]
                    if "u" in arms:
                        d.line([cx, py, cx, cy], fill=fg)
                    if "d" in arms:
                        d.line([cx, cy, cx, py + CH], fill=fg)
                    if "l" in arms:
                        d.line([px, cy, cx, cy], fill=fg)
                    if "r" in arms:
                        d.line([cx, cy, px + CW, cy], fill=fg)
                elif ch != " ":
                    f = MONO_B if style & BOLD else MONO
                    d.text((px + CW / 2, py + CH / 2 + 1), ch, font=f,
                           fill=fg, anchor="mm")
                x += 1
    if cursor and not faded:
        px, py = x0 + cursor[1] * CW, y0 + cursor[0] * CH
        d.rectangle([px, py + 2, px + CW - 2, py + CH - 3], fill=ACCENT)


def wrap(d, text, f, width):
    lines, line = [], ""
    for word in text.split():
        trial = (line + " " + word).strip()
        if d.textlength(trial, font=f) <= width or not line:
            line = trial
        else:
            lines.append(line)
            line = word
    return lines + [line]


def draw_frame(demo, index, rows, scene):
    fr = demo["frames"][index]
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, W - 1, H - 1], 12, fill=PANEL, outline=EDGE)

    # Title bar: what this is, and where in the story.
    for i, c in enumerate(("#ff5f57", "#febc2e", "#28c840")):
        d.ellipse([16 + i * 18, 14, 26 + i * 18, 24], fill=mix(c, PANEL, 0.35))
    d.text((80, BAR / 2 + 1), "serial console of the POS firmware",
           font=SMALL, fill=MUTED, anchor="lm")
    label = f"{scene + 1}/{len(demo['scenes'])}  {demo['scenes'][scene]['title']}"
    d.text((W - 18, BAR / 2 + 1), label, font=SANS_B, fill=ACCENT, anchor="rm")
    d.line([1, BAR, W - 2, BAR], fill=EDGE)

    cut = fr.get("fx") == "cut"
    draw_screen(d, rows, fr.get("cur"), cut)
    if cut:
        bw, bh = 300, 76
        bx, by = (W - bw) // 2, BAR + PAD + (ROWS * CH - bh) // 2
        d.rounded_rectangle([bx, by, bx + bw, by + bh], 10, fill=BG,
                            outline=WARN, width=2)
        d.text((W / 2, by + bh / 2), "POWER CUT", font=font(
            "Inter,DejaVu Sans:bold", 26), fill=WARN, anchor="mm")

    # Footer: the caption, and the keys being pressed.
    top = BAR + ROWS * CH + 2 * PAD
    d.line([1, top, W - 2, top], fill=EDGE)
    keys = fr.get("k")
    kw = 0
    if keys:
        kw = int(d.textlength(keys, font=SMALL)) + 24
        kx = W - PAD - kw
        d.rounded_rectangle([kx, top + 21, kx + kw, top + 49], 6,
                            fill=BG, outline=EDGE)
        d.text((kx + kw / 2, top + 35), keys, font=SMALL, fill=FG, anchor="mm")
    lines = wrap(d, demo["captions"][fr["c"]], SANS, W - 2 * PAD - kw - 16)
    ty = top + FOOT / 2 - (len(lines) - 1) * 11
    for i, line in enumerate(lines[:2]):
        d.text((PAD, ty + i * 22), line, font=SANS, fill=BRIGHT, anchor="lm")
    return img


def main():
    with open(os.path.join(DEMO, "demo.js"), encoding="utf-8") as f:
        text = f.read()
    demo = json.loads(text[text.index("{"):text.rindex("}") + 1])

    rows = [[] for _ in range(ROWS)]
    starts = [s["frame"] for s in demo["scenes"]]
    images, hold = [], []
    for i, fr in enumerate(demo["frames"]):
        for y, runs in fr["rows"].items():
            rows[int(y)] = runs
        scene = max(n for n, s in enumerate(starts) if s <= i)
        images.append(draw_frame(demo, i, rows, scene))
        hold.append(fr["d"])

    # One palette for all frames, so that only what changed is stored.
    sample = Image.new("RGB", (W, H * 4))
    for n, i in enumerate((0, len(images) // 3, 2 * len(images) // 3, -1)):
        sample.paste(images[i], (0, n * H))
    cut = next(im for im, fr in zip(images, demo["frames"]) if fr.get("fx"))
    sample.paste(cut.crop((0, H // 3, W, 2 * H // 3)), (0, 0))
    palette = sample.quantize(64, dither=Image.Dither.NONE)
    frames = [im.quantize(palette=palette, dither=Image.Dither.NONE)
              for im in images]

    out = os.path.normpath(os.path.join(DEMO, "pos-demo.gif"))
    frames[0].save(out, save_all=True, append_images=frames[1:], duration=hold,
                   loop=0, optimize=False, disposal=1)
    print(f"{out}: {W}x{H}, {len(frames)} frames, "
          f"{os.path.getsize(out) // 1024} KiB")
    frames[0].convert("RGB").save(os.path.join(DEMO, "pos-demo-poster.png"))


if __name__ == "__main__":
    main()
