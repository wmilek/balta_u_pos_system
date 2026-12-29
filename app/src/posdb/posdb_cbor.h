/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * The stored form of every record. Private to posdb.
 *
 * Records are CBOR arrays with a fixed order of fields. A table's schema
 * number in the superblock says which order, so changing one means raising
 * its number. Decoders check every range the rest of the program relies on:
 * -EIO for anything else.
 */

#ifndef POSDB_CBOR_H_
#define POSDB_CBOR_H_

#include <stddef.h>

#include "posdb.h"

#define SB_VERSION    1
#define SB_TABLES_MAX 12

enum sb_table_id {
	SB_PRODUCTS = 1,
	SB_OPERATORS,
	SB_ZREPORTS,
	SB_BARCODES,
	SB_AUDIT,
};

enum sb_container {
	SB_SEQ = 1,
	SB_KVHASH,
	SB_LOGRING,
};

/** What a firmware that does not know the table does with it. */
enum sb_class {
	SB_REQUIRED = 1,   /* refuses the store */
	SB_PRESERVE,       /* leaves it alone */
	SB_DERIVED,        /* drops it: it can be rebuilt */
};

struct sb_table {
	uint8_t  id;
	uint8_t  container;
	uint8_t  cls;
	uint8_t  schema;
	uint64_t root;
};

struct superblock {
	uint32_t version;
	bool     ready;           /* false while the store is being created */
	bool     barcodes_dirty;  /* the barcode index is being rebuilt */
	struct pos_shop shop;
	struct pos_vat_rate vat[POS_VAT_SLOTS];
	uint32_t clock;
	/* the open period */
	uint32_t z_next;
	uint32_t first_receipt;
	uint64_t journal;
	/* closed periods whose receipts are stored */
	uint32_t oldest_z;
	uint32_t closed_bytes;
	uint8_t  n_tables;
	struct sb_table table[SB_TABLES_MAX];
};

/** A Z report with what posdb needs to find its receipts. */
struct zrecord {
	struct pos_zreport z;
	uint64_t journal;
	uint32_t first_receipt;
	uint32_t n_receipts;
	uint32_t bytes;
};

int sb_encode(const struct superblock *sb, uint8_t *buf, size_t sz, size_t *len);
/** -ENOTSUP for a newer version or more tables than this build can hold. */
int sb_decode(const uint8_t *buf, size_t len, struct superblock *sb);

int product_encode(const struct pos_product *p, uint8_t *buf, size_t sz,
		   size_t *len);
int product_decode(const uint8_t *buf, size_t len, struct pos_product *p);

int operator_encode(const struct pos_operator *op, uint8_t *buf, size_t sz,
		    size_t *len);
int operator_decode(const uint8_t *buf, size_t len, struct pos_operator *op);

/** @p before: bytes the period's journal held before this receipt, so that
 *  its last receipt alone tells how much it holds. */
int receipt_encode(const struct pos_receipt *r, uint32_t before, uint8_t *buf,
		   size_t sz, size_t *len);
int receipt_decode(const uint8_t *buf, size_t len, struct pos_receipt *r,
		   uint32_t *before);

int zrecord_encode(const struct zrecord *z, uint8_t *buf, size_t sz, size_t *len);
int zrecord_decode(const uint8_t *buf, size_t len, struct zrecord *z);

int event_encode(const struct posdb_event *ev, uint8_t *buf, size_t sz,
		 size_t *len);
int event_decode(const uint8_t *buf, size_t len, struct posdb_event *ev);

#endif /* POSDB_CBOR_H_ */
