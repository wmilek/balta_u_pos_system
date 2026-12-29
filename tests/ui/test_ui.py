# SPDX-License-Identifier: Apache-2.0
"""Drive the real program on native_sim as a user at a terminal would.

    west build -b native_sim -d build app
    pytest tests/ui --exe build/zephyr/zephyr.exe

Two tests need limits that can be reached:

    west build -b native_sim -d build_small app -- \\
        -DCONFIG_POS_RECEIPTS_PER_PERIOD=3 -DCONFIG_POS_AUTO_LOGOUT_S=10
    pytest tests/ui --exe ... --exe-small build_small/zephyr/zephyr.exe

The terminal is pyte, a VT100 emulator, on the program's first
pseudo-terminal; the barcode scanner is the second. Needs `pip install pytest
pyte`.
"""

import os
import re
import select
import subprocess
import time
import tty

import pyte
import pytest

ENTER, ESC, UP, DOWN = "\r", "\x1b", "\x1b[A", "\x1b[B"
LEFT, RIGHT, DEL, F_END = "\x1b[D", "\x1b[C", "\x1b[3~", "\x1b[F"


class Pos:
    def __init__(self, exe, flash):
        self.exe, self.flash, self.proc = exe, flash, None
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
        self.sent = 0

    def stop(self):
        """Cut the power."""
        self.proc.kill()
        self.proc.wait()
        os.close(self.fd)
        os.close(self.scanner)

    def restart(self):
        self.stop()
        self.start()

    def pump(self, seconds):
        end = time.monotonic() + seconds
        while (left := end - time.monotonic()) > 0:
            if select.select([self.fd], [], [], left)[0]:
                data = os.read(self.fd, 65536)
                self.sent += len(data)
                self.stream.feed(data)

    @property
    def text(self):
        return "\n".join(self.screen.display)

    def see(self, *wanted, timeout=8):
        """Wait until all of @wanted are on the screen."""
        end = time.monotonic() + timeout
        while not all(w in self.text for w in wanted):
            assert time.monotonic() < end, f"no {wanted} in\n{self.text}"
            self.pump(0.02)
        return self.text

    def type(self, *keys):
        for k in keys:
            os.write(self.fd, k.encode())
            # Esc and the start of an arrow key are told apart by time.
            self.pump(0.12 if k == ESC else 0.03)

    def scan(self, code, end="\r\n"):
        os.write(self.scanner, (code + end).encode())

    def line(self, text):
        return next(row for row in self.screen.display if text in row)

    def login(self, number, pin):
        self.see("LOG IN")
        self.type(str(number), ENTER, pin, ENTER)

    def set_clock(self, when="2026-12-26 10:30"):
        self.see("DATE AND TIME")
        self.type(DEL, when, ENTER)
        self.see("MAIN MENU", when)


def run(request, tmp_path, option):
    exe = request.config.getoption(option)
    if exe is None:
        pytest.skip(f"no {option}")
    p = Pos(exe, tmp_path / "flash.bin")
    yield p
    p.stop()


@pytest.fixture
def pos(request, tmp_path):
    yield from run(request, tmp_path, "--exe")


@pytest.fixture
def small(request, tmp_path):
    yield from run(request, tmp_path, "--exe-small")


def fill(pos):
    """Demonstration data; the admin (PIN 9876) is logged in."""
    pos.login(1, "1234")
    pos.see("CHANGE MY PIN", "Please choose a PIN of your own")
    pos.type("9876", ENTER, "9876", ENTER)
    pos.set_clock()
    pos.type("2")
    pos.see("No products.")
    pos.type("L")
    pos.see("13 products added.", "Chleb żytni", "Ser żółty")
    pos.type(ESC)
    pos.see("MAIN MENU")
    return pos


@pytest.fixture
def shop(pos):
    return fill(pos)


@pytest.fixture
def small_shop(small):
    return fill(small)


def test_first_start(pos):
    pos.login(1, "1111")
    pos.see("Wrong operator or PIN.")
    pos.type("1234", ENTER)
    pos.see("CHANGE MY PIN")
    pos.type("1234", ENTER, "1234", ENTER)
    pos.see("That is the PIN you have now.")
    pos.type(ESC)
    pos.login(1, "1234")
    pos.see("CHANGE MY PIN")          # no way around it
    pos.type("9876", ENTER, "9875", ENTER)
    pos.see("The two PINs differ.")
    pos.type(DEL, "9876", ENTER)
    pos.see("DATE AND TIME", "Please set it")
    pos.type(DEL, "2026-02-30 10:30", ENTER)
    pos.see("Not a date and time.")
    pos.set_clock()
    pos.restart()
    pos.login(1, "1234")
    pos.see("Wrong operator or PIN.")
    pos.type("9876", ENTER)
    pos.set_clock("2026-12-26 11:00")


