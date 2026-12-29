/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * What posdb.h promises, without power cuts. Whatever is written is read back
 * after a reopen, because only then does it come from flash.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <app/lib/blob_db.h>
#include <app/lib/containers/seq.h>
#include <app/lib/rootreg.h>

#include "posdb_cbor.h"
#include "util.h"

static struct pos_receipt got;

static void before(void *f)
{
	ARG_UNUSED(f);
	fresh_store();
}

ZTEST_SUITE(posdb, NULL, NULL, before, NULL, NULL);

ZTEST(posdb, test_new_store)
{
	struct pos_operator op;
	struct pos_product p;
	struct posdb_period per;

	for (int i = 0; i < 2; i++) {
		zassert_ok(posdb_operator_get(1, &op));
		zassert_str_equal(op.name, "Admin");
		zassert_equal(op.role, POS_ROLE_ADMIN);
		zassert_true(op.must_change_pin);
		zassert_true(pos_pin_matches(&op, "1234"));
		zassert_equal(posdb_operator_next(2, &op), -ENODATA);
		zassert_equal(posdb_product_next(1, &p), -ENODATA);
		zassert_equal(posdb_vat(0)->rate_bp, 2300);
		zassert_equal(posdb_vat(4)->kind, POS_VAT_EXEMPT);
		zassert_false(posdb_vat(5)->active);
		zassert_is_null(posdb_vat(POS_VAT_SLOTS));
		posdb_period(&per);
		zassert_equal(per.z_number, 1);
		zassert_equal(per.first_receipt, 1);
		zassert_equal(per.n_receipts, 0);
		reopen();
	}
}

ZTEST(posdb, test_closed)
{
	struct pos_product p = make_product(1, "", 1);

	zassert_equal(posdb_open(), -EALREADY);
	zassert_equal(posdb_format(), -EBUSY);
	posdb_close();
	zassert_equal(posdb_product_put(&p, NULL), -ENODEV);
	zassert_equal(posdb_product_get(1, &p), -ENODEV);
	zassert_equal(posdb_receipt_add(&sale), -ENODEV);
	zassert_ok(posdb_open());
}

ZTEST(posdb, test_products)
{
	struct pos_product p = make_product(17, "036000291452", 199), q;

	zassert_ok(posdb_product_put(&p, NULL));
	put_product(4, "", 100);
	put_product(9999, "SHELF-1", 100);
	reopen();
	zassert_ok(posdb_product_get(17, &q));
	zassert_str_equal(q.barcode, "0036000291452", "stored normalized");
	zassert_str_equal(q.name, "Product 17");
	zassert_equal(q.changed, 1017);
	zassert_equal(posdb_product_get(18, &q), -ENOENT);
	zassert_equal(posdb_product_get(0, &q), -ENOENT);

	zassert_ok(posdb_product_next(1, &q));
	zassert_equal(q.plu, 4);
	zassert_ok(posdb_product_next(5, &q));
	zassert_equal(q.plu, 17);
	zassert_ok(posdb_product_next(18, &q));
	zassert_equal(q.plu, 9999);
	zassert_equal(posdb_product_next(10000, &q), -ENODATA);

	zassert_ok(posdb_product_delete(17));
	zassert_equal(posdb_product_delete(17), -ENOENT);
	reopen();
	zassert_equal(posdb_product_get(17, &q), -ENOENT);
	zassert_equal(posdb_product_by_barcode("036000291452", &q), -ENOENT);
}

ZTEST(posdb, test_product_refusals)
{
	struct pos_product p = make_product(1, "", 100);

	p.name[0] = '\0';
	zassert_equal(posdb_product_put(&p, NULL), -EINVAL);
	p = make_product(1, "", 100);
	p.vat = 5;
	zassert_equal(posdb_product_put(&p, NULL), -EINVAL, "inactive rate");
	p = make_product(1, "", POS_PRICE_MAX + 1);
	zassert_equal(posdb_product_put(&p, NULL), -EINVAL);
	p = make_product(0, "", 100);
	zassert_equal(posdb_product_put(&p, NULL), -EINVAL);
	p = make_product(1, "4006381333932", 100);
	zassert_equal(posdb_product_put(&p, NULL), -EBADMSG);
	strcpy(p.name, "\x1b[2J");
	zassert_equal(posdb_product_put(&p, NULL), -EINVAL);
	zassert_equal(posdb_product_get(1, &p), -ENOENT);
}

