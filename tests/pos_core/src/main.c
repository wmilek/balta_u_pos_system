/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/ztest.h>

#include "pos.h"

static const struct pos_vat_rate rate_a = { true, POS_VAT_STANDARD, 2300, "" };
static const struct pos_vat_rate rate_b = { true, POS_VAT_REDUCED, 800, "" };
static const struct pos_vat_rate rate_d = { true, POS_VAT_ZERO, 0, "" };
static const struct pos_vat_rate rate_e = { true, POS_VAT_EXEMPT, 0, "" };

static struct pos_receipt cart;

static struct pos_product product(uint16_t plu, const char *name,
				  uint32_t price, uint8_t vat, uint8_t unit)
{
	struct pos_product p = { .plu = plu, .price = price, .vat = vat,
				 .unit = unit, .active = true };

	strcpy(p.name, name);
	return p;
}

/* -- VAT ------------------------------------------------------------------ */

ZTEST_SUITE(vat, NULL, NULL, NULL, NULL, NULL);

ZTEST(vat, test_vat_of_gross)
{
	/* 1.23 gross at 23 % is 1.00 + 0.23, exactly. */
	zassert_equal(pos_vat_of_gross(123, 2300), 23);
	zassert_equal(pos_vat_of_gross(10800, 800), 800);
	/* 9.99 * 23 / 123 = 1.868... */
	zassert_equal(pos_vat_of_gross(999, 2300), 187);
	/* 0.21 * 5 / 105 = 0.01 exactly; 0.10 and 0.11 straddle half a cent:
	 * 0.476 and 0.524. */
	zassert_equal(pos_vat_of_gross(21, 500), 1);
	zassert_equal(pos_vat_of_gross(10, 500), 0);
	zassert_equal(pos_vat_of_gross(11, 500), 1);
	/* Exactly half a cent goes up: 0.03 at 20 % holds 0.005. */
	zassert_equal(pos_vat_of_gross(3, 2000), 1);
	zassert_equal(pos_vat_of_gross(0, 2300), 0);
	zassert_equal(pos_vat_of_gross(12345, 0), 0);
	/* A Z report's worth does not overflow. */
	zassert_equal(pos_vat_of_gross(12300000000000ULL, 2300),
		      2300000000000ULL);
}

ZTEST(vat, test_rate_check)
{
	struct pos_vat_rate r = rate_a;

	zassert_ok(pos_vat_rate_check(&rate_a));
	zassert_ok(pos_vat_rate_check(&rate_d));
	zassert_ok(pos_vat_rate_check(&rate_e));
	r.rate_bp = 0;
	zassert_equal(pos_vat_rate_check(&r), -EINVAL, "standard at 0 %%");
	r = rate_e;
	r.rate_bp = 500;
	zassert_equal(pos_vat_rate_check(&r), -EINVAL, "exempt at 5 %%");
	r = rate_a;
	r.rate_bp = 10001;
	zassert_equal(pos_vat_rate_check(&r), -EINVAL);
}

ZTEST(vat, test_rate_str)
{
	char s[12];

	pos_vat_rate_str(s, sizeof(s), POS_VAT_STANDARD, 2300);
	zassert_str_equal(s, "23%");
	pos_vat_rate_str(s, sizeof(s), POS_VAT_REDUCED, 550);
	zassert_str_equal(s, "5.5%");
	pos_vat_rate_str(s, sizeof(s), POS_VAT_REDUCED, 905);
	zassert_str_equal(s, "9.05%");
	pos_vat_rate_str(s, sizeof(s), POS_VAT_ZERO, 0);
	zassert_str_equal(s, "0%");
	pos_vat_rate_str(s, sizeof(s), POS_VAT_EXEMPT, 0);
	zassert_str_equal(s, "exempt");
}

/* -- cart ----------------------------------------------------------------- */

static void cart_before(void *f)
{
	ARG_UNUSED(f);
	pos_cart_reset(&cart, 7);
}

ZTEST_SUITE(cart, NULL, NULL, cart_before, NULL, NULL);

