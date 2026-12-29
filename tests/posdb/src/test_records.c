/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * The stored form of every record: round trips at the limits, and input that
 * is damaged.
 */

#include <errno.h>
#include <string.h>

#include "posdb_cbor.h"
#include "util.h"

static uint8_t buf[CONFIG_BLOB_DB_MAX_PAYLOAD_LEN];
static struct pos_receipt a, b;

ZTEST_SUITE(records, NULL, NULL, NULL, NULL, NULL);

static void fill_name(char *s, size_t sz)
{
	memset(s, 'W', sz - 1);
	s[sz - 1] = '\0';
}

/* The largest receipt the types allow must fit one payload: it is written as
 * one blob, which is what makes a sale atomic. */
ZTEST(records, test_largest_receipt)
{
	uint32_t before;
	size_t len;

	memset(&a, 0, sizeof(a));
	a.number = a.z_number = a.time = UINT32_MAX;
	a.operator_number = POS_OPERATOR_MAX;
	a.payment = POS_PAY_CARD;
	a.n_lines = POS_LINES_MAX;
	a.total = a.tendered = a.change = UINT32_MAX;
	for (int i = 0; i < POS_VAT_SLOTS; i++) {
		a.vat[i] = (struct pos_vat_row){ true, POS_VAT_EXEMPT, 10000,
						 UINT64_MAX, 1, UINT64_MAX - 1 };
	}
	for (int i = 0; i < POS_LINES_MAX; i++) {
		struct pos_line *l = &a.line[i];

		l->plu = POS_PLU_MAX;
		fill_name(l->name, sizeof(l->name));
		l->qty = l->price = l->total = UINT32_MAX;
		l->rate_bp = 10000;
		l->vat = POS_VAT_SLOTS - 1;
		l->vat_kind = POS_VAT_KINDS - 1;
		l->unit = POS_UNIT_KG;
		l->voided = i % 2;
	}
	zassert_ok(receipt_encode(&a, UINT32_MAX, buf, sizeof(buf), &len));
	TC_PRINT("largest receipt: %u bytes\n", (unsigned int)len);
	zassert_ok(receipt_decode(buf, len, &b, &before));
	zassert_equal(before, UINT32_MAX);
	zassert_mem_equal(&a, &b, sizeof(a));

	/* Cut short anywhere, it is an error and nothing worse. */
	for (size_t n = 0; n < len; n++) {
		zassert_equal(receipt_decode(buf, n, &b, &before), -EIO,
			      "%u bytes", (unsigned int)n);
	}
}

/* Any single damaged byte decodes to something valid or to -EIO. The
 * sanitizers and the checks below catch the rest. */
ZTEST(records, test_damaged_receipt)
{
	uint32_t before;
	size_t len;

	fresh_store();
	make_sale(6, 77);
	zassert_ok(receipt_encode(&sale, 0, buf, sizeof(buf), &len));
	for (size_t i = 0; i < len; i++) {
		uint8_t good = buf[i];

		for (int v = 0; v < 256; v++) {
			int rc;

			buf[i] = (uint8_t)v;
			rc = receipt_decode(buf, len, &b, &before);
			zassert_true(rc == 0 || rc == -EIO);
			if (rc != 0) {
				continue;
			}
			zassert_true(b.n_lines <= POS_LINES_MAX);
			for (int l = 0; l < b.n_lines; l++) {
				zassert_true(b.line[l].vat < POS_VAT_SLOTS);
				zassert_true(pos_text_valid(b.line[l].name));
			}
		}
		buf[i] = good;
	}
}

ZTEST(records, test_product_and_operator)
{
	struct pos_product p = make_product(POS_PLU_MAX, "", POS_PRICE_MAX), q;
	struct pos_operator o = {
		.number = 99, .role = POS_ROLE_ADMIN, .failed = 255,
		.must_change_pin = true, .active = true,
	}, r;
	size_t len;

	fill_name(p.name, sizeof(p.name));
	fill_name(p.barcode, sizeof(p.barcode));
	p.unit = POS_UNIT_KG;
	p.changed = UINT32_MAX;
	zassert_ok(product_encode(&p, buf, sizeof(buf), &len));
	zassert_ok(product_decode(buf, len, &q));
	zassert_mem_equal(&p, &q, sizeof(p));

	fill_name(o.name, sizeof(o.name));
	memset(o.salt, 0xa5, sizeof(o.salt));
	memset(o.hash, 0x5a, sizeof(o.hash));
	zassert_ok(operator_encode(&o, buf, sizeof(buf), &len));
	zassert_ok(operator_decode(buf, len, &r));
	zassert_mem_equal(&o, &r, sizeof(o));
}

ZTEST(records, test_largest_superblock_and_zrecord)
{
	static struct superblock s, t;
	static struct zrecord y, z;
	size_t len;

	memset(&s, 0, sizeof(s));
	s.version = SB_VERSION;
	s.ready = s.barcodes_dirty = true;
	fill_name(s.shop.currency, sizeof(s.shop.currency));
	for (int i = 0; i < POS_HEADER_LINES; i++) {
		fill_name(s.shop.header[i], sizeof(s.shop.header[i]));
	}
	for (int i = 0; i < POS_VAT_SLOTS; i++) {
		s.vat[i] = (struct pos_vat_rate){ true, POS_VAT_REDUCED, 10000,
						  "" };
		fill_name(s.vat[i].label, sizeof(s.vat[i].label));
	}
	s.clock = s.z_next = s.first_receipt = UINT32_MAX;
	s.oldest_z = s.closed_bytes = UINT32_MAX;
	s.journal = UINT64_MAX;
	s.n_tables = SB_TABLES_MAX;
	for (int i = 0; i < SB_TABLES_MAX; i++) {
		s.table[i] = (struct sb_table){ 255, 255, 255, 255, UINT64_MAX };
	}
	zassert_ok(sb_encode(&s, buf, sizeof(buf), &len));
	TC_PRINT("largest superblock: %u bytes\n", (unsigned int)len);
	zassert_ok(sb_decode(buf, len, &t));
	zassert_mem_equal(&s, &t, sizeof(s));

	memset(&z, 0, sizeof(z));
	z.z.number = z.first_receipt = z.n_receipts = z.bytes = UINT32_MAX;
	z.journal = UINT64_MAX;
	z.z.totals.total = z.z.totals.cash = UINT64_MAX;
	z.z.totals.vat[6] = (struct pos_vat_row){ true, POS_VAT_REDUCED, 800,
						  UINT64_MAX, 0, UINT64_MAX };
	zassert_ok(zrecord_encode(&z, buf, sizeof(buf), &len));
	zassert_ok(zrecord_decode(buf, len, &y));
	zassert_mem_equal(&z, &y, sizeof(z));
}
