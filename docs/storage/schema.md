# Database schema

What the POS stores, field by field. The code is in `app/src/posdb/`:
`posdb_cbor.c` encodes and decodes every record, `posdb.c` decides where it
goes. How the tables lie in flash is on the [next page](containers.md).

## Conventions

- **A record is a CBOR array with a fixed order of fields.** There are no field
  names: position is meaning. The encoding is canonical (definite lengths,
  shortest integers), written with zcbor.
- **Money** is in cents, **rates** in basis points (2300 = 23.00 %),
  **quantities** in thousandths (1000 = one piece or 1 kg).
- **Time** is seconds since 1970, in local time.
- **Text** is well-formed UTF-8 without control characters.
- **A VAT rate is named by its slot**, 0 to 6, shown as the letters A to G.
- **Every decoder checks every range** the rest of the program relies on. A
  record that fails a check is `-EIO`; nothing is "fixed up" silently.

A product, as stored:

```
88                    array of 8
   15                 21            PLU
   6c 53 65 72 20 c5 bc c3 b3 c5 82 74 79
                      "Ser żółty"   name: 12 bytes of UTF-8
   60                 ""            barcode: none
   19 0f 9f           3999          price: 39.99
   02                 2             VAT slot C
   01                 1             sold by kg
   f5                 true          active
   1a 6b 33 8b a8     1798540200    changed: 2026-12-29 10:30
```

27 bytes. The receipt of the demonstration on the front page, with three
lines, is 144 bytes; the largest receipt possible, with 40 lines, is 2611.

## Tables at a glance

