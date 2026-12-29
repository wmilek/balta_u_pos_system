# balta_u_pos_system

A small point-of-sale (POS) demonstrator for Zephyr. It stores all of its data
in [baltadb](https://github.com/wmilek/baltadb), a crash-safe storage stack. It
runs on the nRF5340-DK and on `native_sim`, and is operated through a full-screen
text interface in a serial terminal such as `picocom`.

This is a demonstration project. It is **not** a fiscal device and does not meet
Polish or any other national fiscal (cash register) requirements.

- **EU VAT:** seven rate slots (standard, reduced, super-reduced, zero-rated,
  exempt), gross prices, VAT computed per rate on each receipt
- **Products:** add, edit, delete and search; PLU and barcode; sold by the piece or
  by weight
- **Operators:** admin, manager and cashier, with PIN login and lockout
- **Reports:** X, Z, by product, by operator, and every stored receipt
- **Barcode scanners:** a USB scanner on the PC, or a serial one on a second UART
- **Power loss at any moment** loses no stored receipt. The tests simulate a
  cut between every two container writes of every storage operation.

How it works and why is in [`DESIGN.md`](DESIGN.md).

## Build

Set up a workspace once. You need
[Zephyr's tools](https://docs.zephyrproject.org/latest/develop/getting_started/):
`west` and the Zephyr SDK, and for `native_sim` 32-bit host libraries (`gcc-multilib`
on Debian and Ubuntu).

```sh
west init -m https://github.com/wmilek/balta_u_pos_system --mr claude/eloquent-bardeen-vengb3 pos-ws
cd pos-ws
west update
pip install -r zephyr/scripts/requirements-base.txt
```

### On the PC

```sh
west build -b native_sim -d build/sim balta_u_pos_system/app
build/sim/zephyr/zephyr.exe --flash=pos.bin
```

It prints two pseudo-terminals. Open the first one in another window; the second
is the barcode scanner.

```
uart connected to pseudotty: /dev/pts/3
uart_1 connected to pseudotty: /dev/pts/4
```

```sh
picocom /dev/pts/3
printf '2000000000107\r' > /dev/pts/4      # "scan" a loaf of bread
```

`pos.bin` is the flash. Delete it to start with an empty shop.

### On the nRF5340-DK

```sh
west build -b nrf5340dk/nrf5340/cpuapp -d build/dk balta_u_pos_system/app
west flash -d build/dk
picocom -b 115200 /dev/ttyACM1
```

The board has more than one serial port; if nothing appears, try `ttyACM0`. The
login screen is sent again every few seconds, and Ctrl-L redraws any screen. A
serial scanner connects to D0 (RX), at 9600 baud and 3.3 V logic levels.

The data is in the external flash, which `west flash` leaves alone.
`nrfjprog --qspieraseall` erases it.

## First steps

1. Log in as operator `1` with PIN `1234`, choose a new PIN, and set the date and
   time. The board has no clock that runs without power, so it asks at each start.
2. Open **Products** and press `L` to load some for a demonstration. This also adds
   operators 2 (manager, PIN `2222`) and 3 (cashier, PIN `3333`).
3. Open **Sale**. Type `3*1` and Enter for three of product 1, or scan a barcode, or
   press `/` to search. Enter on the empty line pays, `-` voids a line, and Esc
   cancels the receipt.
4. **Reports** has the X report, and the Z report that closes the period.

Leave `picocom` with Ctrl-A Ctrl-X. The box lines need a terminal that supports the
VT100 line-drawing characters in UTF-8 mode, as the usual Linux terminals do; in
PuTTY that is an option under *Translation*.

**Settings > Shell** opens the Zephyr shell. `pos` lists its commands, and `pos ui`
returns to the login.

## Limits

| | |
|---|---|
| Products | 9999 |
| Operators | 99 |
| Lines on a receipt | 40 |
| Receipts between two Z reports | 5000 |
| Z reports | 4000 |
| Stored receipts | 4 MiB. The oldest closed periods make room; their Z reports stay |

The last three, the currency, the VAT rates of a new shop, and the logout time are
options in `app/Kconfig` and `app/Kconfig.pos`.

## Test

```sh
west twister -T balta_u_pos_system -p native_sim -p nrf5340dk/nrf5340/cpuapp --integration

pip install pytest pyte
pytest balta_u_pos_system/tests/ui --exe build/sim/zephyr/zephyr.exe
```

`tests/ui/test_ui.py` says how to build the variant that two of the UI tests need.

## Contributing and license

Changes go through pull requests; see [`CONTRIBUTING.md`](CONTRIBUTING.md). To report
a vulnerability, see [`SECURITY.md`](SECURITY.md).

Licensed under the [Apache License 2.0](LICENSE).