ZTEST(cart, test_totals_per_rate)
{
	struct pos_product water = product(1, "Water", 199, 0, POS_UNIT_PIECE);
	struct pos_product bread = product(2, "Bread", 450, 1, POS_UNIT_PIECE);
	struct pos_product book = product(3, "Export", 1000, 3, POS_UNIT_PIECE);
	struct pos_product stamp = product(4, "Stamp", 330, 4, POS_UNIT_PIECE);

	zassert_ok(pos_cart_add(&cart, &water, &rate_a, 3000));
	zassert_ok(pos_cart_add(&cart, &bread, &rate_b, 1000));
	zassert_ok(pos_cart_add(&cart, &book, &rate_d, 1000));
	zassert_ok(pos_cart_add(&cart, &stamp, &rate_e, 1000));

	zassert_equal(cart.total, 597 + 450 + 1000 + 330);
	zassert_equal(cart.vat[0].gross, 597);
	zassert_equal(cart.vat[0].vat, 112);        /* 5.97 * 23/123 = 1.116 */
	zassert_equal(cart.vat[0].net, 485);
	zassert_equal(cart.vat[1].vat, 33);         /* 4.50 * 8/108 = 0.333 */
	zassert_false(cart.vat[2].used);
	/* Zero-rated and exempt both carry no VAT and stay apart. */
	zassert_true(cart.vat[3].used && cart.vat[4].used);
	zassert_equal(cart.vat[3].kind, POS_VAT_ZERO);
	zassert_equal(cart.vat[4].kind, POS_VAT_EXEMPT);
	zassert_equal(cart.vat[3].net, 1000);
	zassert_equal(cart.vat[4].net, 330);
}

ZTEST(cart, test_vat_on_the_total_not_per_line)
{
	/* Ten different products at 0.10 with 5 %: per line the VAT would
	 * round to 0 every time; on the total it is 1.00 * 5/105 = 0.05. */
	struct pos_vat_rate c = { true, POS_VAT_SUPER_REDUCED, 500, "" };

	for (uint16_t i = 1; i <= 10; i++) {
		struct pos_product p = product(i, "x", 10, 2, POS_UNIT_PIECE);

		zassert_ok(pos_cart_add(&cart, &p, &c, 1000));
	}
	zassert_equal(cart.n_lines, 10);
	zassert_equal(cart.vat[2].vat, 5);
	zassert_equal(cart.vat[2].net, 95);
}

ZTEST(cart, test_weight_and_merge)
{
	struct pos_product ham = product(1, "Ham", 3999, 2, POS_UNIT_KG);
	struct pos_vat_rate c = { true, POS_VAT_SUPER_REDUCED, 500, "" };

	zassert_ok(pos_cart_add(&cart, &ham, &c, 255));
	zassert_equal(cart.total, 1020);            /* 10.19745 */
	zassert_ok(pos_cart_add(&cart, &ham, &c, 245));
	zassert_equal(cart.n_lines, 1, "same product, same line");
	zassert_equal(cart.line[0].qty, 500);
	zassert_equal(cart.total, 2000);            /* 19.995 */

	/* The price was edited meanwhile: a line of its own. */
	ham.price = 4099;
	zassert_ok(pos_cart_add(&cart, &ham, &c, 1000));
	zassert_equal(cart.n_lines, 2);
}

ZTEST(cart, test_refusals)
{
	struct pos_product p = product(1, "x", 100, 0, POS_UNIT_PIECE);
	struct pos_vat_rate off = rate_a;

	zassert_equal(pos_cart_add(&cart, &p, &rate_a, 0), -EINVAL);
	zassert_equal(pos_cart_add(&cart, &p, &rate_a, 1500), -EINVAL,
		      "one and a half pieces");
	zassert_equal(pos_cart_add(&cart, &p, &rate_a, POS_QTY_MAX + 1),
		      -EINVAL);
	off.active = false;
	zassert_equal(pos_cart_add(&cart, &p, &off, 1000), -EACCES);
	p.active = false;
	zassert_equal(pos_cart_add(&cart, &p, &rate_a, 1000), -EACCES);

	p.active = true;
	p.price = POS_PRICE_MAX;
	zassert_equal(pos_cart_add(&cart, &p, &rate_a, 11000), -EOVERFLOW);
	zassert_ok(pos_cart_add(&cart, &p, &rate_a, 10000));
	zassert_equal(pos_cart_add(&cart, &p, &rate_a, 1000), -EOVERFLOW);
	zassert_equal(cart.n_lines, 1);
	zassert_equal(cart.line[0].qty, 10000, "a refused add changes nothing");
	zassert_equal(cart.total, 99999990);
}