ZTEST(posdb, test_barcodes)
{
	struct pos_product p, q;
	uint16_t owner = 0;

	put_product(1, "4006381333931", 100);
	put_product(2, "73513537", 100);
	zassert_ok(posdb_product_by_barcode("4006381333931", &q));
	zassert_equal(q.plu, 1);

	/* Two products cannot share one. */
	p = make_product(2, "4006381333931", 555);
	zassert_equal(posdb_product_put(&p, &owner), -EEXIST);
	zassert_equal(owner, 1);
	zassert_ok(posdb_product_get(2, &q));
	zassert_equal(q.price, 100, "a refused save changes nothing");
	zassert_str_equal(q.barcode, "73513537");

	/* Moved to another one: the old code is free again. */
	put_product(1, "036000291452", 100);
	zassert_equal(posdb_product_by_barcode("4006381333931", &q), -ENOENT);
	zassert_ok(posdb_product_by_barcode("0036000291452", &q));
	put_product(2, "4006381333931", 100);
	zassert_ok(posdb_product_by_barcode("4006381333931", &q));
	zassert_equal(q.plu, 2);

	/* Taken off. */
	put_product(2, "", 100);
	zassert_equal(posdb_product_by_barcode("4006381333931", &q), -ENOENT);
	zassert_equal(posdb_product_by_barcode("4006381333932", &q), -EBADMSG);

	zassert_ok(posdb_barcodes_rebuild());
	reopen();
	zassert_ok(posdb_product_by_barcode("036000291452", &q));
	zassert_equal(q.plu, 1);
}

ZTEST(posdb, test_operators)
{
	struct pos_operator op = { .number = 2, .name = "Ewa", .active = true,
				   .role = POS_ROLE_CASHIER }, q;

	zassert_ok(pos_pin_set(&op, "4711"));
	zassert_ok(posdb_operator_put(&op));
	reopen();
	zassert_ok(posdb_operator_get(2, &q));
	zassert_true(pos_pin_matches(&q, "4711"));

	/* The last admin can neither go, nor be switched off or demoted. */
	zassert_equal(posdb_operator_delete(1), -EPERM);
	zassert_ok(posdb_operator_get(1, &q));
	q.active = false;
	zassert_equal(posdb_operator_put(&q), -EPERM);
	q.active = true;
	q.role = POS_ROLE_MANAGER;
	zassert_equal(posdb_operator_put(&q), -EPERM);

	op.role = POS_ROLE_ADMIN;
	zassert_ok(posdb_operator_put(&op));
	zassert_ok(posdb_operator_delete(1));
	zassert_equal(posdb_operator_delete(2), -EPERM);
	zassert_equal(posdb_operator_delete(3), -ENOENT);
}

ZTEST(posdb, test_vat_rates)
{
	struct pos_vat_rate f = { true, POS_VAT_REDUCED, 1300, "Newspapers" };
	struct pos_vat_rate r;

	zassert_ok(posdb_vat_set(5, &f));
	put_product(3, "", 100);                      /* rate 3, zero-rated */
	reopen();
	zassert_str_equal(posdb_vat(5)->label, "Newspapers");
	zassert_equal(posdb_vat(5)->rate_bp, 1300);

	r = *posdb_vat(3);
	r.active = false;
	zassert_equal(posdb_vat_set(3, &r), -EADDRINUSE);
	r = *posdb_vat(2);
	r.active = false;
	zassert_ok(posdb_vat_set(2, &r));
	zassert_equal(posdb_vat_set(7, &r), -EINVAL);

	/* With receipts in the period the percentage is fixed. */
	zassert_ok(add_sale(1, 50));
	r = *posdb_vat(0);
	r.rate_bp = 2200;
	zassert_equal(posdb_vat_set(0, &r), -EBUSY);
	r.rate_bp = 2300;
	strcpy(r.label, "Basic");
	zassert_ok(posdb_vat_set(0, &r), "the label is not");
}

