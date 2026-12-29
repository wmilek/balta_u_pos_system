# Tables on baltaDB's containers

baltaDB's second layer, L2, is a set of **containers**: data structures whose
nodes are blobs. The POS builds every table from one of three of them. This
page shows, for each, what lies in flash and what an operation costs.

The containers themselves are baltaDB's, and are documented there:
[L2 containers](https://wmilek.github.io/baltadb/layers/l2_containers.html),
[`seq`](https://wmilek.github.io/baltadb/impl/l2_seq.html),
[`kvhash`](https://wmilek.github.io/baltadb/impl/l2_kvhash.html),
[`logring`](https://wmilek.github.io/baltadb/impl/l2_logring.html).
What follows is how the POS uses them, with the numbers of this build: blobs of
up to 4096 bytes.

| Table | Container | Root blob holds | One record is |
|---|---|---|---|
| `products` | <span class="pos-kind pos-kind-seq">seq</span>, two levels | ids of up to 40 leaves | a blob of its own |
| `operators` | <span class="pos-kind pos-kind-seq">seq</span>, one level | the 100 slots themselves | a blob of its own |
| `zreports` | <span class="pos-kind pos-kind-seq">seq</span>, two levels | ids of up to 16 leaves | a blob of its own |
| journal of a period | <span class="pos-kind pos-kind-seq">seq</span>, two levels | ids of up to 20 leaves | a blob of its own |
| `barcodes` | <span class="pos-kind pos-kind-kvhash">kvhash</span>, two levels | ids of 16 sub-directories | an entry in a bucket blob |
| `audit` | <span class="pos-kind pos-kind-logring">logring</span> | head and waypoint of a chain | a blob of its own |

## `seq`: products, operators, Z reports, receipts

A `seq` is a sparse array: slots numbered from 0 up to a capacity fixed at
creation, each empty or holding one record. It never drops a record by
itself, it lists records in index order, and when it is full it says so
(`-EFBIG`). `append` puts a record at the first index past the end, and is
atomic.

<figure class="pos-figure">
<img src="../_static/diagrams/seq.svg" width="960" height="404"
     alt="The products table as a baltaDB seq. The root blob holds a header
          and the ids of up to 40 leaf blobs. A leaf holds 255 slots of 8
          bytes. The slot of PLU 21 names the blob that holds the product
          record, a CBOR array.">
</figure>

### In flash

- The **root blob** starts with 16 bytes: the magic `'CSEQ'`, format version
  2, the depth, the slot size, the slots per leaf, the capacity and `len`, the
  index after the last record.
- A **slot** is 8 bytes. It is empty, or holds a record of up to 7 bytes
  itself, or holds the id of a blob with the record. Every record of the POS
  is longer than 7 bytes, so here **each record is a blob of its own**.
- With **one level**, the slots follow the header in the root blob: up to 509
  of them. `operators`, with 100, is built that way.
- With **two levels**, the root holds the ids of **leaf blobs** of 255 slots
  each: up to 510 × 255 = 130 050 records. A leaf is created when a record
  first lands in it, and stores only the slots up to its last used one.

| Table | Capacity | Levels | Leaves | Root blob |
|---|---|---|---|---|
| `products` | 10 000 | 2 | 40 | 336 bytes |
| `operators` | 100 | 1 | | up to 824 bytes |
| `zreports` | 4000 | 2 | 16 | 144 bytes |
| a journal | 5000 | 2 | 20 | 176 bytes |

### What the POS calls, and what it costs

Flash writes as baltaDB's own crash tests count them. A read is a blob read.

| `posdb` call | `seq` operation | Reads | Writes |
|---|---|---|---|
| `posdb_product_get(plu)` | `get(products, plu)` | 3: root, leaf, record | 0 |
| `posdb_product_next(from)` | `next(products, from)` | root, leaves, one per record found | 0 |
| `posdb_product_put()`, product exists | `set(products, plu)` | | **1**: the record, in place |
| `posdb_product_put()`, new PLU | `set(products, plu)` | | 2: leaf, record. 3 if it is the highest PLU so far (root: `len`), one more if the leaf is new |
| `posdb_product_delete()` | `del(products, plu)` | | 2: delete the record, clear the slot |
| `posdb_operator_get(n)` | `get(operators, n)` | 2: root, record | 0 |
| `posdb_receipt_add()` | `append(journal)` | | **3**: leaf, receipt, root. One more for every 255th receipt (a new leaf) |
| `posdb_receipt_get(n)` | `get(journal, n − first)` | 3, once the period is known | 0 |
| `posdb_z_close()` | `set(zreports, Z − 1)` | | 3, then the rest of the [closing](crash-safety.md#closing-a-period) |
| removing an old period | `truncate(journal)`, `destroy(journal)` | | per step: 8 receipts deleted, and their leaf and the root written |

Three things about `seq` shape the POS:

1. **Replacing a record is one write.** Changing a product's price writes one
   blob of a few dozen bytes. Root and leaf are not touched, so nothing else
   can be damaged by it.
2. **An append is atomic, and commits with the last of its three writes.** The
   leaf first names an id that is reserved but not written. Then the receipt
   is written at that id. Then the root gets the new `len`. Until that last
   write the receipt is past the end and does not exist; a power cut leaves
   the journal exactly as it was. See [Crash safety](crash-safety.md#a-sale).
3. **A record is read directly by its number.** Showing receipt 17 of a
   period does not walk a log: it is three reads.

## Receipts: one `seq` per sales period

Receipts are not one growing table. Each sales period, from one Z report to
the next, gets a journal of its own:

```
receipt number = first_receipt of the period + index in the period's journal
```

- **No counter.** The number of the next receipt is the open journal's `len`
  plus `first_receipt` from the superblock. Nothing has to be kept in step
  with the journal, and numbers cannot have gaps.
- **X report:** walk the open journal from index 0.
- **Z report:** the same walk, stored as a record in `zreports`, together with
  the journal's id, its first receipt number, its length and its size.
- **Reprint receipt n:** it is in the open journal if n is at or past the
  superblock's `first_receipt`. Otherwise a binary search over the Z reports,
  12 steps at most for 4000 of them, finds the period whose range holds n,
  and index `n − first_receipt` of the journal that report names is read
  directly.
- **Size without counting.** Every receipt stores how many bytes the journal
  held before it. At boot, reading the last receipt of the open journal gives
  the journal's size: two more reads, however many receipts there are.

### Making room

A `seq` never drops anything, so the POS decides what goes. All stored
journals together have a byte budget, 4 MiB of the 8 MiB chip by default:

1. Over the budget, the **oldest closed** journal is removed. Its Z report,
   with all totals, stays.
2. If only the open journal is left and it reaches the budget, sales stop and
   the POS asks for a Z report.
3. Removal runs **while the POS is idle**, 8 receipts per step: `truncate`
   shortens the journal from its end, then `destroy` releases the empty
   journal, then the superblock moves `oldest_z` on. Releasing thousands of
   receipts in one call would freeze the screen.

The budget is deliberately far below the size of the chip: deleting needs
free space too.

## `kvhash`: the barcode index

A `kvhash` is a hash map from a key of any bytes to a value. The POS uses one:
barcode → PLU.

<figure class="pos-figure">
<img src="../_static/diagrams/kvhash.svg" width="960" height="416"
     alt="The barcode index as a baltaDB kvhash with two levels of 16. A
          CRC-32 of the barcode chooses one of 16 sub-directories and one of
          its 16 buckets. A bucket blob holds packed entries of key length,
          value length, barcode and PLU.">
</figure>

### In flash

- A **directory blob**, the root: the magic `'KVHA'`, the number of children,
  format version 3, the depth, then the children's ids.
- With two levels, each child is a **sub-directory** of the same form, and its
  children are **buckets**.
- A **bucket blob** is a packed list of entries: key length, value length,
  key, value. An entry of the index is 4 + 13 + 2 = 19 bytes for an EAN-13.
- A key is placed by one CRC-32: the upper 16 bits choose the sub-directory,
  the lower 16 the bucket in it.

The shape is fixed when the map is created. The POS declares what it will
hold, and baltaDB derives the shape from that:

| Declared by `posdb` | |
|---|---|
| `expected_entries` | 9999: one barcode per product at most |
| `typical_entry_bytes` | 15: an EAN-13 and a PLU |
| `max_entry_bytes` | 22: the longest barcode and a PLU |

At this payload size that comes to **two levels of 16**: 16 sub-directories,
256 buckets. With every product carrying a barcode a bucket holds about 39
entries, some 750 bytes. The sub-directories are written when the map is
created; a bucket only when its first entry arrives.

### What the POS calls, and what it costs

| `posdb` call | `kvhash` operation | Reads | Writes |
|---|---|---|---|
| `posdb_product_by_barcode()` | `get(barcodes, code)` | 3: directory, sub-directory, bucket | 0 |
| | then `posdb_product_get()` | 3 | 0 |
| `posdb_product_put()`, barcode new or changed | `del` of the old code, `set` of the new | | 1 per bucket rewritten; one more for a bucket's first entry |
| `posdb_barcodes_rebuild()` | `destroy`, `create`, `set` per product | | |

A scan is therefore six blob reads from barcode to product, and no write.

### Why the index is only "derived"

The index holds nothing that `products` does not: every product lists its own
barcode. So the superblock marks the table `derived`, and the POS treats it as
a cache that must never lie:

- A lookup counts only if the product it leads to **lists that barcode**.
- An index entry is removed only if it **names the product** being changed.
- If the index is missing or marked as being rebuilt at boot, it is built
  again from `products`.

A product and its index entry are two containers, and baltaDB has no
transaction across containers. The rules above are what makes that harmless;
[Crash safety](crash-safety.md#saving-a-product) has the write order.

## `logring`: the audit trail

A `logring` is a log with a size limit. An append never fails for lack of
room: the oldest records are released instead.

<figure class="pos-figure">
<img src="../_static/diagrams/logring.svg" width="960" height="336"
     alt="The audit trail as a baltaDB logring. A 56-byte root blob holds the
          capacity, the size, and the ids of the oldest record and of a
          waypoint near the end. Each record is its own blob with a 10-byte
          header that names the next record's reserved id.">
</figure>

### In flash

- Each **record** is a blob of its own: a 10-byte header with the id of the
  next record and the length, then the event, about 9 bytes of CBOR.
- The records form a **chain**. The last one names an id that is reserved but
  not written: that is the end of the log.
- The **root blob**, 56 bytes, holds the capacity, the live size and count,
  the id of the oldest record, and a waypoint near the end from which the
  tail is found again at boot.

### What the POS calls, and what it costs

| `posdb` call | `logring` operation | Writes |
|---|---|---|
| `posdb_audit()` | `logring_append()` | **1**: the record. Every 32nd append also writes the root, and that write releases the oldest records when the log is over 64 KiB |
| `posdb_audit_walk()` | `logring_seek_oldest()`, `logring_next()` | 0 |

Receipts were in a `logring` in an earlier design. They are in `seq` now for
the two things a `logring` cannot promise: it never refuses, so it may drop
what is old, and it is read in order, not by number. For an audit trail both
are fine, and one write per event is the cheapest there is.

## What one sale does to the flash

Three items, one of them scanned, paid in cash:

| Step | Container work | Reads | Writes |
|---|---|---|---|
| Is there room in the period? | none: counted in RAM | 0 | 0 |
| `3*1` Enter | `get(products, 1)` | 3 | 0 |
| Scan `2000000000107` | `get(barcodes, …)`, `get(products, 10)` | 6 | 0 |
| `21` Enter, weight | `get(products, 21)` | 3 | 0 |
| Pay | `append(journal, receipt)`: 144 bytes of CBOR | | 3 |

The receipt being built lives in RAM until it is paid or cancelled. The flash
sees it once, complete.