ZTEST(cart, test_line_limit)
{
	struct pos_product p;

	for (uint16_t i = 1; i <= POS_LINES_MAX; i++) {
		p = product(i, "x", 100, 0, POS_UNIT_PIECE);
		zassert_ok(pos_cart_add(&cart, &p, &rate_a, 1000));
	}
	p = product(1000, "x", 100, 0, POS_UNIT_PIECE);
	zassert_equal(pos_cart_add(&cart, &p, &rate_a, 1000), -ENOSPC);
	p = product(5, "x", 100, 0, POS_UNIT_PIECE);
	zassert_ok(pos_cart_add(&cart, &p, &rate_a, 1000),
		   "a product already on the receipt still fits");
}

ZTEST(cart, test_void)
{
	struct pos_product a = product(1, "a", 100, 0, POS_UNIT_PIECE);
	struct pos_product b = product(2, "b", 200, 1, POS_UNIT_PIECE);

	zassert_ok(pos_cart_add(&cart, &a, &rate_a, 1000));
	zassert_ok(pos_cart_add(&cart, &b, &rate_b, 1000));
	zassert_ok(pos_cart_void(&cart, 0));
	zassert_equal(pos_cart_void(&cart, 0), -EALREADY);
	zassert_equal(pos_cart_void(&cart, 2), -EINVAL);
	zassert_equal(cart.total, 200);
	zassert_false(cart.vat[0].used);
	zassert_equal(pos_cart_live_lines(&cart), 1);

	/* A voided line is not revived by selling the product again. */
	zassert_ok(pos_cart_add(&cart, &a, &rate_a, 1000));
	zassert_equal(cart.n_lines, 3);
	zassert_true(cart.line[0].voided);
}

ZTEST(cart, test_payment)
{
	struct pos_product a = product(1, "a", 1050, 0, POS_UNIT_PIECE);

	zassert_equal(pos_cart_pay(&cart, POS_PAY_CARD, 0, 1), -EINVAL,
		      "empty receipt");
	zassert_ok(pos_cart_add(&cart, &a, &rate_a, 1000));
	zassert_equal(pos_cart_pay(&cart, POS_PAY_CASH, 1049, 1), -EINVAL);
	zassert_ok(pos_cart_pay(&cart, POS_PAY_CASH, 2000, 99));
	zassert_equal(cart.change, 950);
	zassert_equal(cart.time, 99);
	zassert_ok(pos_cart_pay(&cart, POS_PAY_CARD, 5, 99));
	zassert_equal(cart.tendered, 1050);
	zassert_equal(cart.change, 0);
}

/* -- reports -------------------------------------------------------------- */

ZTEST_SUITE(report, NULL, NULL, cart_before, NULL, NULL);

static struct pos_sales_by_product by_product;
static struct pos_sales_by_operator by_operator;

ZTEST(report, test_totals)
{
	struct pos_totals t = { 0 };
	struct pos_product a = product(9, "a", 123, 0, POS_UNIT_PIECE);
	struct pos_product b = product(4, "b", 108, 1, POS_UNIT_PIECE);

	memset(&by_product, 0, sizeof(by_product));
	memset(&by_operator, 0, sizeof(by_operator));
	for (uint32_t n = 1; n <= 4; n++) {
		pos_cart_reset(&cart, n == 4 ? 2 : 1);
		cart.number = 10 + n;
		zassert_ok(pos_cart_add(&cart, &a, &rate_a, 1000));
		zassert_ok(pos_cart_add(&cart, &b, &rate_b, 2000));
		if (n == 3) {
			pos_cart_cancel(&cart, 1000 + n);
		} else {
			zassert_ok(pos_cart_pay(&cart,
				n == 1 ? POS_PAY_CARD : POS_PAY_CASH, 500,
				1000 + n));
		}
		pos_totals_add(&t, &cart);
		pos_sales_by_product_add(&by_product, &cart);
		pos_sales_by_operator_add(&by_operator, &cart);
	}
	zassert_equal(t.n_paid, 3);
	zassert_equal(t.n_cancelled, 1);
	zassert_equal(t.total, 3 * 339);
	zassert_equal(t.card, 339);
	zassert_equal(t.cash, 2 * 339);
	zassert_equal(t.cancelled, 339);
	zassert_equal(t.first_number, 11);
	zassert_equal(t.last_number, 14);
	zassert_equal(t.last_time, 1004);
	zassert_equal(t.vat[0].vat, 3 * 23);
	zassert_equal(t.vat[1].vat, 3 * 16);
	zassert_equal(t.vat[0].gross + t.vat[1].gross, t.total);

	zassert_equal(by_product.n, 2);
	zassert_equal(by_product.row[0].plu, 4, "in PLU order");
	zassert_equal(by_product.row[0].qty, 6000);
	zassert_equal(by_product.row[1].total, 369);
	zassert_equal(by_operator.op[1].n_paid, 2);
	zassert_equal(by_operator.op[1].n_cancelled, 1);
	zassert_equal(by_operator.op[2].total, 339);
}