ZTEST(posdb, test_receipts_and_z_reports)
{
	static struct pos_zreport z[3];
	struct pos_zreport back;
	struct pos_totals t;
	struct posdb_period per;
	uint32_t n = 0;

	zassert_equal(posdb_z_close(1, 1, &back), -ENODATA);

	for (int period = 0; period < 3; period++) {
		memset(&t, 0, sizeof(t));
		for (int i = 0; i < 4 + period; i++) {
			make_sale(1 + i, 1000 + n);
			if (i == 2) {
				pos_cart_cancel(&sale, 1000 + n);
			}
			zassert_ok(posdb_receipt_add(&sale));
			zassert_equal(sale.number, ++n, "gapless");
			zassert_equal(sale.z_number, period + 1);
			pos_totals_add(&t, &sale);
			if (i == 1) {
				reopen();
			}
		}
		zassert_ok(posdb_z_close(1, 5000 + period, &z[period]));
		zassert_equal(z[period].number, period + 1);
		zassert_mem_equal(&z[period].totals, &t, sizeof(t));
	}
	zassert_equal(posdb_z_close(1, 1, &back), -ENODATA);
	reopen();
	posdb_period(&per);
	zassert_equal(per.z_number, 4);
	zassert_equal(per.first_receipt, 16);
	zassert_equal(per.n_receipts, 0);
	zassert_equal(posdb_last_time(), 5002);

	for (int i = 0; i < 3; i++) {
		zassert_ok(posdb_zreport_get(i + 1, &back));
		zassert_mem_equal(&back, &z[i], sizeof(back));
	}
	zassert_equal(posdb_zreport_get(4, &back), -ENOENT);
	zassert_equal(posdb_zreport_get(0, &back), -ENOENT);

	/* Every receipt, by number and by walking the periods. */
	for (uint32_t i = 1; i <= n; i++) {
		zassert_ok(posdb_receipt_get(i, &got), "receipt %u", i);
		zassert_equal(got.number, i);
		zassert_equal(got.time, 999 + i);
	}
	zassert_equal(posdb_receipt_get(n + 1, &got), -ENOENT);
	zassert_equal(posdb_receipt_get(0, &got), -ENOENT);
	for (int period = 0; period < 3; period++) {
		uint32_t pos = 0;
		int rc;

		memset(&t, 0, sizeof(t));
		while ((rc = posdb_receipt_next(period + 1, &pos, &got)) == 0) {
			pos_totals_add(&t, &got);
		}
		zassert_equal(rc, -ENODATA);
		zassert_mem_equal(&t, &z[period].totals, sizeof(t));
	}
	n = 0;
	zassert_equal(posdb_receipt_next(4, &n, &got), -ENODATA);
	zassert_equal(posdb_receipt_next(5, &n, &got), -ENOENT);
}

ZTEST(posdb, test_receipt_is_stored_as_sold)
{
	make_sale(POS_LINES_MAX, 12345);
	zassert_ok(pos_cart_void(&sale, 3));
	zassert_ok(pos_cart_pay(&sale, POS_PAY_CASH, sale.total + 1, 12345));
	zassert_ok(posdb_receipt_add(&sale));
	reopen();
	zassert_ok(posdb_receipt_get(1, &got));
	zassert_mem_equal(&got, &sale, sizeof(got));
}

ZTEST(posdb, test_period_full)
{
	struct pos_zreport z;
	int rc;

	if (CONFIG_POS_RECEIPTS_PER_PERIOD > 100) {
		ztest_test_skip();
	}
	for (int i = 0; i < CONFIG_POS_RECEIPTS_PER_PERIOD; i++) {
		zassert_ok(posdb_receipt_check());
		zassert_ok(add_sale(1, i));
	}
	zassert_equal(posdb_receipt_check(), -EDQUOT);
	zassert_equal(add_sale(1, 99), -EDQUOT);
	reopen();
	zassert_equal(posdb_receipt_check(), -EDQUOT);
	zassert_ok(posdb_z_close(1, 100, &z));
	zassert_equal(z.totals.n_paid, CONFIG_POS_RECEIPTS_PER_PERIOD);
	zassert_ok(add_sale(1, 101));

	/* And by size, before the count is reached. */
	while ((rc = add_sale(POS_LINES_MAX, 102)) == 0) {
	}
	zassert_equal(rc, -EDQUOT);
	zassert_ok(posdb_z_close(1, 103, &z));
	zassert_ok(add_sale(1, 104));
}

