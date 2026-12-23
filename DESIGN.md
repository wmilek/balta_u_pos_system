# POS on baltadb: design (revision 2)

This is a point-of-sale demonstrator for Zephyr, on the nRF5340-DK and on
`native_sim`. The user works in a serial terminal, and all data is stored in
[baltadb](https://github.com/wmilek/baltadb).

It is a demo. It is not a fiscal device, and meeting national fiscal rules is
explicitly out of scope.

## 1. What changed in revision 2

| Topic | Revision 1 | Revision 2 |
|---|---|---|
| Container layer | L2 `kvhash` for everything | Still L2, used directly and not through L3 `kvdb`. Each table now uses the container that fits its data (§4). |
| Receipt journal | `kvhash` map, with a receipt counter in the superblock | `logring`: one write per sale, and the last receipt number is read from the newest entry. Guards stop it from ever dropping a receipt that no Z report covers (§4.3). |
| VAT rates | Their own map | Stored in the superblock (at most 7 rates), so a change is one atomic write |
| Audit trail | None | A small `logring` for logins, failed PINs, Z closings and product changes. Losing its oldest entries is acceptable, which is what `logring` is made for. |
| Missing baltadb features | Not listed | Listed with their workarounds (§9) |

## 2. Components

| Component | Source | Role |
|---|---|---|
| Zephyr (main, as baltadb's manifest pins it) | via baltadb `west.yml` | Kernel, shell, UART, flash, native_sim |
| `blob_db` (L1) | baltadb | Crash-safe blob store. DK: UBI volume on the on-board MX25R64 QSPI NOR (8 MiB). native_sim: flash simulator with the DK's geometry. |
| `rootreg` (L1½) | baltadb | One entry: key `('POSD', 0)` → superblock |
| `kvhash` (L2 map) | baltadb | Products, barcode index, operators, Z reports |
| `logring` (L2 log) | baltadb | Receipt journal, audit trail |
| zcbor (canonical encoding) | Zephyr module | Encoding of every record and of the superblock |
| PSA Crypto (SHA-256) | already required by baltadb's UBI backend | Salted PIN hashes |
| Zephyr shell with bypass | Zephyr | Carries the full-screen interface, and provides `pos` commands for scripting and tests |

Not used: `kvdb` (L3), because it would add a wrapper and a registry entry per
table and give nothing back. Also `seq`, `kvtree` and `kvlist`, which are still
skeletons in baltadb.

## 3. Application structure

```
ui/        Screens (VT100, 80x24) and `pos` shell commands. Parsing and printing only.
  |
pos/       Business logic: cart, VAT, reports, login and roles, EAN validation.
  |        Makes no storage calls, so it can be unit-tested on its own.
posdb/     Domain storage API. The only code that touches blob_db, rootreg,
  |        kvhash, logring or CBOR.
scanner/   Barcode input, which posts events to the UI.
```

The layering follows `app_cbor_persondb` in baltadb. A change of container, for
example to `seq` once it exists, should stay inside `posdb/`.

### Threads

```
shell thread  --(bypass: raw bytes)--+
                                     +--> k_msgq --> UI thread: owns posdb
scanner UART  --(complete codes)-----+
```

- baltadb is single-threaded, so only the UI thread ever calls it. `pos` shell
  commands that touch data are also sent to the UI thread.
- The UI thread needs a large stack, because `blob_db` builds each write in a
  stack frame of roughly `CONFIG_BLOB_DB_MAX_PAYLOAD_LEN`. The size will be set
  from measured stack usage.

## 4. Storage

### 4.1 Layout

```
rootreg['POSD', 0] --> superblock (one CBOR blob)
    schema version, creation time
    shop header lines, currency
    vat[A..G]         letter, kind, rate in basis points, label, active
    period            number of the next Z, journal cursor of its first receipt
    clock             last known wall-clock time
    tables[]          id, container type, root, class, record schema version
      |
      +-- products    kvhash    PLU --> product
      +-- barcodes    kvhash    EAN --> PLU (index)
      +-- operators   kvhash    operator number --> operator
      +-- zreports    kvhash    Z number --> closed period
      +-- journal     logring   receipts, oldest to newest
      +-- audit       logring   security and admin events
```

The superblock is the only blob registered in rootreg, and every table is
reachable from it. A firmware that finds a table class or schema version it does
not support refuses to start, following baltadb's application model guidance.

### 4.2 Records

| Record | Fields |
|---|---|
| product | PLU, name (up to 32 chars), EAN (up to 14 digits, optional), gross price in cents, VAT letter, unit (piece or kg), active, last change |
| operator | number, name, role, PIN salt, PIN hash, failed attempts, must-change-PIN, active |
| receipt | number, time, operator, status (paid or cancelled), Z number, lines, VAT summary, total, payment (cash or card, tendered, change) |
| receipt line | PLU, name, quantity (thousandths), unit price, VAT letter and rate, line total, voided |
| VAT summary row | letter, kind, rate, gross, net, VAT |
| Z report | number, time, operator, first and last receipt number, journal cursor of the first receipt, receipt and cancellation counts, totals per VAT rate, totals per payment method |

- A receipt carries its own copies of names, prices and rates, so editing or
  deleting a product, or changing a rate, never changes past receipts or
  reports.
- A receipt holds up to 40 lines, about 2 KB encoded. The maximum payload is
  4096 bytes.

### 4.3 The receipt journal

`logring` appends one blob per record and rewrites nothing. It is also a bounded
ring that silently drops its oldest entries once it passes a byte budget.
baltadb's docs describe it as a container for device logs, where that loss is
acceptable; the container meant for records that must be kept, `seq`, is not
implemented yet. For receipts, silent loss is acceptable only after a Z report
has covered them, so `posdb` enforces that:

1. The budget is set far larger than a busy day of sales.
2. `posdb` tracks how many bytes the open period (receipts since the last Z)
   uses. It rebuilds the figure at boot by walking the journal from the period's
   first receipt.
3. A sale is refused with "run a Z report" when the open period plus one
   maximum-size receipt would exceed 80 % of the budget.

With these rules, only receipts from closed periods can be dropped, and their
totals live on in the Z reports. If baltadb gains a "refuse instead of evict"
mode, or `seq`, rules 2 and 3 can go.

- **Receipt number:** the newest entry carries the last number, so a sale is one
  append and nothing else.
- **Reprint receipt n:** find the Z report whose range contains n, start from its
  cursor and read forward. If those receipts were already dropped, the POS says
  so.

### 4.4 Write order

`blob_db` commits one blob at a time and has no transaction across several, so
every multi-write operation has an order in which each crash point is safe:

| Operation | Order | A crash in between leaves |
|---|---|---|
| Sale, cancelled receipt | one journal append | Nothing half-done: the append is the commit |
| Z report | Z record, then superblock (next Z number, new period start) | On boot, a Z record newer than the superblock is found and the superblock is brought up to date |
| Add product | product, then barcode index | Barcode not found yet; the product still works by PLU |
| Change barcode | remove old index entry, write product, add new entry | Barcode not found; never the wrong product |
| Delete product | remove index entry, then product | Same |

As an extra check, a scanned code is accepted only if the product it leads to
actually lists that code.

## 5. EU VAT

- Up to 7 rate slots, A to G. Each has a letter, a kind, a rate, a label and an
  active flag.
- Kinds: standard, reduced, super-reduced, zero-rated, exempt. Zero-rated and
  exempt sales both carry no VAT but are reported separately.
- First-boot rates come from a build-time preset. The default is the Polish set:
  A 23 %, B 8 %, C 5 %, D 0 %, E exempt. All of them can be edited.
- Prices are gross (VAT included), as in retail.
- VAT is computed once per rate on the receipt total, not per line, so rounding
  errors do not add up over many lines:

  ```
  vat = round_half_up(gross * rate / (10000 + rate))     rate in basis points
  net = gross - vat
  ```

- All arithmetic uses integers: cents and basis points.
- A product refers to a letter, not a percentage, so a changed rate applies from
  the next sale.
- A rate cannot be removed while any product uses it.

## 6. Operators and login

| Role | May do |
|---|---|
| admin | Everything, including operators, VAT rates and settings |
| manager | Sales, products, all reports, Z closing |
| cashier | Sales, X report of their own sales |

- PIN of 4 to 8 digits, never shown, stored as a salted SHA-256 hash.
- After 3 wrong PINs the operator is locked out for a time that grows with each
  further failure. An admin can reset the PIN.
- The operator is logged out automatically after an idle time.
- First boot creates operator 1 "Admin" with PIN `1234`, which must be changed at
  first login.
- Someone who can read the flash can recover a short PIN by trying all
  combinations. That is accepted for a demo.

## 7. Barcode scanners

1. **USB keyboard-wedge scanner** on the PC that runs the terminal. It types the
   code followed by Enter, so it works in the sale screen with no setup.
2. **Serial scanner** on a second UART, enabled by the devicetree alias
   `pos-scanner`. On the DK that is `uart1`: Arduino header D0 (P1.00, RX) and D1
   (P1.01, TX). On native_sim it is a second pseudo-terminal. Line endings and
   any prefix or suffix are configurable.

EAN-13, EAN-8 and UPC-A codes are checked against their check digit. Any other
code is looked up as it is. A scan outside the sale screen fills the EAN field in
the product editor or jumps to the product in the product list.

## 8. Screens

The interface uses plain letter and control keys, because serial terminals do
not pass function keys reliably.

| Screen | Functions |
|---|---|
| Login | Operator number, masked PIN; sets date and time when they are not known |
| Main menu | Sale, Products, VAT, Operators, Reports, Settings, Logout, filtered by role |
| Sale | Lines and total. `3*code` for quantity, `/` for name search, `-` to void a line, Enter to pay (cash with change, or card), Esc to cancel the receipt, which is recorded |
| Products | Paged, searchable list; add, edit, delete |
| VAT rates, Operators | Edit (admin only) |
| Reports | X (since the last Z), Z (closes the period), by product, by operator, by VAT rate, receipt journal with reprint |
| Settings | Date and time, shop header |

A printed receipt is drawn on the screen. A receipt printer on a UART could be
added later behind the same function.

The DK has no battery-backed clock. The time is entered at login and the last
known value is kept in the superblock; native_sim can take it from the host.

Connecting:

- DK: `picocom -b 115200 /dev/ttyACM0` (the port number may differ)
- native_sim: start `zephyr.exe --flash=pos.bin`, then `picocom` on the
  `/dev/pts/N` it prints

## 9. baltadb gaps

Features this POS would use that baltadb does not have yet. K, B and V codes
refer to `app_cbor_persondb/FINDINGS.md` in baltadb.

| Gap | Effect on the POS | Workaround |
|---|---|---|
| `seq` is a skeleton | No container made for records that must be kept and read by number | `logring` with the guards in §4.3 |
| `logring` cannot refuse instead of evicting | Receipts without a Z report could be dropped | The 80 % rule in §4.3 |
| No multi-blob transaction (the intent helper is a skeleton) | Product and index, or Z report and superblock, cannot be written together | Write order plus repair at boot (§4.4) |
| `kvtree` is a skeleton | No sorted list or range query | Collect keys and sort in RAM |
| No secondary indexes | Lookup by barcode | `posdb` maintains the barcode map |
| A `kvhash` map cannot grow (K3), and one full bucket fails the write (K2) | Products eventually hit a limit | Declare a large population at creation; rebuild into a new map if needed |
| No fill-level query (B3, V3) | No accurate "storage nearly full" warning | Estimate from `logring` statistics |
| Every `kvhash` write rewrites a whole bucket (K4) | Bulk product import is slow on the DK | Accepted |
| Blobs can leak if power fails while a store is first created (B8) | A little lost space, once | Accepted |

## 10. Repository and tests

```
west.yml            imports baltadb, which brings Zephyr and the other modules
app/                application, with board files for native_sim and the DK
  src/ui, src/pos, src/posdb, src/scanner
tests/pos_core      VAT rounding, cart, check digits, roles
tests/posdb         records, reopening, crash points (kvhash power-cut hooks),
                    journal guard
.github/workflows   twister on native_sim, cross-build for the DK
```

## 11. Open decisions

Each has a default, so work can start without an answer.

| Decision | Default |
|---|---|
| Receipt journal container | `logring` with guards. `kvhash` never drops anything, but costs a bucket rewrite and a counter write per sale and has a fixed size. |
| Currency and first-boot VAT rates | PLN, Polish rates |
| Roles | admin, manager, cashier |
| Serial scanner | Included, off unless the `pos-scanner` alias exists |
| Interface language | English |
