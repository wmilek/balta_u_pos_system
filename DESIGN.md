# POS on baltadb: design (revision 3)

This is a point-of-sale demonstrator for Zephyr, on the nRF5340-DK and on
`native_sim`. The user works in a serial terminal, and all data is stored in
[baltadb](https://github.com/wmilek/baltadb).

It is a demo. It is not a fiscal device, and meeting national fiscal rules is
explicitly out of scope.

## 1. What changed in revision 3

Revision 3 is based on baltadb's branch `claude/gallant-ramanujan-pg7vuj`
(commit `8d13ef6`), which implements the `seq` container. `seq` is a sparse array
of records addressed by number. It never drops a record on its own, and it lists
records in number order. Most POS data is numbered, so `seq` now holds most of it.

| Data | Revision 2 | Revision 3 |
|---|---|---|
| Receipts | One `logring` for all time, with guards against silent eviction | One `seq` per sales period (Z to Z). Nothing is ever evicted; old periods are removed only by the POS itself (§4.4). |
| Products | `kvhash`, sorted in RAM for display | `seq` indexed by PLU, already in PLU order |
| Operators | `kvhash` | `seq` indexed by operator number |
| Z reports | `kvhash` | `seq` indexed by Z number |
| Barcode index | `kvhash` | `kvhash`, unchanged: a barcode is an arbitrary key |
| Audit trail | `logring` | `logring`, unchanged: losing its oldest entries is acceptable |
| VAT rates | Superblock | Superblock, unchanged |

## 2. Components

| Component | Source | Role |
|---|---|---|
| baltadb | branch `claude/gallant-ramanujan-pg7vuj`, pinned to `8d13ef6` | Storage stack. Moves to `main` once the branch is merged. |
| Zephyr (main, as baltadb's manifest tracks it) | via baltadb `west.yml` | Kernel, shell, UART, flash, native_sim |
| `blob_db` (L1) | baltadb | Crash-safe blob store. DK: UBI volume on the on-board MX25R64 QSPI NOR (8 MiB). native_sim: flash simulator with the DK's geometry. |
| `rootreg` (L1½) | baltadb | One entry: key `('POSD', 0)` → superblock |
| `seq` (L2 sparse array) | baltadb branch | Receipts, products, operators, Z reports |
| `kvhash` (L2 map) | baltadb | Barcode index |
| `logring` (L2 log) | baltadb | Audit trail |
| zcbor (canonical encoding) | Zephyr module | Encoding of every record and of the superblock |
| PSA Crypto (SHA-256) | already required by baltadb's UBI backend | Salted PIN hashes |
| Zephyr shell with bypass | Zephyr | Carries the full-screen interface, and provides `pos` commands for scripting and tests |

Not used: `kvdb` (L3), because it would add a wrapper and a registry entry per
table and give nothing back. Also `kvtree` and `kvlist`, which are still
skeletons in baltadb.

## 3. Application structure

```
ui/        Screens (VT100, 80x24) and `pos` shell commands. Parsing and printing only.
  |
pos/       Business logic: cart, VAT, reports, login and roles, EAN validation.
  |        Makes no storage calls, so it can be unit-tested on its own.
posdb/     Domain storage API. The only code that touches blob_db, rootreg,
  |        seq, kvhash, logring or CBOR.
scanner/   Barcode input, which posts events to the UI.
```

The layering follows `app_cbor_persondb` in baltadb, so a change of container
stays inside `posdb/`.

### Threads

```
shell thread  --(bypass: raw bytes)--+
                                     +--> k_msgq --> UI thread: owns posdb
scanner UART  --(complete codes)-----+
```

- baltadb's containers share one pair of working buffers and leave locking to the
  caller, so only the UI thread ever calls them. `pos` shell commands that touch data are
  also sent to the UI thread.
- The receipt being sold and its encoding buffer (up to 4096 bytes) are static,
  not on the UI thread's stack. The stack size will be set from measured usage.

## 4. Storage

### 4.1 Layout

```
rootreg['POSD', 0] --> superblock (one CBOR blob)
    schema version, creation time
    shop header lines, currency
    vat[A..G]         letter, kind, rate in basis points, label, active
    period            Z number, first receipt number, root of the open journal
    oldest_journal    first Z number whose receipts are still stored
    clock             last known wall-clock time
    tables[]          id, container type, root, class, record schema version
      |
      +-- products    seq      [PLU]              required
      +-- operators   seq      [operator number]  required
      +-- zreports    seq      [Z number - 1]     required
      +-- barcodes    kvhash   EAN --> PLU        derived
      +-- audit       logring  events             preserve

open journal          seq      [receipt number - first receipt number]
closed journals       seq      one per closed period, root kept in its Z report
```

The superblock is the only blob registered in rootreg, and everything is
reachable from it. The class column follows baltadb's application model: a
firmware that does not know a table refuses to start if the table is `required`,
leaves it alone if it is `preserve`, and drops it if it is `derived`. The barcode
index is `derived` because it can be rebuilt from the products.

### 4.2 Geometry

`CONFIG_BLOB_DB_MAX_PAYLOAD_LEN=4096`, on 64 KB erase blocks. At that payload a
`seq` root holds up to 509 slots directly, or up to 130 050 through second-level
arrays of 255 slots. The capacity is fixed when a `seq` is created:

| `seq` | Capacity | Levels | When it is full |
|---|---|---|---|
| products | 10 000 (PLU 1 to 9999) | 2 | Never: the PLU range is the limit |
| operators | 100 (numbers 1 to 99) | 1 | Never: the number range is the limit |
| zreports | 4 000 | 2 | After about 11 years at one Z per day |
| one journal | 5 000 receipts | 2 | `-EFBIG`; the POS asks for a Z report |

The barcode map is declared for 10 000 entries. A product has at most one
barcode, so the map cannot outgrow its declaration.

### 4.3 Records

| Record | Fields |
|---|---|
| product | PLU, name (up to 32 bytes of UTF-8), EAN (up to 14 digits, optional), gross price in cents, VAT letter, unit (piece or kg), active, last change |
| operator | number, name, role, PIN salt, PIN hash, failed attempts, must-change-PIN, active |
| receipt | number, time, operator, status (paid or cancelled), Z number, lines, VAT summary, total, payment (cash or card, tendered, change) |
| receipt line | PLU, name, quantity (thousandths), unit price, VAT letter and rate, line total, voided |
| VAT summary row | letter, kind, rate, gross, net, VAT |
| Z report | number, time, operator, first and last receipt number, journal root and size in bytes, receipt and cancellation counts, totals per VAT rate, totals per payment method |

- A receipt carries its own copies of names, prices and rates, so editing or
  deleting a product, or changing a rate, never changes past receipts or
  reports.
- A receipt holds up to 40 lines. Encoded as CBOR arrays without field names,
  the worst case is estimated at about 2.6 KB, which fits one 4096-byte payload.
  A unit test will encode the largest possible receipt to prove it.

### 4.4 Receipts: one journal per sales period

- **Sale:** one `append` to the open journal, which is atomic. The receipt exists
  completely or not at all.
- **Receipt number:** `period.first_receipt + index`. There is no separate counter
  to keep in step, and numbers have no gaps.
- **X report:** walk the open journal from the start.
- **Reprint receipt n:** find the Z report whose range contains n, then read slot
  `n - first receipt` of its journal directly.

**Removing old receipts.** `seq` never drops anything, so the POS decides what
goes. `posdb` keeps a byte budget for all stored journals (default 4 MiB of the
8 MiB flash):

1. When the budget is exceeded, the oldest *closed* journal is removed. Its Z
   report, with all totals, stays.
2. If only the open journal is left and it reaches the budget, sales stop and the
   POS asks for a Z report.
3. A journal is shortened a few receipts at a time with `truncate` while the POS
   is idle, then destroyed, because releasing thousands of receipts in one call
   would freeze the screen. `oldest_journal` moves on only after that.

The budget is checked before the flash is full on purpose: deleting also needs
free space.

### 4.5 Write order

`seq` makes each of its own operations atomic. baltadb still has no transaction
across several containers, so each multi-step operation has an order in which
every crash point is safe:

| Operation | Order | A crash in between leaves |
|---|---|---|
| Sale, cancelled receipt | one append | Nothing half-done |
| Z closing | 1. Z report into slot `Z - 1`. 2. Superblock: next Z number, next first receipt number, and a newly reserved journal id. 3. Create the journal at that id. | After 1: at boot the slot is occupied, so step 2 is completed. After 2: at boot the journal does not exist yet, so it is created. |
| Add product | product, then barcode index | Barcode not found yet; the PLU works, and saving the product again repairs it |
| Change barcode | remove old index entry, write product, add new entry | Barcode not found; never the wrong product |
| Delete product | remove index entry, then product | Same |
| Remove old journal | shorten, destroy, then superblock | Removal continues at the next idle moment |

- Boot repairs run before anyone can log in. If step 2 of a Z closing fails while
  running, sales stay blocked until it succeeds, so no receipt can be added to a
  period that already has its Z report.
- Step 3 relies on a reserved id never being issued twice, even across a power
  cut. That is part of the `blob_db_alloc_id()` contract.
- A scanned code is accepted only if the product it leads to actually lists that
  code. Two products cannot share a barcode.

### 4.6 Cost

Container flash writes, from the cost tables in baltadb's `seq` design. None of
this has been measured on the DK yet.

| Operation | Writes |
|---|---|
| Sale | 3: slot array, receipt, journal root. One more for every 255th receipt. |
| Change a product, same barcode | 1 |
| Look up a PLU | 0 (3 reads) |

`logring` would need one write per sale. The two extra writes pay for direct
access by receipt number and for never losing a receipt.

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

State of the branch this design uses. K, B and V codes refer to
`app_cbor_persondb/FINDINGS.md` in baltadb.

Closed for this POS since revision 2:

| Gap | Closed by |
|---|---|
| No container for records that must be kept and read by number | `seq` |
| `logring` cannot refuse instead of evicting | Receipts no longer use it. A full `seq` answers `-EFBIG`. |
| No sorted listing, for lists in number order | `seq.next` walks in index order |
| Product storage cannot grow (K3), can overflow one bucket (K2), and rewrites a whole bucket per change (K4) | Products are in a `seq`. The barcode map is small and bounded. |

Still open:

| Gap | Effect on the POS | Workaround |
|---|---|---|
| No transaction across containers (the intent helper is a skeleton) | Product and barcode index, or Z report and superblock, cannot be written together | Write order plus repair at boot (§4.5) |
| `kvtree` is a skeleton | No list sorted by name, no search by name prefix | Walk all products and filter |
| No secondary indexes | Lookup by barcode | `posdb` maintains the barcode map |
| No fill-level query in the public API (B3, V3). `blob_db_inspect.h` has one per bucket, but it is meant for diagnostics only. | No exact "storage nearly full" warning | Byte budget (§4.4) |
| `seq` releases a large array in one long call | Removing an old journal would freeze the screen | Shorten it in small steps (§4.4) |
| Blobs can leak if power fails while the store is first created (B8) | A little lost space, once | Accepted |

**Risk:** `seq` is not merged to `main`. Its on-flash format (v2) could still
change, and a store written before such a change would have to be erased. For a
demo that is acceptable, and pinning the commit keeps it under control.

## 10. Repository and tests

```
west.yml            imports baltadb at the pinned commit, which brings Zephyr and
                    the other modules
app/                application, with board files for native_sim and the DK
  src/ui, src/pos, src/posdb, src/scanner
tests/pos_core      VAT rounding, cart, check digits, roles
tests/posdb         records, reopening, Z closing, removal of old journals, and
                    power cuts between any two writes of every operation in §4.5
.github/workflows   twister on native_sim, cross-build for the DK
```

On this branch baltadb's power-cut test hook is one counter shared by all
containers, so a test can cut an operation that spans several of them. Superblock
writes do not go through it, so `posdb` needs a matching hook of its own.

## 11. Open decisions

Each has a default, so work can start without an answer.

| Decision | Default |
|---|---|
| Receipts kept after a Z report | As many periods as fit in 4 MiB; Z reports are kept |
| Receipts per period | 5 000 at most |
| Currency and first-boot VAT rates | PLN, Polish rates |
| Roles | admin, manager, cashier |
| Serial scanner | Included, off unless the `pos-scanner` alias exists |
| Interface language | English |
