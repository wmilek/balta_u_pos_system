/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Power loss at every write of every operation posdb has.
 *
 * container_test_cut_after counts container writes, and posdb.c counts its
 * superblock writes with it. After N of them that write and all later ones do
 * nothing. N runs from 0 until the operation gets through, so every state a
 * power cut can leave is visited. After each cut the store is reopened and
 * must
 *
 *   - hold the state from before the operation or the one from after it, and
 *     once a cut shows the new state, every later cut must as well;
 *   - find by barcode the right product or none, never a wrong one;
 *   - complete the operation when it is asked again, with as many blobs as
 *     when it was never interrupted: nothing is left behind (but see
 *     may_strand).
 *
 * Then all of it again without reopening: a flash error at run time.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/crc.h>

#include <app/lib/blob_db.h>
#include <app/lib/containers/seq.h>

#include "util.h"

struct op {
	const char *name;
	void (*setup)(void);
	int (*run)(void);
	/* Asking again is right even if it was done, as for a save. */
	bool repeatable;
	/* Small blobs a cut may strand, because kvhash writes some parts before
	 * anything names them: 1 for a new bucket (baltadb
	 * doc/impl/l2_kvhash.md 5.1), one per sub-map when a map is built
	 * (FINDINGS.md B8). Everything else strands none. */
	size_t may_strand;
};

/* The square root of what 9999 short entries need, rounded up a little. */
#define REBUILD_STRANDS 32

static struct pos_receipt r;

ZTEST_SUITE(powercut, NULL, NULL, NULL, NULL, NULL);

static uint32_t mix(uint32_t crc, const void *p, size_t n)
{
	return crc32_ieee_update(crc, p, n);
}

/* Everything a user can see, in one number. Checks on the way that it makes
 * sense. The salt of a PIN differs between two runs, so hashes stay out. */
static uint32_t state(void)
{
	static struct pos_zreport z;
	struct posdb_period per;
	struct pos_product p;
	struct pos_operator o;
	struct pos_totals t;
	uint32_t crc = 0, next = 1;
	uint16_t plu = 1;
	uint8_t num = 1;
	int rc;

	while ((rc = posdb_product_next(plu, &p)) == 0) {
		crc = mix(crc, &p, sizeof(p));
		plu = p.plu + 1;
	}
	zassert_equal(rc, -ENODATA);
	while ((rc = posdb_operator_next(num, &o)) == 0) {
		crc = mix(crc, o.name, sizeof(o.name));
		crc = mix(crc, &o.role, 1);
		num = o.number + 1;
	}
	zassert_equal(rc, -ENODATA);
	for (uint8_t i = 0; i < POS_VAT_SLOTS; i++) {
		crc = mix(crc, posdb_vat(i), sizeof(struct pos_vat_rate));
	}

	posdb_period(&per);
	for (uint32_t n = 1; n <= per.z_number; n++) {
		uint32_t pos = 0, count = 0;

		memset(&t, 0, sizeof(t));
		while ((rc = posdb_receipt_next(n, &pos, &r)) == 0) {
			if (next != 0) {
				zassert_equal(r.number, next, "gap");
			}
			next = r.number + 1;
			zassert_equal(r.z_number, n);
			pos_totals_add(&t, &r);
			count++;
		}
		zassert_true(rc == -ENODATA || (rc == -ESTALE && count == 0),
			     "period %u: %d", n, rc);
		crc = mix(crc, &rc, sizeof(rc));
		if (n == per.z_number) {
			zassert_equal(count, per.n_receipts);
			crc = mix(crc, &t, sizeof(t));
			break;
		}
		zassert_ok(posdb_zreport_get(n, &z));
		crc = mix(crc, &z, sizeof(z));
		if (rc == -ENODATA) {
			zassert_mem_equal(&z.totals, &t, sizeof(t));
		}
		next = z.totals.last_number + 1;
	}
	return crc;
}

static void barcodes_right(bool all)
{
	struct pos_product p, q;
	uint16_t plu = 1;

	for (; posdb_product_next(plu, &p) == 0; plu = p.plu + 1) {
		int rc;

		if (p.barcode[0] == '\0') {
			continue;
		}
		rc = posdb_product_by_barcode(p.barcode, &q);
		if (all || rc != -ENOENT) {
			zassert_ok(rc, "%s", p.barcode);
			zassert_equal(p.plu, q.plu);
		}
	}
}

