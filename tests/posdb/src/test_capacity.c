/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * The limits the README states, on the board's 8 MiB: every PLU in use, each
 * with a barcode, and receipts coming in until old ones are removed.
 */

#include <errno.h>
#include <string.h>

#include "util.h"

ZTEST_SUITE(capacity, NULL, NULL, NULL, NULL, NULL);

ZTEST(capacity, test_full_shop)
{
	static struct pos_zreport z;
	struct posdb_period per;
	struct pos_product p;
	uint32_t n = 0, periods = 0;

	if (CONFIG_POS_JOURNAL_BUDGET_KB < 1000) {
		ztest_test_skip();
	}
	fresh_store();
	for (uint16_t plu = 1; plu <= POS_PLU_MAX; plu++) {
		put_product(plu, make_ean(plu), plu);
	}
	reopen();
	for (uint16_t plu = 1; plu <= POS_PLU_MAX; plu += 7) {
		zassert_ok(posdb_product_by_barcode(make_ean(plu), &p));
		zassert_equal(p.plu, plu);
	}

	/* 1.5 times the budget, 12 lines a receipt. */
	do {
		for (int i = 0; i < 1000; i++) {
			int rc = add_sale(12, ++n);

			zassert_ok(rc, "receipt %u: %d", n, rc);
		}
		zassert_ok(posdb_z_close(1, n, &z));
		zassert_equal(z.totals.n_paid, 1000);
		periods++;
		while (posdb_idle() == 1) {
		}
		posdb_period(&per);
	} while (per.oldest_z < 1 + periods / 2 || per.oldest_z < 4);
	TC_PRINT("%u receipts sold, those since %u kept, %u KiB\n", n,
		 (per.oldest_z - 1) * 1000 + 1, per.closed_bytes / 1024);
	reopen();
	zassert_ok(posdb_receipt_get(n, &sale));
	zassert_ok(posdb_receipt_get((per.oldest_z - 1) * 1000 + 1, &sale));
	put_product(5, make_ean(5), 12345);
	zassert_ok(posdb_product_by_barcode(make_ean(5), &p));
	zassert_equal(p.price, 12345);
}