ZTEST(posdb, test_old_receipts_make_room)
{
	static struct pos_zreport z;
	struct posdb_period per;
	uint32_t first, pos = 0;
	size_t blobs = 0;
	int rc;

	if (CONFIG_POS_JOURNAL_BUDGET_KB > 100) {
		ztest_test_skip();
	}
	for (uint32_t p = 1; p <= 8; p++) {
		for (int i = 0; i < 6; i++) {
			zassert_ok(add_sale(5, p * 100 + i));
		}
		zassert_ok(posdb_z_close(1, p * 100 + 50, &z));
		while ((rc = posdb_idle()) == 1) {
		}
		zassert_ok(rc);
		posdb_period(&per);
		zassert_true(per.bytes + per.closed_bytes <=
			     CONFIG_POS_JOURNAL_BUDGET_KB * 1024);
	}
	posdb_period(&per);
	zassert_true(per.oldest_z > 1 && per.oldest_z < 8, "%u", per.oldest_z);
	reopen();
	first = (per.oldest_z - 1) * 6 + 1;
	zassert_equal(posdb_receipt_get(first - 1, &got), -ESTALE);
	zassert_ok(posdb_receipt_get(first, &got));
	zassert_equal(got.number, first);
	zassert_equal(posdb_receipt_next(per.oldest_z - 1, &pos, &got), -ESTALE);
	zassert_ok(posdb_zreport_get(1, &z), "the Z report stays");
	zassert_equal(z.totals.n_paid, 6);

	/* The flash is really free: the same again leaves as many blobs. */
	blobs = blob_db_count();
	TC_PRINT("%u blobs, oldest period %u\n", (unsigned int)blobs,
		 per.oldest_z);
	zassert_true(blobs < 6u * (9 - per.oldest_z) + 60);
}

ZTEST(posdb, test_zreports_full)
{
	struct pos_zreport z;

	if (CONFIG_POS_ZREPORTS_MAX > 100) {
		ztest_test_skip();
	}
	for (int i = 0; i < CONFIG_POS_ZREPORTS_MAX; i++) {
		zassert_ok(add_sale(1, i));
		zassert_ok(posdb_z_close(1, i, &z));
	}
	zassert_ok(add_sale(1, 100));
	zassert_equal(posdb_z_close(1, 100, &z), -EFBIG);
	reopen();
	zassert_ok(add_sale(1, 101));
	zassert_ok(posdb_receipt_get(sale.number, &got));
}

ZTEST(posdb, test_shop_and_clock)
{
	struct pos_shop s = *posdb_shop();

	zassert_str_equal(s.currency, "PLN");
	strcpy(s.header[2], "NIP 000-000-00-00");
	zassert_ok(posdb_shop_set(&s));
	zassert_ok(posdb_clock_save(1798281000));
	reopen();
	zassert_str_equal(posdb_shop()->header[2], "NIP 000-000-00-00");
	zassert_equal(posdb_last_time(), 1798281000);
	zassert_ok(add_sale(1, 1798281060));
	reopen();
	zassert_equal(posdb_last_time(), 1798281060, "from the last receipt");
}

struct walk {
	uint32_t n, first, last;
};

static void on_event(const struct posdb_event *ev, void *user)
{
	struct walk *w = user;

	if (w->n++ == 0) {
		w->first = ev->time;
	} else {
		zassert_equal(ev->time, w->last + 1, "in order, none missing");
	}
	w->last = ev->time;
	zassert_equal(ev->type, POSDB_EV_LOGIN);
	zassert_equal(ev->operator_number, 7);
}