static size_t blobs(void)
{
	size_t n;

	n = blob_db_count();
	return n;
}

static void sweep_one(const struct op *op, bool reboot)
{
	uint32_t s_old, s_new;
	size_t b_new;
	bool reached = false;
	int cuts = 0;

	fresh_store();
	op->setup();
	s_old = state();
	zassert_ok(op->run());
	reopen();
	s_new = state();
	b_new = blobs();
	barcodes_right(true);

	for (;; cuts++) {
		uint32_t s;
		int rc;

		zassert_true(cuts < 200, "%s never completes", op->name);
		fresh_store();
		op->setup();
		container_test_cut_after = cuts;
		rc = op->run();
		container_test_cut_after = -1;
		if (!container_test_cut_fired) {
			zassert_ok(rc);
			break;
		}
		container_test_cut_fired = false;
		if (reboot) {
			reopen();
		}

		s = state();
		if (s_old != s_new) {
			zassert_true(s == s_old || s == s_new,
				     "%s: mixed state after cut %d", op->name,
				     cuts);
			zassert_false(reached && s != s_new,
				      "%s: went back at cut %d", op->name, cuts);
			reached = s == s_new;
		}
		barcodes_right(false);

		if (op->repeatable || s != s_new || s_old == s_new) {
			rc = op->run();
			zassert_ok(rc, "%s: again after cut %d: %d", op->name,
				   cuts, rc);
		}
		reopen();
		zassert_equal(state(), s_new, "%s: cut %d", op->name, cuts);
		barcodes_right(true);
		zassert_true(blobs() >= b_new &&
			     blobs() <= b_new + op->may_strand,
			     "%s: cut %d leaves %u blobs, not "
			      "%u", op->name, cuts, (unsigned int)blobs(),
			      (unsigned int)b_new);
	}
	zassert_true(cuts > 0, "%s writes nothing", op->name);
	TC_PRINT("%s: %d cuts, %s\n", op->name, cuts,
		 reboot ? "reboot" : "no reboot");
}

static void sweep(const struct op *op)
{
	sweep_one(op, true);
	sweep_one(op, false);
}

/* -- the operations ------------------------------------------------------- */

static void some_data(void)
{
	put_product(1, "4006381333931", 100);
	put_product(2, "73513537", 200);
	put_product(300, "", 200);
	zassert_ok(add_sale(3, 10));
	zassert_ok(add_sale(30, 11));
}

static int op_sale(void)
{
	return add_sale(7, 20);
}

static int op_first_sale(void)
{
	return add_sale(1, 20);
}

static void nothing(void)
{
}

ZTEST(powercut, test_sale)
{
	sweep(&(struct op){ "sale", some_data, op_sale, false });
	sweep(&(struct op){ "first sale", nothing, op_first_sale, false });
}

static int op_z(void)
{
	static struct pos_zreport z;

	return posdb_z_close(1, 500, &z);
}

static void second_period(void)
{
	some_data();
	zassert_ok(op_z());
	zassert_ok(add_sale(2, 600));
}

ZTEST(powercut, test_z_report)
{
	sweep(&(struct op){ "Z report", some_data, op_z, false });
	sweep(&(struct op){ "second Z report", second_period, op_z, false });
}

static int op_new_product(void)
{
	struct pos_product p = make_product(5, "036000291452", 1);

	return posdb_product_put(&p, NULL);
}

static int op_change_barcode(void)
{
	struct pos_product p = make_product(1, "036000291452", 1);

	return posdb_product_put(&p, NULL);
}

static int op_drop_barcode(void)
{
	struct pos_product p = make_product(1, "", 1);

	return posdb_product_put(&p, NULL);
}

static int op_edit(void)
{
	struct pos_product p = make_product(1, "4006381333931", 1);

	return posdb_product_put(&p, NULL);
}

static int op_delete(void)
{
	int rc = posdb_product_delete(1);

	return rc == -ENOENT ? 0 : rc;
}

static int op_rebuild(void)
{
	return posdb_barcodes_rebuild();
}

