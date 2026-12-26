/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Reports. All but the Z report are added up from the stored receipts each
 * time, so they work for any period whose receipts are still there.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "ui.h"

static struct pos_receipt rcpt;
static struct pos_zreport zrep;
static struct pos_totals totals;
static struct pos_sales_by_product by_product;
static struct pos_sales_by_operator by_operator;
static char subtitle[24];

static const char *product_name(uint16_t plu)
{
	static struct pos_product p;

	return posdb_product_get(plu, &p) == 0 ? p.name : "(deleted)";
}

static const char *operator_name(uint16_t number)
{
	static struct pos_operator op;

	return posdb_operator_get((uint8_t)number, &op) == 0 ? op.name
							     : "(deleted)";
}

/* Call @p add for every receipt of a period; 0 is the open one. */
static int each_receipt(uint32_t z_number, void (*add)(void *), void *user)
{
	struct posdb_period per;
	uint32_t pos = 0;
	int rc;

	posdb_period(&per);
	if (z_number == 0) {
		z_number = per.z_number;
	}
	if (z_number == per.z_number) {
		snprintf(subtitle, sizeof(subtitle), "open period");
	} else {
		snprintf(subtitle, sizeof(subtitle), "Z report %u",
			 (unsigned int)z_number);
	}
	while ((rc = posdb_receipt_next(z_number, &pos, &rcpt)) == 0) {
		add(user);
	}
	return rc == -ENODATA ? 0 : rc;
}

static void add_totals(void *user)
{
	uint8_t only = *(const uint8_t *)user;

	if (only == 0 || rcpt.operator_number == only) {
		pos_totals_add(&totals, &rcpt);
	}
}

int rep_totals(uint32_t z_number, uint8_t only_operator, struct pos_totals *t)
{
	int rc;

	memset(&totals, 0, sizeof(totals));
	rc = each_receipt(z_number, add_totals, &only_operator);
	*t = totals;
	return rc;
}

static void add_product(void *user)
{
	pos_sales_by_product_add(user, &rcpt);
}

static void add_operator(void *user)
{
	pos_sales_by_operator_add(user, &rcpt);
}

static void print_products(struct pos_paper *p)
{
	pos_print_by_product(p, posdb_shop(), subtitle, &by_product,
			     product_name);
}

static void print_operators(struct pos_paper *p)
{
	pos_print_by_operator(p, posdb_shop(), subtitle, &by_operator,
			      operator_name);
}

static int load_products(uint32_t z_number)
{
	memset(&by_product, 0, sizeof(by_product));
	return each_receipt(z_number, add_product, &by_product);
}

static int load_operators(uint32_t z_number)
{
	memset(&by_operator, 0, sizeof(by_operator));
	return each_receipt(z_number, add_operator, &by_operator);
}

int rep_print_products(struct pos_paper *p, uint32_t z_number)
{
	int rc = load_products(z_number);

	if (rc == 0) {
		print_products(p);
	}
	return rc;
}

int rep_print_operators(struct pos_paper *p, uint32_t z_number)
{
	int rc = load_operators(z_number);

	if (rc == 0) {
		print_operators(p);
	}
	return rc;
}