def test_sale(shop):
    p = shop
    p.type("1")
    p.see("Scan or type the first item.")
    p.type("3*1", ENTER)
    p.see("Woda mineralna", "7.47")
    p.scan("2000000000107")
    p.see("Chleb żytni", "13.46")
    p.type("2*")
    p.scan("2000000000107")           # a quantity typed before a scan
    p.see("25.44")
    p.type("2000000000022", ENTER)    # a scanner that types
    p.see("Kawa mielona", "44.43")
    p.type("21", ENTER)
    p.see("Ser żółty", "Weight in kg:")
    p.type("0,255", ENTER)
    p.see("54.63")
    p.type("99", ENTER)
    p.see("No product 99.")
    p.scan("2000000000108")
    p.see("wrong check digit")
    p.type("1.5*1", ENTER)
    p.see("is sold by the piece")
    p.type("-", DEL, "3", ENTER)
    p.see("VOIDED", "35.64")

    p.type(ENTER)
    p.see("PAYMENT", "1  Cash")
    p.type("1")
    p.see("Amount given")
    p.type("20", ENTER)
    p.see("less than the total")
    p.type(ENTER, "1", "50", ENTER)
    p.see("Receipt 1", "CHANGE", "14.36")
    p.type("p")
    p.see("BALTA POS", "Receipt 1", "2026-12-26 10:3", "VOIDED", "A 23%",
          "C 5%")
    p.type(F_END)
    p.see("PLN 35.64", "not a fiscal receipt")
    p.type(ESC)
    p.see("SALE - PAID")
    p.scan("2000000000015")           # straight into the next receipt
    p.see("Woda mineralna", "2.49")
    p.type(ENTER, "2")
    p.see("Receipt 2", "0.00")
    p.type(ENTER, "/")
    p.see("SEARCH")
    p.type("mas", ENTER)
    p.see("Masło 200 g", "1 of 1")
    p.type(ENTER)
    p.see("SALE", "7.99")
    p.type(ESC)
    p.see("Cancel the whole receipt?")
    p.type("y")
    p.see("Receipt 3 cancelled.")

    p.type(ESC, "3")
    p.see("REPORTS", "2  X report (sales so far, VAT)",
          "3  Z report (close the period)")
    p.type("2")
    p.see("X REPORT", "1 - 3", "Value of cancelled receipts", "7.99")
    p.type(F_END)
    p.see("SALES PLN                          38.13")
    p.type(ESC, "3")
    p.see("Make a Z report")
    p.type("y")
    p.see("Z REPORT 1")
    p.type(ESC, "3", "y")
    p.see("no receipts since the last Z report")
    p.type("4")
    p.see("WHICH PERIOD")
    p.type("1", ENTER)
    p.see("SALES BY PRODUCT", "Z report 1", "0001 Woda", "9.96")
    p.type(ESC, "5", "1", ENTER)
    p.see("SALES BY OPERATOR", "01 Admin", "2 paid, 1 cancelled", "38.13")
    p.type(ESC, "7", "1", ENTER)
    p.see("RECEIPTS", "cancelled", "card", "cash")
    p.type(DOWN, DOWN, ENTER)
    p.see("RECEIPT (COPY)", "Receipt 1")

    p.restart()
    p.login(1, "9876")
    p.set_clock("2026-12-27 08:00")
    p.type("3", "6")
    p.see("Z REPORTS", "2026-12-26 10:3", "38.13")


def test_products(shop):
    p = shop
    p.type("2", "a")
    p.see("NEW PRODUCT")
    assert "7" in p.line("PLU")       # the first free one
    p.type(DOWN, "Żurek śląski", ENTER)
    p.scan("4006381333931")
    p.see("4006381333931")
    p.type(DOWN, "12.999")
    p.type(DOWN, DOWN, RIGHT)
    p.see("B  8%")
    p.type(DOWN, ENTER)
    p.see("Not a price.")
    p.type("\x7f", DOWN, DOWN, DOWN, ENTER)
    p.see("Saved: 7 Żurek śląski")
    assert re.search(r"7  Żurek śląski +4006381333931 +12.99 +B 8%", p.text)

    p.type("a", DOWN, "Twin", ENTER, "4006381333931", ENTER, "1", ENTER, ENTER,
           ENTER, ENTER)
    p.see("Product 7 has this barcode.")
    p.type(ESC, UP, UP, UP, UP, UP, UP, UP)
    p.scan("4006381333931")           # finds it in the list
    p.see(" 7 of 14")
    p.scan("73513537")
    p.see("73513537 is new. Add a product?")
    p.type("y")
    p.see("NEW PRODUCT", "73513537")
    p.type(ESC, "/", "zurek", ENTER)  # ASCII does not find it
    p.see("Nothing found.")
    p.type(ESC, "/", "urek", ENTER)
    p.see("1 of 1")
    p.type("d")
    p.see("Delete 7 Żurek śląski?")
    p.type("y")
    p.see("Deleted: 7")
    p.type(ESC, ESC)

    p.type("1")
    p.see("Scan or type")
    p.scan("4006381333931")
    p.see("No product 4006381333931.")