ZTEST(powercut, test_products)
{
	sweep(&(struct op){ "new product", some_data, op_new_product, true,
			    1 });
	sweep(&(struct op){ "new barcode", some_data, op_change_barcode, true,
			    1 });
	sweep(&(struct op){ "no barcode", some_data, op_drop_barcode, true });
	sweep(&(struct op){ "edit", some_data, op_edit, true });
	sweep(&(struct op){ "delete", some_data, op_delete, true });
	sweep(&(struct op){ "rebuild index", some_data, op_rebuild, true,
			    REBUILD_STRANDS });
}

/* A save cut between product and index leaves a barcode listed by a product
 * the index does not name. Another product then takes it. Whatever happens to
 * the first product now must not take it from the second. */
ZTEST(powercut, test_barcode_changes_hands)
{
	struct pos_product p, q;
	int cut = 0;

	for (bool half = false; !half; cut++) {
		fresh_store();
		some_data();
		container_test_cut_after = cut;
		(void)op_new_product();
		container_test_cut_after = -1;
		zassert_true(container_test_cut_fired, "no such cut");
		container_test_cut_fired = false;
		reopen();
		half = posdb_product_get(5, &p) == 0 &&
		       posdb_product_by_barcode("036000291452", &q) == -ENOENT;
	}
	put_product(2, "036000291452", 200);
	zassert_ok(posdb_product_by_barcode("036000291452", &q));
	zassert_equal(q.plu, 2);

	p.price = 77;
	zassert_equal(posdb_product_put(&p, NULL), -EEXIST);
	zassert_ok(posdb_product_delete(5));
	zassert_ok(posdb_product_by_barcode("036000291452", &q));
	zassert_equal(q.plu, 2);
}

static int op_operator(void)
{
	struct pos_operator op = { .number = 2, .name = "Ewa", .active = true };

	return posdb_operator_put(&op);
}

static void with_operator(void)
{
	zassert_ok(op_operator());
}

static int op_operator_delete(void)
{
	int rc = posdb_operator_delete(2);

	return rc == -ENOENT ? 0 : rc;
}

static int op_vat(void)
{
	struct pos_vat_rate v = { true, POS_VAT_REDUCED, 1300, "x" };

	return posdb_vat_set(5, &v);
}

ZTEST(powercut, test_operators_and_rates)
{
	sweep(&(struct op){ "operator", some_data, op_operator, true });
	sweep(&(struct op){ "delete operator", with_operator,
			    op_operator_delete, true });
	sweep(&(struct op){ "VAT rate", with_operator, op_vat, true });
}

static int op_idle(void)
{
	int rc;

	while ((rc = posdb_idle()) == 1) {
	}
	return rc;
}

static void over_budget(void)
{
	struct posdb_period per;

	do {
		zassert_ok(add_sale(9, 700));
		zassert_ok(add_sale(9, 701));
		zassert_ok(add_sale(9, 702));
		zassert_ok(op_z());
		posdb_period(&per);
	} while (per.bytes + per.closed_bytes <=
		 CONFIG_POS_JOURNAL_BUDGET_KB * 1024);
}

ZTEST(powercut, test_removing_old_receipts)
{
	if (CONFIG_POS_JOURNAL_BUDGET_KB > 100) {
		ztest_test_skip();
	}
	sweep(&(struct op){ "remove receipts", over_budget, op_idle, true });
}

/* The very first start. */
ZTEST(powercut, test_new_store)
{
	size_t want;
	int cut = 0;

	fresh_store();
	want = blobs();
	for (;; cut++) {
		struct pos_operator op;
		int rc;

		posdb_close();
		zassert_ok(posdb_format());
		container_test_cut_fired = false;
		container_test_cut_after = cut;
		rc = posdb_open();
		container_test_cut_after = -1;
		if (!container_test_cut_fired) {
			zassert_ok(rc);
			break;
		}
		reopen();
		zassert_ok(posdb_operator_get(1, &op), "cut %d", cut);
		zassert_true(pos_pin_matches(&op, "1234"));
		zassert_ok(add_sale(1, 1));
		zassert_ok(posdb_z_close(1, 2, &(struct pos_zreport){ 0 }));
		fresh_store();
	}
	TC_PRINT("new store: %d cuts\n", cut);
	zassert_true(cut > 5);
	zassert_equal(blobs(), want);
}