ZTEST(report, test_more_products_than_rows)
{
	memset(&by_product, 0, sizeof(by_product));
	for (uint32_t plu = POS_SALES_PRODUCTS + 5; plu >= 1; plu--) {
		struct pos_product p = product(plu, "x", 100, 0,
					       POS_UNIT_PIECE);

		pos_cart_reset(&cart, 1);
		zassert_ok(pos_cart_add(&cart, &p, &rate_a, 1000));
		zassert_ok(pos_cart_pay(&cart, POS_PAY_CARD, 0, 1));
		pos_sales_by_product_add(&by_product, &cart);
	}
	zassert_equal(by_product.n, POS_SALES_PRODUCTS);
	zassert_equal(by_product.other, 500, "nothing goes missing");
	for (int i = 1; i < by_product.n; i++) {
		zassert_true(by_product.row[i - 1].plu < by_product.row[i].plu);
	}
}

/* -- barcodes ------------------------------------------------------------- */

ZTEST_SUITE(barcode, NULL, NULL, NULL, NULL, NULL);

ZTEST(barcode, test_normalize)
{
	char out[POS_BARCODE_MAX + 1];

	/* The examples of the EAN-13, EAN-8 and UPC-A articles. */
	zassert_ok(pos_barcode_normalize("4006381333931", out));
	zassert_str_equal(out, "4006381333931");
	zassert_ok(pos_barcode_normalize("73513537", out));
	zassert_ok(pos_barcode_normalize("036000291452", out));
	zassert_str_equal(out, "0036000291452", "UPC-A is an EAN-13");
	zassert_ok(pos_barcode_normalize("0036000291452", out));

	zassert_equal(pos_barcode_normalize("4006381333932", out), -EBADMSG);
	zassert_equal(pos_barcode_normalize("73513538", out), -EBADMSG);
	zassert_equal(pos_barcode_normalize("036000291453", out), -EBADMSG);

	zassert_ok(pos_barcode_normalize("SHELF-12", out), "internal label");
	zassert_str_equal(out, "SHELF-12");
	zassert_ok(pos_barcode_normalize("12345", out));
	zassert_equal(pos_barcode_normalize("", out), -EINVAL);
	zassert_equal(pos_barcode_normalize("a b", out), -EINVAL);
	zassert_equal(pos_barcode_normalize("123456789012345678901", out),
		      -EINVAL);
}

ZTEST(barcode, test_scanner_text)
{
	char s[24];

	strcpy(s, "]E04006381333931#");
	pos_scan_strip(s, "]E0", "#");
	zassert_str_equal(s, "4006381333931");
	pos_scan_strip(s, "]E0", "#");
	zassert_str_equal(s, "4006381333931");
	pos_scan_strip(s, "", "");
	zassert_str_equal(s, "4006381333931");
	strcpy(s, "#");
	pos_scan_strip(s, "#", "#");
	zassert_str_equal(s, "");
}

/* -- operators ------------------------------------------------------------ */

ZTEST_SUITE(auth, NULL, NULL, NULL, NULL, NULL);