void rep_event_str(char *buf, size_t sz, const struct posdb_event *ev)
{
	static const char *const name[POSDB_EVENTS] = {
		[POSDB_EV_START] = "start",
		[POSDB_EV_LOGIN] = "login",
		[POSDB_EV_LOGOUT] = "logout",
		[POSDB_EV_WRONG_PIN] = "wrong PIN",
		[POSDB_EV_PIN_CHANGED] = "PIN changed",
		[POSDB_EV_Z_REPORT] = "Z report",
		[POSDB_EV_PRODUCT_SAVED] = "saved PLU",
		[POSDB_EV_PRODUCT_DELETED] = "deleted PLU",
		[POSDB_EV_VAT_CHANGED] = "VAT rate",
		[POSDB_EV_OPERATOR_SAVED] = "saved oper.",
		[POSDB_EV_OPERATOR_DELETED] = "deleted oper.",
		[POSDB_EV_CLOCK_SET] = "clock set",
		[POSDB_EV_SETTINGS] = "settings",
		[POSDB_EV_SHELL] = "shell",
	};
	const char *what = ev->type < POSDB_EVENTS ? name[ev->type] : "?";
	char t[POS_TIME_LEN];
	int n = snprintf(buf, sz, "%s %2u %s", pos_time_str(t, ev->time),
			 ev->operator_number, what);

	switch (ev->type) {
	case POSDB_EV_Z_REPORT:
	case POSDB_EV_PRODUCT_SAVED:
	case POSDB_EV_PRODUCT_DELETED:
	case POSDB_EV_OPERATOR_SAVED:
	case POSDB_EV_OPERATOR_DELETED:
		snprintf(buf + n, sz - n, " %u", (unsigned int)ev->arg);
		break;
	case POSDB_EV_VAT_CHANGED:
		snprintf(buf + n, sz - n, " %c",
			 pos_vat_letter((uint8_t)(ev->arg % 26)));
		break;
	default:
		break;
	}
}

/* -- screens -------------------------------------------------------------- */

static uint32_t x_time;
static const char *x_title;

static void print_x(struct pos_paper *p)
{
	pos_print_totals(p, posdb_shop(), x_title, 0, x_time, ui_me()->number,
			 &totals);
}

static void print_z(struct pos_paper *p)
{
	pos_print_totals(p, posdb_shop(), "Z REPORT", zrep.number, zrep.time,
			 zrep.operator_number, &zrep.totals);
}

static void print_receipt(struct pos_paper *p)
{
	pos_print_receipt(p, posdb_shop(), &rcpt);
}

static void x_report(bool own)
{
	static struct pos_totals t;
	int rc;

	ui_busy("Adding up receipts...");
	rc = rep_totals(0, own ? ui_me()->number : 0, &t);
	if (rc != 0) {
		ui_say_error("No report", rc);
		return;
	}
	x_time = ui_now();
	x_title = own ? "MY SALES" : "X REPORT";
	ui_paper(x_title, print_x);
}

static void close_period(void)
{
	int rc;

	if (!ui_confirm("Make a Z report and start a new period?")) {
		return;
	}
	ui_busy("Making the Z report...");
	rc = posdb_z_close(ui_me()->number, ui_now(), &zrep);
	if (rc != 0) {
		ui_say_error("No Z report", rc);
		return;
	}
	ui_audit(POSDB_EV_Z_REPORT, zrep.number);
	ui_say("Period %u is closed.", (unsigned int)zrep.number);
	ui_paper("Z REPORT", print_z);
}

/* Ask for a period; Enter alone is the open one, as 0. */
static bool ask_period(uint32_t *z)
{
	char text[8] = "";

	if (!ui_ask("WHICH PERIOD", "Z report number, or Enter for now:", text,
		    sizeof(text), false)) {
		return false;
	}
	*z = 0;
	if (text[0] != '\0' &&
	    pos_parse_decimal(text, 0, 999999, z) != 0) {
		ui_say("Not a number: %s", text);
		return false;
	}
	return true;
}

static void sales_report(bool products)
{
	uint32_t z;
	int rc;

	if (!ask_period(&z)) {
		return;
	}
	ui_busy("Adding up receipts...");
	rc = products ? load_products(z) : load_operators(z);
	if (rc != 0) {
		ui_say_error("No report", rc);
		return;
	}
	ui_paper(products ? "SALES BY PRODUCT" : "SALES BY OPERATOR",
		 products ? print_products : print_operators);
}

/* Newest first: row 0 is the last report made. */
static uint32_t z_count;

static void z_row(int index, int row, enum term_attr attr)
{
	static struct pos_zreport z;
	uint32_t number = z_count - (uint32_t)index;
	char t[POS_TIME_LEN], m[POS_MONEY_LEN];
	int rc = posdb_zreport_get(number, &z);

	if (rc != 0) {
		term_textf(row, 4, 60, attr, "%6u  %s", (unsigned int)number,
			   ui_error(rc));
		return;
	}
	term_textf(row, 4, 50, attr, "%6u  %s  %8u", (unsigned int)number,
		   pos_time_str(t, z.time), (unsigned int)z.totals.n_paid);
	term_right(row, 45, 16, attr, pos_money_str(m, z.totals.total));
}

