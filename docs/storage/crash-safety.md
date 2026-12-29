# Crash safety

A cash register is switched off by pulling the plug. The firmware treats a
power cut at any instant as a normal input:

- **No stored receipt is lost**, and no receipt is ever half there.
- After any cut the store opens again without help, and the shop is in a state
  that makes sense: the one before the interrupted operation or the one after
  it.
- A barcode finds the right product or none. Never a wrong one.

There is no journal to replay and no check of the whole store at boot. The
safety comes from three layers, each relying only on the one below.

| Layer | Promise | Made by |
|---|---|---|
| `blob_db` | A blob has its old content or its new content | baltaDB L1 |
| Container | Each `seq`, `kvhash` or `logring` operation takes effect with one single blob write | baltaDB L2 |
| `posdb` | Operations that span several containers are written in an order in which every stop is safe | this application |

The third layer is this page. baltaDB has no transaction across containers
yet, so wherever one action of the POS changes two of them, `posdb` fixes the
order of the writes and knows, at boot, how to finish what was cut short.

## A sale

One `append` to the open journal: three blob writes, of which the last
commits.

| Power is cut after | What is in flash | What the next boot sees |
|---|---|---|
| nothing written | | The journal as it was |
| 1: the leaf names a reserved id | A slot past the end of the journal, naming a blob that does not exist | The journal as it was |
| 2: the receipt is written at that id | A complete receipt, past the end of the journal | The journal as it was. The next append uses the slot again. |
| 3: the root has the new length | | The receipt, complete |

A sale is therefore all or nothing, with nothing to repair. The receipt in
progress, before payment, exists only in RAM; a cut loses it, and it was not
a receipt yet.

If the append reports an error while running, the question "did it get there
all the same?" matters: asking the cashier to sell it again could double it.
`posdb` looks at the flash again before it answers.

## Closing a period

The Z report closes one period and opens the next. It changes three things:
the `zreports` table, the superblock and a new journal.

| Step | Write | A cut after this step |
|---|---|---|
| 1 | The Z report goes into slot `Z − 1` of `zreports`. It holds the totals and names the period's journal. | At boot the slot of the open period is occupied: the period is closed. Step 2 is done then. |
| 2 | The superblock: next Z number, next first receipt number, and the id of the next journal. The id is only reserved. | At boot the superblock names a journal that does not exist. It is created then. |
| 3 | The new journal is created at that id. | Done. |

Five blob writes in all, whatever the number of receipts in the period. The
very first Z report of a store takes six, because its table gets its first
leaf.

- **Step 1 is the commit.** Once the Z report is stored the period is closed,
  and everything after it is the same code that runs at boot.
- If step 2 fails while running, **sales stay blocked** until it succeeds. No
  receipt can slip into a period that already has its Z report.
- Step 3 relies on a reserved id never being given out twice, even across a
  power cut. That is part of `blob_db`'s contract.

## Saving a product

A product and its entry in the barcode index are in two containers. The order
is chosen so that the index can lag behind, but never point wrong:

| Operation | Order | A cut in between leaves |
|---|---|---|
| Add a product | product, then index entry | The barcode is not found yet; the PLU works. Saving the product again completes it. |
| Change its barcode | remove the old entry, write the product, add the new entry | The barcode is not found; never the wrong product |
| Delete a product | remove the entry, then the product | The same |
| Change anything else | one write | Nothing half-done |

Three rules close the remaining gaps:

- A scanned code is accepted only if the product it leads to **lists that
  code**.
- A barcode that another product lists is **refused before anything is
  written**.
- An index entry is removed only if it **names the product being changed**. A
  product can list a barcode it does not own: a save cut between product and
  index leaves the code listed but not indexed, and another product may have
  been given it since.

## Removing old receipts

When the stored journals exceed their budget, the oldest closed one goes:

1. `truncate` shortens it by 8 receipts. Repeated while the POS is idle, until
   it is empty.
2. `destroy` releases the empty journal.
3. The superblock moves `oldest_z` on and takes the journal's size off the
   total.

Each step can be repeated, so a cut anywhere means that removal goes on at the
next idle moment. A journal that is half removed counts as gone: part of a
period would make a wrong report.

## A new store

On blank flash:

1. The superblock is written first, with the ids of all tables reserved and
   `ready` off.
2. The tables are created at those ids.
3. Operator 1 is stored.
4. `ready` is switched on.

A cut anywhere leaves a superblock that says what is missing, and the next
boot creates it.

## Rebuilding the barcode index

1. The superblock says "being rebuilt".
2. The old map is destroyed.
3. The superblock gets the id of the new map.
4. The map is created and filled from `products`.
5. The mark is removed.

A cut anywhere leaves the mark, and the next boot starts over.

## What a cut may leave behind

Never wrong data, but in three known places a blob that nothing names. It
takes a little space and harms nothing:

| When | Left behind | Why |
|---|---|---|
| A barcode is the first entry of its bucket | 1 small blob | `kvhash` writes a new bucket before the directory names it |
| The barcode index is being created | at most one blob per sub-directory | `kvhash` writes the sub-directories before the directory that names them |
| The audit trail of a new store is being created | 1 empty log | `logring_create()` picks its own id, which the superblock then records |

The power-cut tests allow exactly these, and count the blobs to make sure
there is nothing else.

## How this is tested

`tests/posdb/src/test_powercut.c` does not sample. For every operation above
it tries **every** cut:

1. Run the operation once, undisturbed, and remember the state of the whole
   store: every product, operator, receipt and report, as one checksum.
2. Run it again on a fresh store with the power "cut" after N blob writes: N
   = 0, 1, 2, … until the operation gets through. From the cut on, no write
   reaches the flash.
3. After each cut, reopen the store and check that
   - the state is the old one or the new one, and once a cut shows the new
     state every later cut does too;
   - every barcode finds its own product or none;
   - running the operation again completes it, with as many blobs in the store
     as when it was never interrupted.
4. Then all of it again **without** reopening: the same failures as flash
   errors at run time.

The counter that cuts the power is baltaDB's test hook, shared by all
containers, and `posdb` counts its superblock writes with it. So one sweep
covers a whole operation, across containers.

The operations swept: a sale, the first sale of a period, a Z report, a second
Z report, a new product, a changed barcode, a dropped barcode, an edit, a
delete, a barcode that changes hands, operators and VAT rates, the removal of
old receipts, the index rebuild, and the creation of a new store.