ZTEST(auth, test_pin)
{
	struct pos_operator a = { 0 }, b = { 0 };

	zassert_equal(pos_pin_set(&a, "123"), -EINVAL);
	zassert_equal(pos_pin_set(&a, "123456789"), -EINVAL);
	zassert_equal(pos_pin_set(&a, "12a4"), -EINVAL);
	zassert_ok(pos_pin_set(&a, "1234"));
	zassert_true(pos_pin_matches(&a, "1234"));
	zassert_false(pos_pin_matches(&a, "1235"));
	zassert_false(pos_pin_matches(&a, "12340"));
	zassert_false(pos_pin_matches(&a, ""));

	zassert_ok(pos_pin_set(&b, "1234"));
	zassert_true(memcmp(a.hash, b.hash, POS_HASH_LEN) != 0,
		     "the same PIN does not look the same");
}

ZTEST(auth, test_roles)
{
	zassert_true(pos_role_may(POS_ROLE_CASHIER, POS_MAY_SELL));
	zassert_true(pos_role_may(POS_ROLE_CASHIER, POS_MAY_REPORT_OWN));
	zassert_false(pos_role_may(POS_ROLE_CASHIER, POS_MAY_REPORT_ALL));
	zassert_false(pos_role_may(POS_ROLE_CASHIER, POS_MAY_CLOSE_PERIOD));
	zassert_false(pos_role_may(POS_ROLE_CASHIER, POS_MAY_EDIT_PRODUCTS));
	zassert_true(pos_role_may(POS_ROLE_MANAGER, POS_MAY_CLOSE_PERIOD));
	zassert_true(pos_role_may(POS_ROLE_MANAGER, POS_MAY_EDIT_PRODUCTS));
	zassert_false(pos_role_may(POS_ROLE_MANAGER, POS_MAY_ADMIN));
	zassert_true(pos_role_may(POS_ROLE_ADMIN, POS_MAY_ADMIN));
	zassert_false(pos_role_may(POS_ROLES, POS_MAY_SELL), "unknown role");
}

ZTEST(auth, test_lockout_grows)
{
	zassert_equal(pos_lockout_s(2), 0);
	zassert_equal(pos_lockout_s(3), 30);
	zassert_equal(pos_lockout_s(4), 60);
	zassert_equal(pos_lockout_s(9), 1920);
	zassert_equal(pos_lockout_s(10), 3600);
	zassert_equal(pos_lockout_s(255), 3600);
}

/* -- text ----------------------------------------------------------------- */

ZTEST_SUITE(text, NULL, NULL, NULL, NULL, NULL);

ZTEST(text, test_decimal)
{
	uint32_t v;

	zassert_ok(pos_parse_decimal("12.34", 2, 99999, &v));
	zassert_equal(v, 1234);
	zassert_ok(pos_parse_decimal("12,3", 2, 99999, &v));
	zassert_equal(v, 1230);
	zassert_ok(pos_parse_decimal("7", 3, 99999, &v));
	zassert_equal(v, 7000);
	zassert_ok(pos_parse_decimal(".5", 2, 99999, &v));
	zassert_equal(v, 50);
	zassert_ok(pos_parse_decimal("42", 0, 99999, &v));
	zassert_equal(v, 42);
	zassert_equal(pos_parse_decimal("", 2, 99999, &v), -EINVAL);
	zassert_equal(pos_parse_decimal(".", 2, 99999, &v), -EINVAL);
	zassert_equal(pos_parse_decimal("1.234", 2, 99999, &v), -EINVAL);
	zassert_equal(pos_parse_decimal("1.2.3", 2, 99999, &v), -EINVAL);
	zassert_equal(pos_parse_decimal("4.2", 0, 99999, &v), -EINVAL);
	zassert_equal(pos_parse_decimal("-1", 2, 99999, &v), -EINVAL);
	zassert_equal(pos_parse_decimal("1000", 2, 99999, &v), -ERANGE);
	zassert_equal(pos_parse_decimal("99999999999999999999999", 2, 99999,
					&v), -ERANGE);
}