| Id | Table | Container | Key | Record | Class |
|---|---|---|---|---|---|
| 1 | `products` | <span class="pos-kind pos-kind-seq">seq</span> | PLU | [product](#product) | required |
| 2 | `operators` | <span class="pos-kind pos-kind-seq">seq</span> | operator number | [operator](#operator) | required |
| 3 | `zreports` | <span class="pos-kind pos-kind-seq">seq</span> | Z number − 1 | [Z report](#z-report) | required |
| 4 | `barcodes` | <span class="pos-kind pos-kind-kvhash">kvhash</span> | barcode | [PLU](#barcode-index) | derived |
| 5 | `audit` | <span class="pos-kind pos-kind-logring">logring</span> | order of arrival | [event](#audit-event) | preserve |
| | journal of a period | <span class="pos-kind pos-kind-seq">seq</span> | receipt number − first receipt of the period | [receipt](#receipt) | |

The journals are not in the table directory: the superblock names the open
one, and each Z report names the one it closed.

## Superblock

One blob, found through `rootreg` under the key `('POSD', 0)`. An array of 13
fields:

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `version` | uint | Layout of the superblock: 1. A firmware that reads a higher number refuses the store. |
| 2 | `ready` | bool | False while a new store is being created |
| 3 | `barcodes_dirty` | bool | The barcode index is being rebuilt and must not be trusted |
| 4 | `currency` | text, up to 3 | Printed on receipts, for example `PLN` |
| 5 | `header` | array of 3 texts, up to 38 each | Shop header lines of receipts and reports |
| 6 | `vat` | array of 7 [VAT rates](#vat-rate) | Slots A to G |
| 7 | `clock` | uint | Last known time: where the clock restarts after a reboot |
| 8 | `z_next` | uint, 1 or more | Number of the Z report that will close the open period |
| 9 | `first_receipt` | uint, 1 or more | Number of the first receipt of the open period |
| 10 | `journal` | uint 64, not 0 | Blob id of the open journal's root |
| 11 | `oldest_z` | uint, 1 to `z_next` | First period whose receipts are still stored |
| 12 | `closed_bytes` | uint | Size of the closed journals that are still stored |
| 13 | `tables` | array of up to 12 [table entries](#table-entry) | The directory of tables |

### VAT rate

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `active` | bool | Whether products may use the slot |
| 2 | `kind` | uint | 0 standard, 1 reduced, 2 super-reduced, 3 zero-rated, 4 exempt |
| 3 | `rate_bp` | uint, up to 10000 | The rate in basis points |
| 4 | `label` | text, up to 15 | Shown in the VAT screen |

### Table entry

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `id` | uint | Which table: 1 products, 2 operators, 3 zreports, 4 barcodes, 5 audit |
| 2 | `container` | uint | 1 `seq`, 2 `kvhash`, 3 `logring` |
| 3 | `class` | uint | 1 required, 2 preserve, 3 derived: see [below](#old-and-new-firmware) |
| 4 | `schema` | uint | Version of the records in the table: 1 |
| 5 | `root` | uint 64 | Blob id of the container's root |

## Product

Table `products`, at index PLU. Slot 0 is never used.

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `plu` | uint, 1 to 9999 | The product's number, and its index in the table |
| 2 | `name` | text, up to 32 bytes | |
| 3 | `barcode` | text, up to 20 | Normalized; empty for none |
| 4 | `price` | uint, up to 9 999 999 | Gross price in cents, for one piece or 1 kg |
| 5 | `vat` | uint, 0 to 6 | VAT slot |
| 6 | `unit` | uint | 0 piece, 1 kg |
| 7 | `active` | bool | For sale or not |
| 8 | `changed` | uint | Time of the last change |

## Operator

Table `operators`, at index operator number. Slot 0 is never used.

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `number` | uint, 1 to 99 | |
| 2 | `name` | text, up to 32 bytes | |
| 3 | `role` | uint | 0 cashier, 1 manager, 2 admin |
| 4 | `salt` | bytes, 16 | A new one with every PIN |
| 5 | `hash` | bytes, 32 | SHA-256 of salt and PIN |
| 6 | `failed` | uint, up to 255 | Wrong PINs since the last login; decides the lockout |
| 7 | `must_change_pin` | bool | Set when an admin gave the operator the PIN: it must be changed at the next login |
| 8 | `active` | bool | |

## Receipt

In the journal of its period, at index `number − first_receipt` of that
period. Paid and cancelled receipts are both stored.

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `before` | uint | Bytes the journal held before this receipt. The last receipt alone therefore tells the size of the journal at boot. |
| 2 | `number` | uint | Receipt number. Numbers run on across periods, without gaps. |
| 3 | `z_number` | uint | The period it belongs to |
| 4 | `time` | uint | |
| 5 | `operator` | uint, 1 to 99 | |
| 6 | `status` | uint | 0 paid, 1 cancelled |
| 7 | `payment` | uint | 0 none (cancelled), 1 cash, 2 card |
| 8 | `total` | uint | Gross total in cents |
| 9 | `tendered` | uint | Cash given |
| 10 | `change` | uint | Cash returned |
| 11 | `vat` | array of up to 7 [VAT rows](#vat-row) | One row per rate that the receipt uses |
| 12 | `lines` | array of up to 40 [lines](#receipt-line) | |

### Receipt line

A line holds its own copy of the product's name, price and rate. Changing or
deleting the product later does not change the receipt.

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `plu` | uint | |
| 2 | `name` | text, up to 32 bytes | As it was at the sale |
| 3 | `qty` | uint | Thousandths: 3000 is three pieces, 255 is 0.255 kg |
| 4 | `price` | uint | Unit price as it was at the sale |
| 5 | `total` | uint | Line total |
| 6 | `rate_bp` | uint, up to 10000 | The rate as it was at the sale |
| 7 | `vat` | uint, 0 to 6 | VAT slot |
| 8 | `vat_kind` | uint | As in a [VAT rate](#vat-rate) |
| 9 | `unit` | uint | 0 piece, 1 kg |
| 10 | `voided` | bool | The line was taken back before payment |

### VAT row

Totals of one rate, in a receipt or in a Z report. Net is not stored: it is
gross minus VAT.

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `slot` | uint, 0 to 6 | |
| 2 | `kind` | uint | As in a [VAT rate](#vat-rate) |
| 3 | `rate_bp` | uint, up to 10000 | |
| 4 | `gross` | uint 64 | |
| 5 | `vat` | uint 64, at most `gross` | |

## Z report

Table `zreports`, at index Z number − 1. The first 14 fields are the report
as printed. The last four are what `posdb` needs to find the receipts of the
period.

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `number` | uint | Z number, from 1 |
| 2 | `time` | uint | When the period was closed |
| 3 | `operator` | uint, 1 to 99 | Who closed it |
| 4 | `n_paid` | uint | Paid receipts |
| 5 | `n_cancelled` | uint | Cancelled receipts |
| 6 | `first_number` | uint | First receipt number of the period |
| 7 | `last_number` | uint | Last receipt number |
| 8 | `first_time` | uint | Time of the first receipt |
| 9 | `last_time` | uint | Time of the last receipt |
| 10 | `total` | uint 64 | Sales |
| 11 | `cash` | uint 64 | Of that, paid in cash |
| 12 | `card` | uint 64 | Of that, paid by card |
| 13 | `cancelled` | uint 64 | Value of the cancelled receipts |
| 14 | `vat` | array of up to 7 [VAT rows](#vat-row) | Totals per rate |
| 15 | `journal` | uint 64 | Blob id of the root of the period's journal |
| 16 | `first_receipt` | uint | Receipt number at index 0 of that journal |
| 17 | `n_receipts` | uint | Receipts in it |
| 18 | `bytes` | uint | Its size, counted against the receipt budget |

## Barcode index

Table `barcodes`: a map from a product's barcode to its PLU.

| | Type | Meaning |
|---|---|---|
| Key | 1 to 20 bytes | The barcode as text, normalized: a UPC-A code is stored as the EAN-13 it is equivalent to |
| Value | 2 bytes | The PLU, low byte first |

This is the one table that is not CBOR, and the one table that holds nothing
new: it can be rebuilt from `products` at any time (`pos reindex`). An entry
counts only if the product it leads to lists that barcode, so a stale entry
can never sell the wrong product.

## Audit event

Table `audit`, in order of arrival.

| # | Field | Type | Meaning |
|---|---|---|---|
| 1 | `time` | uint | |
| 2 | `operator` | uint, 0 to 99 | 0: nobody was logged in |
| 3 | `type` | uint | See below |
| 4 | `arg` | uint | Depends on the type |

| `type` | Event | `arg` |
|---|---|---|
| 0 | start | |
| 1 | login | |
| 2 | logout | |
| 3 | wrong PIN | |
| 4 | PIN changed | |
| 5 | Z report | its number |
| 6 | product saved | PLU |
| 7 | product deleted | PLU |
| 8 | VAT rate changed | slot |
| 9 | operator saved | number |
| 10 | operator deleted | number |
| 11 | clock set | |
| 12 | settings changed | |
| 13 | shell opened | |

## How records refer to each other

There are no foreign keys to keep in step, on purpose. A reference is a small
number that is also the index of the record it means:

| From | To | By |
|---|---|---|
| product `vat` | superblock `vat[slot]` | slot number |
| barcode index value | product | PLU = index in `products` |
| receipt `operator` | operator | number = index in `operators` |
| receipt `z_number` | Z report | Z number − 1 = index in `zreports` |
| Z report `journal` | the period's journal | blob id of a `seq` root |
| superblock `journal` | the open journal | blob id of a `seq` root |
| superblock `tables[].root` | a table | blob id of a container root |

What a receipt needs from a product or a rate is **copied** into the receipt
at the sale. A report over old receipts never has to look anything up, and
nothing done to products, operators or rates afterwards can change it.

## Old and new firmware

Three numbers let a firmware decide whether it may touch a store:

- **`version`** of the superblock. A higher number than the firmware knows:
  `posdb_open()` answers `-ENOTSUP` and leaves the flash as it was.
- **`schema`** of each table. Changing the fields of a record means raising
  the number. A known table with an unknown schema or container: `-ENOTSUP`.
- **`class`** of each table says what a firmware does with a table it does
  **not** know. This follows baltaDB's
  [application model](https://wmilek.github.io/baltadb/application_model.html):

  | Class | An older firmware that does not know the table |
  |---|---|
  | required | refuses to open the store |
  | preserve | leaves the table alone and works without it |
  | derived | destroys it: whoever wrote it can build it again |

All tables are judged before anything is written. A store that this firmware
must refuse stays exactly as it is, for the firmware that can read it.
