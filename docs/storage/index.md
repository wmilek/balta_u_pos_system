# How the data is stored

The POS has no file system and no SQL engine. Everything it keeps is in
[baltaDB](https://wmilek.github.io/baltadb), a storage stack for
microcontrollers, and the POS adds its own tables on top.

This page is the map. The three pages after it go into detail:

- [Database schema](schema.md): every table and every field of every record.
- [Tables on baltaDB's containers](containers.md): how each table is laid out
  in flash with baltaDB's L2 containers, and what each operation costs.
- [Crash safety](crash-safety.md): what a power cut can leave behind, and why
  it is never a half-written shop.

## The stack

From the application down to the chip. Only `posdb/` in the application talks
to baltaDB; the screens and the business logic do not know it exists.

| Layer | Part | What it gives the layer above |
|---|---|---|
| Application | `posdb/` | Products, operators, receipts, Z reports, an audit trail: the POS's own terms |
| baltaDB L2 | [`seq`, `kvhash`, `logring`](https://wmilek.github.io/baltadb/layers/l2_containers.html) | Containers: an array addressed by number, a hash map, a bounded log |
| baltaDB L1½ | [`rootreg`](https://wmilek.github.io/baltadb/layers/l1_root_registry.html) | A place to start: key → id of a root blob |
| baltaDB L1 | [`blob_db`](https://wmilek.github.io/baltadb/layers/l1_blob_db.html) | Blobs: id → bytes, each change atomic across a power cut |
| baltaDB L0 | [UBI volume](https://wmilek.github.io/baltadb/layers/l0_flash.html) | Wear levelling and bad-block handling on raw NOR flash |
| Hardware | MX25R64 | 8 MiB in 64 KB erase blocks |

baltaDB's top layer, L3 (`kvdb` and `blobfs`), is not used. The POS builds its
tables directly on the L2 containers: `kvdb` would add a wrapper and a
registry entry per table and give nothing back here.

### What a blob is

Everything below is made of blobs, so it helps to know the contract of
`blob_db`:

- A **blob** is a run of bytes, here up to 4096
  (`CONFIG_BLOB_DB_MAX_PAYLOAD_LEN`), with a 64-bit **id** that never changes
  and is never given out twice.
- `blob_db_alloc_id()` reserves an id without writing anything.
  `blob_db_update(id, bytes)` writes or replaces the blob, `blob_db_get(id)`
  reads it, `blob_db_delete(id)` removes it.
- Each of those is **atomic**: after a power cut a blob has its old content or
  its new content, never a mix. An id that was reserved but never written
  reads as "not there".

A container is a data structure whose nodes are blobs that name each other by
id. A table of the POS is one container, and the id of its root blob is all
that has to be remembered about it.

## The layout

<figure class="pos-figure">
<img src="../_static/diagrams/layout.svg" width="960" height="578"
     alt="The root registry holds one key that leads to the superblock. The
          superblock holds the shop settings, the VAT rates, the open sales
          period and a directory of tables: products, operators and Z reports
          in seq containers, the barcode index in a kvhash and the audit
          trail in a logring. Receipts are in one seq per sales period: the
          open one is named by the superblock, each closed one by its Z
          report.">
<figcaption>
Everything is reachable from one registry key. Teal is a <code>seq</code>,
amber a <code>kvhash</code>, violet a <code>logring</code>.
</figcaption>
</figure>

1. `rootreg` holds **one** entry for the POS: the key `('POSD', 0)` and the id
   of the superblock.
2. The **superblock** is one blob. It holds what there is exactly one of (the
   shop's header lines, the VAT rates, the state of the open sales period) and
   a **directory of tables**: for each table its id, the type of its
   container, the id of the container's root blob, a class and a schema
   number.
3. Each **table** is a baltaDB container.
4. **Receipts** are not one table. Each sales period, from one Z report to the
   next, has a journal of its own, a `seq`. The superblock names the open
   journal; each Z report names the journal of the period it closed.

## Which container holds what

| Data | Container | Addressed by | Why this container |
|---|---|---|---|
| Products | <span class="pos-kind pos-kind-seq">seq</span> | PLU | Numbered, read by number, listed in number order |
| Operators | <span class="pos-kind pos-kind-seq">seq</span> | Operator number | The same |
| Z reports | <span class="pos-kind pos-kind-seq">seq</span> | Z number − 1 | The same, and they must never be dropped |
| Receipts of one period | <span class="pos-kind pos-kind-seq">seq</span> | Receipt number − first number of the period | Appending is atomic, nothing is ever dropped, any receipt is read directly |
| Barcode index | <span class="pos-kind pos-kind-kvhash">kvhash</span> | Barcode | A barcode is an arbitrary key, not a small number |
| Audit trail | <span class="pos-kind pos-kind-logring">logring</span> | Order of arrival | Losing the oldest entries is acceptable, refusing a new one is not |
| VAT rates, shop header | superblock | | Seven rates and three lines: no table needed |

The three containers differ in exactly the way the data does:

- **`seq`** never drops a record on its own, and answers `-EFBIG` when it is
  full. Receipts and Z reports need that.
- **`logring`** never refuses a record, and drops its oldest ones to make
  room. The audit trail needs that.
- **`kvhash`** finds a record by a key that is not a number. Only the barcode
  index needs that.

## Sizes

`blob_db` is built with a payload of 4096 bytes. That fixes how much each
container can hold:

| Table | Capacity | Limited by |
|---|---|---|
| products | 10 000 slots, PLU 1 to 9999 | The PLU range |
| operators | 100 slots, numbers 1 to 99 | The number range |
| zreports | 4000 | `CONFIG_POS_ZREPORTS_MAX`: about 11 years at one Z report a day |
| one journal | 5000 receipts | `CONFIG_POS_RECEIPTS_PER_PERIOD`; when full, the POS asks for a Z report |
| all journals together | 4 MiB | `CONFIG_POS_JOURNAL_BUDGET_KB`; the oldest closed periods make room |
| barcodes | 9999 entries | One barcode per product |
| audit | 64 KiB | `CONFIG_POS_AUDIT_KB`; the oldest events go |

The largest record is a receipt with 40 lines: 2611 bytes, which fits one
blob. A test encodes it.

## Versions

The store format is baltaDB's, so the POS pins what it builds against in
`west.yml`:

| | |
|---|---|
| baltaDB | commit `8ae650a` of branch `claude/gallant-ramanujan-pg7vuj`, the branch that adds `seq` |
| Zephyr | as baltaDB's manifest pins it |
| `seq` on-flash format | v2 |
| `kvhash` on-flash format | v3 |

`seq` is not merged into baltaDB's `main` yet. Its format could still change,
and a store written before such a change would have to be erased. For a
demonstration that is acceptable.
