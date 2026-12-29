#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Record the demonstration that the README and the documentation play.

The recording is the real program: the application built for native_sim is
started, driven through its pseudo-terminals as tests/ui does, and the screen
it draws is captured after each step. A power cut is the simulator killed.

    west build -b native_sim -d build/sim balta_u_pos_system/app
    pip install pyte pillow
    python balta_u_pos_system/docs/tools/record_demo.py build/sim/zephyr/zephyr.exe
    python balta_u_pos_system/docs/tools/render_gif.py

Writes docs/_static/demo/demo.js, which demo-player.js plays on the landing
page and render_gif.py turns into the GIF of the README, and docs/_screens/,
the single screens that the pages show.

The story is story() below, the single screens are in screens(). Run it again
whenever a screen they show changes.
"""

import argparse
import html
import json
import os
import re
import select
import subprocess
import sys
import tempfile
import time
import tty

import pyte

ENTER, ESC, DEL, END = "\r", "\x1b", "\x1b[3~", "\x1b[F"
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "_static", "demo", "demo.js")
SCREENS = os.path.join(HERE, "..", "_screens")

BOLD, DIM, REVERSE = 1, 2, 4


class Term:
    """The program and a VT100 terminal (pyte) on its first UART."""

    # pyte ignores the DEC line-drawing set in UTF-8 mode, and has no faint
    # text. feed() translates the first and carries the second as italics.
    LINES = {ord(a): b.encode() for a, b in zip("jklmnqtuvwx", "┘┐┌└┼─├┤┴┬│")}

    def __init__(self, exe, flash):
        self.exe, self.flash = exe, flash
        self.start()

    def start(self):
        self.proc = subprocess.Popen(
            [self.exe, f"--flash={self.flash}"],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        ttys = {}
        while len(ttys) < 2:
            line = self.proc.stdout.readline()
            assert line, "the program ended"
            m = re.search(r"(uart\w*) connected to pseudotty: (\S+)", line)
            if m:
                ttys[m[1]] = m[2]
        names = sorted(ttys)
        self.fd = os.open(ttys[names[0]], os.O_RDWR | os.O_NOCTTY)
        self.scanner = os.open(ttys[names[1]], os.O_RDWR | os.O_NOCTTY)
        tty.setraw(self.fd)
        tty.setraw(self.scanner)
        self.screen = pyte.Screen(80, 24)
        self.stream = pyte.ByteStream(self.screen)
        self.graphics, self.esc = False, b""

    def power_cut(self):
        self.proc.kill()
        self.proc.wait()
        os.close(self.fd)
        os.close(self.scanner)

    def feed(self, data):
        out = bytearray()
        for b in data:
            c = bytes([b])
            if self.esc:
                self.esc += c
                if self.esc[1:2] == b"(":
                    if len(self.esc) == 3:      # ESC ( 0 or ESC ( B
                        self.graphics = c == b"0"
                        self.esc = b""
                elif self.esc[1:2] != b"[" or 0x40 <= b <= 0x7e and \
                        len(self.esc) > 2:
                    out += b"\x1b[0;3m" if self.esc == b"\x1b[0;2m" \
                        else self.esc
                    self.esc = b""
            elif b == 0x1b:
                self.esc = c
            else:
                out += self.LINES.get(b, c) if self.graphics else c
        self.stream.feed(bytes(out))

    def pump(self, seconds):
        end = time.monotonic() + seconds
        while (left := end - time.monotonic()) > 0:
            if select.select([self.fd], [], [], left)[0]:
                self.feed(os.read(self.fd, 65536))

    @property
    def text(self):
        return "\n".join(self.screen.display)

    def see(self, *wanted, timeout=8):
        end = time.monotonic() + timeout
        while not all(w in self.text for w in wanted):
            assert time.monotonic() < end, f"no {wanted} in\n{self.text}"
            self.pump(0.02)
        self.pump(0.08)

    def type(self, *keys):
        for k in keys:
            os.write(self.fd, k.encode())
            # Esc and the start of an arrow key are told apart by time.
            self.pump(0.15 if k == ESC else 0.06)

    def scan(self, code):
        os.write(self.scanner, (code + "\r\n").encode())

    def rows(self):
        """The screen as rows of [style, text] runs."""
        rows = []
        for y in range(self.screen.lines):
            line, runs = self.screen.buffer[y], []
            for x in range(self.screen.columns):
                ch = line[x]
                style = (BOLD if ch.bold else 0) | (DIM if ch.italics else 0) \
                    | (REVERSE if ch.reverse else 0)
                if runs and runs[-1][0] == style:
                    runs[-1][1] += ch.data
                else:
                    runs.append([style, ch.data])
            if runs and runs[-1][0] == 0:
                runs[-1][1] = runs[-1][1].rstrip()
                if not runs[-1][1]:
                    runs.pop()
            rows.append(runs)
        return rows

    def cursor(self):
        c = self.screen.cursor
        return None if c.hidden else [c.y, c.x]


class Recording:
    def __init__(self, term):
        self.t = term
        self.scenes, self.captions, self.frames = [], [], []
        self.last = [None] * 24
        self.caption = self.keys = None

    def scene(self, title):
        self.scenes.append({"title": title, "frame": len(self.frames)})

    def say(self, caption):
        if caption not in self.captions:
            self.captions.append(caption)
        self.caption = self.captions.index(caption)

    def snap(self, hold, caption=None, keys=None, effect=None):
        """Add the screen as it is now, shown for @hold ms."""
        if caption is not None:
            self.say(caption)
        if keys is not None:
            self.keys = keys or None
        rows = self.t.rows() if self.t else self.last
        changed = {str(y): r for y, r in enumerate(rows) if r != self.last[y]}
        self.last = rows
        frame = {"d": hold, "c": self.caption, "rows": changed}
        if self.t and self.t.cursor():
            frame["cur"] = self.t.cursor()
        if self.keys:
            frame["k"] = self.keys
        if effect:
            frame["fx"] = effect
        self.frames.append(frame)

    def type(self, text, shown=None, each=110, after=ENTER, hold=350,
             wait=None):
        """Type @text key by key, then @after, and show the result for @hold
        ms once @wait is on the screen. @shown is what the key label says,
        for what must not be read."""
        for i in range(len(text)):
            self.t.type(text[i])
            self.snap(each, keys=(shown or text)[:i + 1])
        if after:
            self.press(after, (shown or text) + " ⏎", hold, wait)

    def press(self, key, label, hold=350, wait=None):
        self.t.type(key)
        if wait:
            self.t.see(wait)
        self.snap(hold, keys=label)

    def save(self, path):
        data = {
            "cols": 80, "rows": 24,
            "scenes": self.scenes, "captions": self.captions,
            "frames": self.frames,
        }
        with open(path, "w", encoding="utf-8") as f:
            f.write("/* Generated by docs/tools/record_demo.py from the "
                    "program running on native_sim. */\n")
            f.write("window.POS_DEMO = ")
            json.dump(data, f, ensure_ascii=False, separators=(",", ":"))
            f.write(";\n")
        ms = sum(fr["d"] for fr in self.frames)
        print(f"{path}: {len(self.frames)} frames, {ms / 1000:.0f} s, "
              f"{os.path.getsize(path) // 1024} KiB")


def prepare(t):
    """Off the record: what a shop does once. A PIN of its own for the admin,
    and something to sell."""
    t.see("LOG IN")
    t.type("1", ENTER, "1234", ENTER)
    t.see("CHANGE MY PIN")
    t.type("9876", ENTER, "9876", ENTER)
    t.see("DATE AND TIME")
    t.type(DEL, "2026-12-29 10:20", ENTER)
    t.see("MAIN MENU")
    t.type("2")
    t.see("No products.")
    t.type("L")
    t.see("13 products added.")
    t.type(ESC)
    t.see("MAIN MENU")
    t.type("8")
    t.see("LOG IN")


def login(r, when, fast=False):
    each = 70 if fast else 120
    r.type("1", each=each, hold=200)
    if not fast:
        r.say("The board has no battery-backed clock, so it asks for the "
              "time at every start.")
    r.type("9876", shown="••••", each=each, hold=500 if fast else 1900,
           wait="DATE AND TIME")
    r.t.type(DEL)
    r.t.type(when)
    r.snap(300 if fast else 700, keys=when)


def story(r):
    t = r.t

    r.scene("Power on")
    t.see("LOG IN")
    r.snap(1800, "Power on. The firmware opens its store in the flash chip "
           "and asks who you are.", keys="")
    login(r, "2026-12-29 10:30")
    r.say("The whole interface is 80×24 text over a UART: any serial "
          "terminal is the display.")
    r.press(ENTER, "⏎", hold=2200, wait="MAIN MENU")

    r.scene("A sale")
    r.say("Sale. Type quantity*code…")
    r.press("1", "1", hold=1300, wait="Scan or type")
    r.type("3*1", hold=1300, wait="Woda")
    t.scan("2000000000107")
    t.see("Chleb")
    r.snap(1900, "…or scan. The barcode scanner is a second UART on the "
           "board.", keys="scanner: 2000000000107")
    r.say("Goods sold by weight ask for the kilograms.")
    r.type("21", hold=900, wait="Weight in kg")
    r.type("0,255", hold=1500, wait="10.20")
    r.say("Enter pays: cash or card.")
    r.press(ENTER, "⏎", hold=1500, wait="PAYMENT")
    r.press("1", "1", hold=800, wait="Amount given")
    r.type("50", after=None)
    r.say("Paid. One atomic append puts the receipt in the flash: it is "
          "there completely or not at all.")
    r.press(ENTER, "50 ⏎", hold=3000, wait="CHANGE")
    r.say("VAT is worked out per rate on the receipt total, in integer "
          "cents.")
    r.press("p", "P", hold=3000, wait="BALTA POS")
    r.press(END, "End", hold=2400, wait="not a fiscal receipt")
    t.type(ESC)
    t.see("SALE - PAID")

    r.scene("Power cut")
    r.say("Next customer. Halfway through the receipt…")
    r.press(ENTER, "⏎", hold=700, wait="Scan or type")
    r.type("2", hold=900, wait="Kawa")
    t.scan("2000000000121")
    t.see("Mas")
    r.snap(1400, keys="scanner: 2000000000121")
    t.power_cut()
    r.t = None
    r.snap(2600, "…the power is cut. (Here: the simulator is killed.)",
           keys="", effect="cut")
    t.start()
    r.t = t
    t.see("LOG IN")
    r.snap(1700, "Power back. The store reopens from one entry in the root "
           "registry.", keys="")
    login(r, "2026-12-29 10:34", fast=True)
    t.type(ENTER)
    t.see("MAIN MENU")
    t.type("3", "7")                   # Reports, Receipts
    t.see("WHICH PERIOD")
    t.type(ENTER)
    t.see("RECEIPTS", "cash")
    r.snap(3600, "Receipt 1 is there, complete. The unfinished one was only "
           "in RAM: nothing half-written reached the flash.",
           keys="Reports › Receipts")

    r.scene("Closing the day")
    t.type(ESC, "3")                   # Z report
    t.see("Make a Z report")
    t.type("y")
    t.see("Z REPORT 1")
    r.snap(3400, "The Z report closes the sales period, with its writes in "
           "an order that is safe to interrupt anywhere.",
           keys="Reports › Z report")
    r.press(END, "End", hold=2400, wait="SALES PLN")
    t.type(ESC, ESC)
    t.see("MAIN MENU")
    t.type("6", "3")                   # Settings, Storage
    t.see("STORAGE", "Open period")
    r.snap(4000, "All of it lives in an 8 MiB NOR flash chip, managed by "
           "baltaDB. No file system, no SQL.", keys="Settings › Storage")


LINES = {"─": "rl", "│": "ud", "┌": "rd", "┐": "ld", "└": "ur", "┘": "ul",
         "├": "urd", "┤": "uld", "┬": "rdl", "┴": "url", "┼": "urdl"}


def screen_html(t, label):
    """The screen as the markup demo-player.js builds, for a page to include."""
    out = [f'<figure class="pos-screen" aria-label="Screen: {html.escape(label)}">'
           '<div class="pd-view"><div class="pd-screen">']
    for runs in t.rows():
        row = ""
        for style, text in runs:
            cells = "".join(
                f'<i class="pd-l pd-l-{LINES[ch]}"></i>' if ch in LINES
                else html.escape(ch) for ch in text)
            row += f'<span class="pd-s{style}">{cells}</span>'
        out.append(f'<div class="pd-row">{row}</div>')
    out.append("</div></div></figure>")
    return "\n".join(out) + "\n"


def screens(t, keep):
    """Every screen a page shows, from one session with a few sales in it."""
    t.see("LOG IN")
    keep("login", "Log in")
    t.type("1", ENTER, "9876", ENTER)
    t.see("DATE AND TIME")
    t.type(DEL, "2026-12-29 10:30", ENTER)
    t.see("MAIN MENU")
    keep("menu", "Main menu")

    t.type("2")
    t.see("PRODUCTS", "Woda")
    t.type(END)
    t.see("13 of 13")
    t.type("\x1b[A")                    # up: a product sold by weight
    t.see("12 of 13")
    keep("products", "Products")
    t.type(ENTER)
    t.see("Ser")
    t.pump(0.3)
    keep("product-edit", "Edit a product")
    t.type(ESC)
    t.see("PRODUCTS")
    t.type(ESC)
    t.see("MAIN MENU")

    t.type("1")
    t.see("Scan or type")
    t.type("3*1", ENTER)
    t.scan("2000000000107")
    t.see("Chleb")
    t.type("21", ENTER)
    t.see("Weight in kg")
    t.type("0,255", ENTER)
    t.see("10.20")
    keep("sale", "Sale")
    t.type(ENTER)
    t.see("PAYMENT")
    keep("payment", "Payment")
    t.type("1")
    t.see("Amount given")
    t.type("50", ENTER)
    t.see("CHANGE")
    t.type("p")
    t.see("BALTA POS")
    keep("receipt", "Receipt")
    t.type(END)
    t.see("not a fiscal receipt")
    keep("receipt-end", "Receipt, the end")
    t.type(ESC)
    t.see("SALE - PAID")
    t.type(ENTER)
    t.see("Scan or type")
    t.type("2", ENTER, "12", ENTER, "6", ENTER, ENTER)
    t.see("PAYMENT")
    t.type("2")                         # card
    t.see("Receipt 2")
    t.type(ENTER)
    t.see("Scan or type")
    t.type("5", ENTER, ESC)
    t.see("Cancel the whole receipt?")
    t.type("y")
    t.see("cancelled")
    t.type(ESC)
    t.see("MAIN MENU")

    t.type("3", "2")
    t.see("X REPORT")
    keep("x-report", "X report")
    t.type(END)
    t.see("SALES PLN")
    keep("x-report-end", "X report, the end")
    t.type(ESC, "7")
    t.see("WHICH PERIOD")
    t.type(ENTER)
    t.see("RECEIPTS", "cancelled")
    keep("receipts", "Receipts")
    t.type(ESC, ESC)
    t.see("MAIN MENU")

    t.type("4")
    t.see("VAT RATES")
    keep("vat", "VAT rates")
    t.type(ESC, "5")
    t.see("OPERATORS")
    keep("operators", "Operators")
    t.type(ESC, "6", "3")
    t.see("STORAGE", "Open period")
    keep("storage", "Storage")
    t.type(ESC, "4")
    t.see("AUDIT TRAIL")
    keep("audit", "Audit trail")
    t.type(ESC, "5")
    t.see("pos:~$")
    t.type("pos status\r")
    t.see("receipts stored")
    t.type("pos receipt 2\r")
    t.see("Card")
    t.pump(0.3)
    keep("shell", "Shell")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("exe", help="zephyr.exe of the application")
    ap.add_argument("-o", "--out", default=OUT)
    ap.add_argument("--screens", default=SCREENS,
                    help="directory for the single screens")
    args = ap.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        t = Term(args.exe, os.path.join(tmp, "flash.bin"))
        try:
            prepare(t)
            t.power_cut()
            t.start()
            r = Recording(t)
            story(r)
        finally:
            if t.proc.poll() is None:
                t.power_cut()
        r.save(os.path.normpath(args.out))

        os.makedirs(args.screens, exist_ok=True)
        t = Term(args.exe, os.path.join(tmp, "screens.bin"))

        def keep(name, label):
            t.pump(0.15)
            path = os.path.join(args.screens, name + ".html")
            with open(path, "w", encoding="utf-8") as f:
                f.write(screen_html(t, label))

        try:
            prepare(t)
            t.power_cut()
            t.start()
            screens(t, keep)
        finally:
            t.power_cut()
        print(f"{os.path.normpath(args.screens)}: "
              f"{len(os.listdir(args.screens))} screens")


if __name__ == "__main__":
    sys.exit(main())
