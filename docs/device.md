# The device

Balta µPOS is firmware. It is built for one board, the
[nRF5340 DK](https://www.nordicsemi.com/Products/Development-hardware/nRF5340-DK),
and everything it does happens on that board's microcontroller.

<figure class="pos-figure">
<img src="_static/diagrams/device.svg" width="960" height="430"
     alt="A serial terminal and a barcode scanner connect by UART to an
          nRF5340 microcontroller that runs Zephyr and the firmware layers
          ui, pos, posdb and baltaDB. baltaDB stores everything in an 8 MiB
          QSPI NOR flash chip.">
</figure>

## Hardware

| Part | What it is | What the POS uses it for |
|---|---|---|
| nRF5340, application core | Arm Cortex-M33 microcontroller, 1 MB of flash for code | Runs all of the firmware |
| MX25R64 | 8 MiB NOR flash chip on the board, on QSPI, 64 KB erase blocks | All data: the whole chip is baltaDB's store |
| UART0 | The DK's USB serial port, 115200 baud | The interface: a terminal program on a PC |
| UART1 | Arduino header D0 (P1.00, RX) and D1 (P1.01, TX), 9600 baud, 3.3 V | A serial barcode scanner, optional |

The board has no display, no keyboard and no clock that runs without power.
The screen and the keys are those of the terminal program at the other end of
UART0. The time is asked for at login, and the last known time is stored, so
after a restart the clock at least never runs backwards.

The second core of the nRF5340, the network core, is not used. The board file
`app/boards/nrf5340dk_nrf5340_cpuapp.overlay` takes back two pins that the DK
normally hands to that core, because they are UART1's, and makes the whole
MX25R64 one partition.

## Memory

Measured on this revision, built for `nrf5340dk/nrf5340/cpuapp` with the
default configuration and Zephyr SDK 1.0.1. The linker reports:

| Region | Used | Of |
|---|---|---|
| Flash (code and constants) | 178 028 bytes | 1 MB: 17 % |
| RAM | 188 572 bytes | 448 KB: 41 % |

### Where the flash goes

From `west build -t rom_report`:

| Component | Bytes | |
|---|---|---|
| Zephyr: kernel, shell, drivers, logging | 56 600 | 32 % |
| The POS application | 34 200 | 19 % |
| &nbsp;&nbsp;`ui/` screens and shell commands | 18 600 | |
| &nbsp;&nbsp;`posdb/` tables and CBOR records | 10 100 | |
| &nbsp;&nbsp;`pos/` business logic | 5 200 | |
| baltaDB: `blob_db`, `rootreg`, three containers | 23 900 | 13 % |
| [zephyr-ubi](https://github.com/kamil-kielbasa/zephyr-ubi), the flash translation under baltaDB | 23 800 | 13 % |
| C library, and text and constants the report ties to no file | 17 100 | 10 % |
| PSA Crypto: SHA-256 for the PIN hashes, AES-CMAC for UBI's metadata | 12 900 | 7 % |
| Nordic HAL | 6 100 | 3 % |
| zcbor | 1 800 | 1 % |

The whole database, from the erase-block handling up to the three container
types, is 47.7 KB of code. The application's own storage layer on top of it,
with five tables and six record types, is 10 KB.

### Where the RAM goes

From `west build -t ram_report`:

| Component | Bytes | What it is |
|---|---|---|
| baltaDB | 78 000 | One 64 KB erase block held in RAM by `blob_db`, and 12 KB of working buffers: one blob for `blob_db`, two shared by the containers |
| The POS application | 78 300 | See below |
| Zephyr | 26 400 | Thread stacks, shell, logging |
| PSA Crypto | 5 700 | |

The application's part is all static:

| Bytes | What |
|---|---|
| 23 200 | Three copies of the 80×24 screen in `ui/term.c`: what should be shown, what the terminal has, and one saved under a dialog. Only changed cells are sent. |
| 20 000 | Result list of the product search (one entry for each possible PLU) |
| 17 700 | Working totals of the reports, most of it for the report by product |
| 8 100 | `posdb`: one record being encoded (4096 bytes, the largest blob) and one decoded receipt |
| 9 300 | The receipt being sold, shell command buffers, the event queue, and smaller items |

The application's own code never calls `malloc`. The one user of Zephyr's
system heap is the UBI layer under baltaDB: 6 KB are set aside for it, taken
once when the store is mounted.

## Threads

```
shell thread  --(bypass: raw bytes)--+
                                     +--> k_msgq --> UI thread: owns posdb
scanner UART  --(complete codes)-----+
```

- **UI thread.** `main()`, with a stack of 8192 bytes. It draws the screens and
  makes every storage call. In a run through all screens on an emulated
  Cortex-M33 it used at most 2408 bytes of that stack.
- **Shell thread.** Zephyr's shell owns UART0. While a screen is shown, the
  shell is in bypass mode and passes every received byte to the UI thread
  through a message queue.
- **Scanner.** The UART1 interrupt collects characters up to CR or LF and posts
  the complete code to the same queue.

baltaDB's containers share their working buffers and leave locking to the
caller. Giving all storage calls to one thread is what keeps that safe; `pos`
shell commands that touch data are sent to the UI thread as well.

## The same firmware on a PC

Zephyr's `native_sim` board compiles the firmware into a Linux program. The
application code is the same. `app/boards/native_sim.overlay` gives the
simulated flash the DK's geometry: 8 MiB in 64 KB erase blocks, written in
units of 4 bytes. Both sizes are part of baltaDB's store format, so a store
behaves on the PC as it does on the board. The two UARTs become
pseudo-terminals.

That is what the tests and the recording on the [front page](index.md) run on.

## What it is not

- **Not a fiscal device.** It meets no country's cash-register rules.
- **Not hardened.** Someone who can read the flash can recover a short PIN by
  trying all of them. On the DK the PIN salts come from Zephyr's timer-based
  test generator, because the application core has no random source that
  Zephyr can use without the network core; a product would need a real one.
