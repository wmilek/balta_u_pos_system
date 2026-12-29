# Architecture

About 6400 lines of C in four parts, each of which knows only the one below
it.

```
ui/        Screens (VT100, 80x24) and `pos` shell commands. Parsing and printing only.
  |
pos/       Business logic: cart, VAT, reports, login and roles, EAN validation.
  |        Makes no storage calls, so it can be unit-tested on its own.
posdb/     Domain storage API. The only code that touches blob_db, rootreg,
  |        seq, kvhash, logring or CBOR.
scanner/   Barcode input, which posts events to the UI.
```

| Part | Files | Role |
|---|---|---|
| `app/src/ui/` | `ui.c`, `term.c`, `widgets.c`, `scr_*.c`, `shell_cmds.c`, `demo.c` | The event loop, the terminal, one file per group of screens, the `pos` shell commands |
| `app/src/pos/` | `pos_cart.c`, `pos_vat.c`, `pos_report.c`, `pos_auth.c`, `pos_barcode.c`, `pos_print.c`, `pos_text.c` | What a receipt is, how VAT is worked out, what a role may do. No I/O. |
| `app/src/posdb/` | `posdb.c`, `posdb_cbor.c` | Tables, records, write orders, repair at boot |
| `app/src/scanner/` | `scanner.c` | Lines from the second UART |

`pos_types.h` is the domain model that all of them share: `struct
pos_product`, `struct pos_receipt` and so on, with money in cents, rates in
basis points and quantities in thousandths.

## The rule that keeps it simple

**Only `posdb/` knows how anything is stored.** Its header, `posdb.h`, speaks
of products, receipts and Z reports, and of nothing else: no blob, no
container, no CBOR. A change of container, as when receipts moved from one
`logring` to a `seq` per period, stays inside two files.

**`pos/` makes no storage calls and no I/O.** It computes on structs. That is
why VAT rounding, the cart, check digits, roles and the printing of receipts
are unit tests that run in a moment.

## One thread owns the store

```
shell thread  --(bypass: raw bytes)--+
                                     +--> k_msgq --> UI thread: owns posdb
scanner UART  --(complete codes)-----+
```

baltaDB's containers share one pair of working buffers and leave locking to
the caller. The POS does not lock: it gives every storage call to one thread.

- `main()` is the UI thread. It waits on a message queue for three kinds of
  event: a byte from the terminal, a complete barcode from the scanner, or a
  `pos` shell command to run.
- The Zephyr shell owns the console UART. While the screens are shown, the
  shell is in bypass mode and its thread only forwards received bytes.
- `pos` shell commands that touch data are not run by the shell thread. They
  are sent to the UI thread and the shell waits for the result.
- When no event is waiting, the UI thread does background work in small
  steps: removing the receipts of old periods (`posdb_idle()`).

With a thread of its own, a screen is an ordinary function that draws, waits
for a key and acts. There is no state machine to maintain.

## The terminal

`ui/term.c` keeps the 80×24 screen in RAM twice: what should be shown and what
the terminal has. A screen function draws into the first; `term_flush()` sends
only the cells that differ, so a keystroke costs a few bytes on the wire and
not a screenful. Box lines use the VT100 line-drawing character set.

## A sale, end to end

1. The cashier types `3*1` and Enter. The shell thread forwards the bytes; the
   UI thread, in `scr_sale.c`, parses the line.
2. `posdb_product_get(1)` reads the product: three blob reads, no write.
3. `pos_cart_add()` puts a line on the receipt in RAM and works out the totals
   and the VAT table again.
4. A scanned code arrives from the UART interrupt as one event.
   `posdb_product_by_barcode()` asks the barcode index for the PLU, reads the
   product, and checks that the product really lists that code.
5. Enter, cash, amount. `posdb_receipt_add()` encodes the receipt as CBOR and
   appends it to the journal of the open period: three blob writes, atomic.
6. The receipt is drawn on the screen from the same struct.

The storage side of each step is on
[Tables on baltaDB's containers](storage/containers.md).

## Dependencies

| Component | Source | Role |
|---|---|---|
| [Zephyr](https://www.zephyrproject.org/) | via baltaDB's manifest | Kernel, shell, UART and flash drivers, `native_sim` |
| [baltaDB](https://wmilek.github.io/baltadb) | pinned in `west.yml` | `blob_db`, `rootreg`, `seq`, `kvhash`, `logring` |
| [zephyr-ubi](https://github.com/kamil-kielbasa/zephyr-ubi) | via baltaDB's manifest | The UBI volume under `blob_db` |
| zcbor | Zephyr module | Canonical CBOR for every record |
| PSA Crypto | Zephyr module | SHA-256 for PIN hashes |
