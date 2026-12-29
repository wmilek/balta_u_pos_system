# Build and run

You need [Zephyr's tools](https://docs.zephyrproject.org/latest/develop/getting_started/):
`west` and the Zephyr SDK. For the PC build you also need 32-bit host
libraries (`gcc-multilib` on Debian and Ubuntu).

## Set up the workspace

Once:

```sh
west init -m https://github.com/wmilek/balta_u_pos_system pos-ws
cd pos-ws
west update
pip install -r zephyr/scripts/requirements-base.txt
```

`west.yml` imports [baltaDB](https://github.com/wmilek/baltadb) at a pinned
commit, and baltaDB's manifest brings Zephyr and the other modules.

## On the PC

No board needed. The firmware runs as a Linux program on a simulated copy of
the board's flash chip:

```sh
west build -b native_sim -d build/sim balta_u_pos_system/app
build/sim/zephyr/zephyr.exe --flash=pos.bin
```

It prints two pseudo-terminals. The first is the terminal, the second is the
barcode scanner:

```
uart connected to pseudotty: /dev/pts/3
uart_1 connected to pseudotty: /dev/pts/4
```

Open the first in another window, and "scan" by writing to the second:

```sh
picocom /dev/pts/3
```

```sh
printf '2000000000107\r' > /dev/pts/4
```

`pos.bin` is the flash chip. Delete it to start with an empty shop.

## On the nRF5340 DK

```sh
west build -b nrf5340dk/nrf5340/cpuapp -d build/dk balta_u_pos_system/app
west flash -d build/dk
picocom -b 115200 /dev/ttyACM1
```

- The board has more than one serial port. If nothing appears, try `ttyACM0`.
- The login screen is sent again every few seconds, and Ctrl-L redraws any
  screen.
- A serial scanner connects to D0 (RX) at 9600 baud, 3.3 V logic levels.
- The data is in the external flash chip, which `west flash` leaves alone.
  `nrfjprog --qspieraseall` erases it.

## First steps

1. Log in as operator `1` with PIN `1234`. Choose a new PIN, then set the date
   and time. The board has no clock that runs without power, so it asks at each
   start.
2. Open **Products** and press `L` to load some for a demonstration. This also
   adds operators 2 (manager, PIN `2222`) and 3 (cashier, PIN `3333`).
3. Open **Sale**. Type `3*1` and Enter for three of product 1, or scan a
   barcode, or press `/` to search by name. Enter on the empty line pays, `-`
   voids a line, and Esc cancels the receipt.
4. **Reports** has the X report, and the Z report that closes the period.

```{raw} html
:file: _screens/sale.html
```

Leave `picocom` with Ctrl-A Ctrl-X.

The box lines need a terminal that supports the VT100 line-drawing characters
in UTF-8 mode, as the usual Linux terminals do. In PuTTY that is an option
under *Translation*.

## The shell

**Settings › Shell** leaves the screens and opens the Zephyr shell on the same
serial line. `pos` lists the application's commands, and `pos ui` returns to
the login. The commands are meant for scripts and tests:

| Command | Does |
|---|---|
| `pos status` | What is stored |
| `pos products` | List all products |
| `pos add <plu> <name> <price> <VAT letter> [barcode]` | Add a product |
| `pos demo` | Add demonstration products and operators |
| `pos receipt <number>` | Show a receipt |
| `pos x` | X report of the open period |
| `pos z <number>` | Show a Z report made earlier |
| `pos by_product [Z number]` | Sales by product |
| `pos by_operator [Z number]` | Sales by operator |
| `pos audit` | Show the audit trail |
| `pos reindex` | Build the barcode index anew |
| `pos ui` | Back to the screens, at the login |

```{raw} html
:file: _screens/shell.html
```

## Build options

In `app/Kconfig.pos` and `app/Kconfig`:

| Option | Default | Meaning |
|---|---|---|
| `CONFIG_POS_CURRENCY` | `PLN` | Currency code printed on receipts |
| `CONFIG_POS_VAT_PRESET_PL` / `_DE` | Poland | VAT rates of a new store: 23 / 8 / 5 / 0 / exempt, or 19 / 7 / 0 / exempt |
| `CONFIG_POS_RECEIPTS_PER_PERIOD` | 5000 | Receipts between two Z reports |
| `CONFIG_POS_JOURNAL_BUDGET_KB` | 4096 | Flash budget for stored receipts |
| `CONFIG_POS_ZREPORTS_MAX` | 4000 | Z reports the store can hold |
| `CONFIG_POS_AUDIT_KB` | 64 | Size of the audit trail |
| `CONFIG_POS_AUTO_LOGOUT_S` | 300 | Idle time before logout |

The first two only set what a new store starts with: the rates can be edited
in the VAT screen.

## This documentation

```sh
pip install -r docs/requirements.txt
sphinx-build -W -b html docs docs/_build/html
```

The recording on the front page, the screens in the [tour](tour.md) and the
GIF in the README come from the real program. To make them again after a
screen changed (needs `pyte` and `Pillow`):

```sh
python docs/tools/record_demo.py build/sim/zephyr/zephyr.exe
```

```sh
python docs/tools/render_gif.py
```