ZTEST(posdb, test_audit)
{
	struct walk w = { 0 };
	const uint32_t n = 50 + CONFIG_POS_AUDIT_KB * 1024 / 8;

	posdb_audit(1, 7, POSDB_EV_LOGIN, 5);
	posdb_audit(2, 7, POSDB_EV_LOGIN, 5);
	reopen();
	zassert_ok(posdb_audit_walk(on_event, &w));
	zassert_equal(w.n, 2);

	for (uint32_t t = 3; t <= n; t++) {
		posdb_audit(t, 7, POSDB_EV_LOGIN, t);
	}
	memset(&w, 0, sizeof(w));
	zassert_ok(posdb_audit_walk(on_event, &w));
	zassert_equal(w.last, n);
	zassert_true(w.first > 1, "the oldest made room");
	zassert_true(w.n > 100, "%u", w.n);
}

/* -- stores of other firmware --------------------------------------------- */

static struct superblock sb;
static uint8_t raw[2][CONFIG_BLOB_DB_MAX_PAYLOAD_LEN];

/* Change the superblock behind posdb's back. */
static size_t rewrite(void (*edit)(struct superblock *), uint8_t *out)
{
	uint64_t id;
	size_t len;

	posdb_close();
	zassert_ok(blob_db_mount());
	zassert_ok(rootreg_init());
	zassert_ok(rootreg_get(ROOTREG_KEY(0x504f5344u, 0), &id));
	zassert_ok(blob_db_get(id, out, sizeof(raw[0]), &len));
	if (edit != NULL) {
		zassert_ok(sb_decode(out, len, &sb));
		edit(&sb);
		zassert_ok(sb_encode(&sb, out, sizeof(raw[0]), &len));
		zassert_ok(blob_db_update(id, out, len));
	}
	zassert_ok(blob_db_unmount());
	return len;
}

static void add_required(struct superblock *s)
{
	s->table[s->n_tables++] = (struct sb_table){ 42, SB_SEQ, SB_REQUIRED, 1,
						     12345 };
}

static void newer_schema(struct superblock *s)
{
	s->table[0].schema++;
}

static void add_preserved(struct superblock *s)
{
	s->table[s->n_tables++] = (struct sb_table){ 42, 99, SB_PRESERVE, 1,
						     12345 };
}

static void refused_untouched(void (*edit)(struct superblock *))
{
	size_t len = rewrite(edit, raw[0]);

	zassert_equal(posdb_open(), -ENOTSUP);
	zassert_equal(rewrite(NULL, raw[1]), len);
	zassert_mem_equal(raw[0], raw[1], len);
}

ZTEST(posdb, test_refuses_what_it_does_not_know)
{
	refused_untouched(add_required);
	fresh_store();
	refused_untouched(newer_schema);
	fresh_store();
}

ZTEST(posdb, test_keeps_tables_it_may_ignore)
{
	rewrite(add_preserved, raw[0]);
	zassert_ok(posdb_open());
	zassert_ok(posdb_clock_save(5));
	rewrite(NULL, raw[1]);
	zassert_ok(sb_decode(raw[1], sizeof(raw[1]), &sb));
	zassert_equal(sb.table[sb.n_tables - 1].id, 42);
	zassert_equal(sb.table[sb.n_tables - 1].root, 12345);
	zassert_ok(posdb_open());
}

static uint64_t extra_root;

static void add_derived(struct superblock *s)
{
	s->table[s->n_tables++] = (struct sb_table){ 42, SB_SEQ, SB_DERIVED, 1,
						     extra_root };
}

ZTEST(posdb, test_drops_derived_tables)
{
	const struct seq_config cfg = { .max_elems = 10 };
	size_t n0, n1;

	reopen();
	n0 = blob_db_count();
	extra_root = blob_db_alloc_id();
	zassert_ok(seq_array_ops.create(extra_root, &cfg));
	rewrite(add_derived, raw[0]);
	zassert_ok(posdb_open());
	n1 = blob_db_count();
	zassert_equal(n0, n1, "its blobs are gone");
	rewrite(NULL, raw[1]);
	zassert_ok(sb_decode(raw[1], sizeof(raw[1]), &sb));
	zassert_not_equal(sb.table[sb.n_tables - 1].id, 42);
	zassert_ok(posdb_open());
}