ZTEST(text, test_time)
{
	char s[POS_TIME_LEN];
	uint32_t v;

	/* date -u -d '2026-12-26 10:30' +%s */
	zassert_ok(pos_parse_time("2026-12-26 10:30", &v));
	zassert_equal(v, 1798281000);
	zassert_str_equal(pos_time_str(s, v), "2026-12-26 10:30");
	zassert_ok(pos_parse_time("2028-02-29 00:00", &v), "leap day");
	zassert_str_equal(pos_time_str(s, v), "2028-02-29 00:00");
	zassert_str_equal(pos_time_str(s, 0), "1970-01-01 00:00");
	zassert_equal(pos_parse_time("2027-02-29 00:00", &v), -EINVAL);
	zassert_equal(pos_parse_time("2027-04-31 00:00", &v), -EINVAL);
	zassert_equal(pos_parse_time("2027-01-01 24:00", &v), -EINVAL);
	zassert_equal(pos_parse_time("2027-1-01 24:00", &v), -EINVAL);
	zassert_equal(pos_parse_time("2027-01-01T10:00", &v), -EINVAL);

	/* Every day of the supported range survives a round trip. */
	zassert_ok(pos_parse_time("2024-01-01 00:00", &v));
	for (int i = 0; i < 27759; i++, v += 86400) {
		uint32_t back;

		zassert_ok(pos_parse_time(pos_time_str(s, v), &back), "%s", s);
		zassert_equal(back, v, "%s", s);
	}
}

ZTEST(text, test_utf8)
{
	const char *cheese = "\xc5\xbb\xc3\xb3\xc5\x82ty ser"; /* Zolty ser */

	zassert_equal(pos_text_width(cheese), 9);
	zassert_equal(pos_text_prefix(cheese, 2), 4, "never half a letter");
	zassert_equal(pos_text_prefix(cheese, 99), strlen(cheese));
	zassert_true(pos_text_valid(cheese));
	zassert_false(pos_text_valid("\xc5"), "cut short");
	zassert_false(pos_text_valid("a\x1b[2Jb"), "escape sequence");
	zassert_false(pos_text_valid("\xc2\x9b" "2J"), "8-bit CSI");
	zassert_false(pos_text_valid("\x80"));
	zassert_true(pos_text_contains("Orange juice", "JUI"));
	zassert_true(pos_text_contains("x", ""));
	zassert_false(pos_text_contains("Orange", "apple"));
}

/* -- printing ------------------------------------------------------------- */

static char printed[8192];
static size_t widest;

static void to_buffer(struct pos_paper *p, const char *line)
{
	ARG_UNUSED(p);
	widest = MAX(widest, pos_text_width(line));
	zassert_true(strlen(printed) + strlen(line) + 2 < sizeof(printed));
	strcat(printed, line);
	strcat(printed, "\n");
}

static void print_before(void *f)
{
	cart_before(f);
	printed[0] = '\0';
	widest = 0;
}

ZTEST_SUITE(print, NULL, NULL, print_before, NULL, NULL);

ZTEST(print, test_receipt)
{
	struct pos_paper paper = { .line = to_buffer };
	const struct pos_shop shop = { { "Corner shop", "", "" }, "PLN" };
	struct pos_product water = product(1, "Water", 199, 0, POS_UNIT_PIECE);
	struct pos_product ham = product(2,
		"\xc5\xbb\xc3\xb3\xc5\x82ty ser with a very long na", 3999, 1,
		POS_UNIT_KG);

	zassert_ok(pos_cart_add(&cart, &water, &rate_a, 3000));
	zassert_ok(pos_cart_add(&cart, &ham, &rate_b, 255));
	zassert_ok(pos_cart_pay(&cart, POS_PAY_CASH, 2000, 1798281000));
	cart.number = 42;
	pos_print_receipt(&paper, &shop, &cart);

	zassert_equal(widest, POS_PAPER_COLS, "%u", (unsigned int)widest);
	zassert_not_null(strstr(printed,
		"Receipt 42              2026-12-26 10:30\n"), "%s", printed);
	zassert_not_null(strstr(printed,
		"  3 x 1.99                        5.97 A\n"), "%s", printed);
	zassert_not_null(strstr(printed,
		"  0.255 kg x 39.99               10.20 B\n"), "%s", printed);
	zassert_not_null(strstr(printed,
		"A 23%          4.85      1.12       5.97\n"), "%s", printed);
	zassert_not_null(strstr(printed,
		"TOTAL                          PLN 16.17\n"), "%s", printed);
	zassert_not_null(strstr(printed,
		"Change                              3.83\n"), "%s", printed);
}