def test_vat_rates(shop):
    p = shop
    p.type("4")
    p.see("VAT RATES", "standard", "super-reduced", "zero-rated", "exempt",
          "not in use")
    p.type(ENTER)
    p.see("VAT RATE A", "23.00")
    p.type(LEFT, DOWN, DOWN, DOWN, ENTER)
    p.see("a product still uses this rate")
    p.type(ESC, DOWN, DOWN, DOWN, DOWN, DOWN, ENTER)
    p.see("VAT RATE F")
    p.type(RIGHT, DOWN, LEFT, LEFT, DOWN, DEL, "13", DOWN, "Press", ENTER)
    p.see("Rate F saved.")
    assert re.search(r"F +13% +reduced +Press", p.text), p.text


def test_operators_and_roles(shop):
    p = shop
    p.type("5")
    p.see("OPERATORS", "Kierownik", "manager", "Kasjer", "must change PIN")
    p.type("d")
    p.see("You are logged in as this operator.")
    p.type(ENTER)
    p.see("EDIT OPERATOR")
    p.type(DOWN, LEFT, DOWN, DOWN, ENTER)
    p.see("at least one active admin must remain")
    p.type(ESC, "a")
    p.see("NEW OPERATOR")
    p.type("7", ENTER, "Ola", ENTER, ENTER, ENTER, "555", ENTER)
    p.see("A PIN has 4 to 8 digits.")
    p.type("5", ENTER)
    p.see("Saved: 7 Ola")
    p.type(ESC, ESC)

    p.login(7, "5555")
    p.type("7777", ENTER, "7777", ENTER)
    p.see("MAIN MENU", "1  Sale", "2  Reports", "3  Change my PIN")
    assert "Operators" not in p.text and "Products" not in p.text
    p.type("1", "1", ENTER, ENTER, "2")
    p.see("SALE - PAID")
    p.type(ENTER, ESC, "2")
    p.see("REPORTS", "1  My sales")
    assert "Z report" not in p.text
    p.type("1")
    p.see("MY SALES", "Operator 7")
    p.type(ESC, ESC, ESC)

    # Three wrong PINs lock, and a power cycle does not unlock.
    p.login(7, "1111")
    for _ in range(2):
        p.see("Wrong operator or PIN.")
        p.type(DEL, "1111", ENTER)
        p.pump(0.3)
    p.type("7777", ENTER)
    p.see("Too many wrong PINs.")
    p.restart()
    p.login(7, "7777")
    p.see("Too many wrong PINs.")


def test_power_cut_in_a_sale(shop):
    p = shop
    p.type("1", "1", ENTER, ENTER, "2")
    p.see("Receipt 1")
    p.type(ENTER, "1", ENTER)
    p.see("2.49")
    p.restart()                        # the open receipt is lost, no other
    p.login(1, "9876")
    p.set_clock("2026-12-26 12:00")
    p.type("1", "1", ENTER, ENTER, "2")
    p.see("Receipt 2")


def test_shell(shop):
    p = shop
    p.type("6", "5")
    p.see("POS shell.", "pos:~$")
    p.type("pos status\r")
    p.see("products          13")
    p.type("pos add 77 'Guma do żucia' 1.50 a 4006381333931\r")
    p.type("pos products\r")
    p.see("4006381333931", "Guma")
    p.type("pos z 1\r")
    p.see("not found")
    p.type("pos audit\r")
    p.see("clock set", "saved PLU 77")
    p.type("pos ui\r")
    p.see("LOG IN")


def test_redraw_and_economy(shop):
    p = shop
    p.type("1")
    p.see("Scan or type")
    p.screen.reset()                   # a terminal connected just now
    p.type("\x0c")
    p.see("SALE", "Scan or type", "TOTAL")
    before = p.sent
    p.type("7")
    assert p.sent - before < 200, "a key sends the changes, not the screen"


def test_period_full(small_shop):
    p = small_shop
    p.type("1")
    for n in (1, 2, 3):
        p.see("Scan or type")
        p.type("1", ENTER, ENTER, "2")
        p.see(f"Receipt {n}")
        p.type(ENTER)
    p.type("1", ENTER)
    p.see("No sale now: the period is full, make a Z report first.")
    p.type(ESC, "3", "3", "y")
    p.see("Period 1 is closed.")
    p.type(ESC, ESC, "1", "1", ENTER, ENTER, "2")
    p.see("Receipt 4")


def test_logout_and_lock(small_shop):
    p = small_shop
    p.type("2", "a", DOWN, "half a prod")
    p.see("LOG IN", "Logged out after 10 s", timeout=15)
    p.login(1, "9876")
    p.see("MAIN MENU")

    p.type("1", "1", ENTER, ENTER)
    p.see("PAYMENT")
    p.see("LOCKED - RECEIPT NOT FINISHED", timeout=15)
    p.type(ESC, "1111", ENTER)
    p.see("Wrong operator or PIN.")
    p.type("9876", ENTER)
    p.see("PAYMENT", "2.49")           # just where it was
    p.type("2")
    p.see("Receipt 1")