static void z_reports(void)
{
	struct ui_list l = {
		.title = "Z REPORTS",
		.hints = "Enter show   Esc back",
		.head = "  Number  Closed            Receipts            Sales",
		.empty = "No Z reports yet.",
		.row = z_row,
	};
	struct posdb_period per;

	posdb_period(&per);
	z_count = per.z_number - 1;
	l.count = (int)z_count;
	for (;;) {
		int key = ui_list_key(&l);

		if (key == KEY_ESC) {
			return;
		}
		if (key == KEY_ENTER && l.count > 0) {
			int rc = posdb_zreport_get(z_count - (uint32_t)l.sel,
						   &zrep);

			if (rc != 0) {
				ui_say_error("Cannot show it", rc);
			} else {
				ui_paper("Z REPORT", print_z);
			}
		}
	}
}

static uint32_t r_last;

static void receipt_row(int index, int row, enum term_attr attr)
{
	uint32_t number = r_last - (uint32_t)index;
	char t[POS_TIME_LEN], m[POS_MONEY_LEN];
	int rc = posdb_receipt_get(number, &rcpt);

	if (rc != 0) {
		term_textf(row, 4, 60, attr, "%7u  %s", (unsigned int)number,
			   ui_error(rc));
		return;
	}
	term_textf(row, 4, 44, attr, "%7u  %s  %2u", (unsigned int)number,
		   pos_time_str(t, rcpt.time), rcpt.operator_number);
	term_right(row, 38, 14, attr, pos_money_str(m, rcpt.total));
	term_text(row, 55, 10, attr,
		  rcpt.status == POS_RECEIPT_CANCELLED ? "cancelled"
		  : rcpt.payment == POS_PAY_CARD ? "card" : "cash");
}

static void receipts(void)
{
	struct ui_list l = {
		.title = "RECEIPTS",
		.hints = "Enter show   Esc back",
		.head = "   Number  Time              Op.        Total   "
			"Paid by",
		.empty = "No receipts in this period.",
		.row = receipt_row,
	};
	struct posdb_period per;
	uint32_t z, first;
	int rc;

	if (!ask_period(&z)) {
		return;
	}
	posdb_period(&per);
	if (z == 0 || z == per.z_number) {
		first = per.first_receipt;
		r_last = per.first_receipt + per.n_receipts - 1;
	} else {
		rc = posdb_zreport_get(z, &zrep);
		if (rc == 0 && z < per.oldest_z) {
			rc = -ESTALE;
		}
		if (rc != 0) {
			ui_say_error("Cannot show them", rc);
			return;
		}
		first = zrep.totals.first_number;
		r_last = zrep.totals.last_number;
	}
	l.count = (int)(r_last + 1 - first);
	for (;;) {
		int key = ui_list_key(&l);

		if (key == KEY_ESC) {
			return;
		}
		if (key == KEY_ENTER && l.count > 0) {
			rc = posdb_receipt_get(r_last - (uint32_t)l.sel, &rcpt);
			if (rc != 0) {
				ui_say_error("Cannot show it", rc);
			} else {
				ui_paper("RECEIPT (COPY)", print_receipt);
			}
		}
	}
}

void scr_reports(void)
{
	static const char *const items[] = {
		"My sales",
		"X report (sales so far, VAT)",
		"Z report (close the period)",
		"Sales by product",
		"Sales by operator",
		"Z reports made",
		"Receipts",
	};
	int n = !ui_may(POS_MAY_REPORT_ALL) ? 1 : ARRAY_SIZE(items);

	for (;;) {
		switch (ui_menu("REPORTS", items, n)) {
		case 0:
			x_report(true);
			break;
		case 1:
			x_report(false);
			break;
		case 2:
			close_period();
			break;
		case 3:
			sales_report(true);
			break;
		case 4:
			sales_report(false);
			break;
		case 5:
			z_reports();
			break;
		case 6:
			receipts();
			break;
		default:
			return;
		}
	}
}
