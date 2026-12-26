/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Receipts and reports as lines of POS_PAPER_COLS characters. UTF-8 names are
 * padded by characters, not bytes, so columns stay straight.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "pos.h"

#define LINE_BYTES (POS_PAPER_COLS * 4 + 1)

static bool wanted(struct pos_paper *p)
{
	return p->wanted == NULL || p->wanted(p);
}

/* @p left cut to what @p right leaves, then @p right at the margin. */
static void row(struct pos_paper *p, const char *left, const char *right)
{
	char buf[LINE_BYTES + 1];
	size_t rw = pos_text_width(right);
	size_t room = rw < POS_PAPER_COLS ? POS_PAPER_COLS - rw : 0;
	size_t lb, lw, rb = pos_text_prefix(right, POS_PAPER_COLS);

	if (rw > 0 && room > 0) {
		room--;                 /* at least one space between */
	}
	lb = pos_text_prefix(left, room);
	memcpy(buf, left, lb);
	buf[lb] = '\0';
	if (rb > 0) {
		lw = pos_text_width(buf);
		while (lw + rw < POS_PAPER_COLS) {
			buf[lb++] = ' ';
			lw++;
		}
		memcpy(buf + lb, right, rb);
		buf[lb + rb] = '\0';
	}
	p->line(p, buf);
}

static void centered(struct pos_paper *p, const char *s)
{
	char buf[LINE_BYTES];
	size_t w = pos_text_width(s);
	size_t pad = w < POS_PAPER_COLS ? (POS_PAPER_COLS - w) / 2 : 0;
	size_t n = pos_text_prefix(s, POS_PAPER_COLS);

	memset(buf, ' ', pad);
	memcpy(buf + pad, s, n);
	buf[pad + n] = '\0';
	p->line(p, buf);
}

static void rule(struct pos_paper *p, char c)
{
	char buf[POS_PAPER_COLS + 1];

	memset(buf, c, POS_PAPER_COLS);
	buf[POS_PAPER_COLS] = '\0';
	p->line(p, buf);
}

static void money(struct pos_paper *p, const char *left, uint64_t cents)
{
	char m[POS_MONEY_LEN];

	row(p, left, pos_money_str(m, cents));
}

static void header(struct pos_paper *p, const struct pos_shop *shop)
{
	for (int i = 0; i < POS_HEADER_LINES; i++) {
		if (shop->header[i][0] != '\0') {
			centered(p, shop->header[i]);
		}
	}
	rule(p, '-');
}

static void vat_rows(struct pos_paper *p, const struct pos_vat_row *vat)
{
	char buf[POS_PAPER_COLS + 24], rate[12];
	char net[POS_MONEY_LEN], tax[POS_MONEY_LEN], gross[POS_MONEY_LEN];
	uint64_t n = 0, v = 0, g = 0;

	snprintf(buf, sizeof(buf), "%-9s %9s %9s %10s", "VAT", "net", "VAT",
		 "gross");
	p->line(p, buf);
	for (int i = 0; i < POS_VAT_SLOTS; i++) {
		if (!vat[i].used) {
			continue;
		}
		pos_vat_rate_str(rate, sizeof(rate), vat[i].kind,
				 vat[i].rate_bp);
		snprintf(buf, sizeof(buf), "%c %-7s %9s %9s %10s",
			 pos_vat_letter(i), rate,
			 pos_money_str(net, vat[i].net),
			 pos_money_str(tax, vat[i].vat),
			 pos_money_str(gross, vat[i].gross));
		p->line(p, buf);
		n += vat[i].net;
		v += vat[i].vat;
		g += vat[i].gross;
	}
	snprintf(buf, sizeof(buf), "%-9s %9s %9s %10s", "sum",
		 pos_money_str(net, n), pos_money_str(tax, v),
		 pos_money_str(gross, g));
	p->line(p, buf);
}

void pos_print_receipt(struct pos_paper *p, const struct pos_shop *shop,
		       const struct pos_receipt *r)
{
	char left[LINE_BYTES], right[32], q[POS_QTY_LEN], m[POS_MONEY_LEN];
	char t[POS_TIME_LEN];

	header(p, shop);
	snprintf(left, sizeof(left), "Receipt %u", (unsigned int)r->number);
	row(p, left, pos_time_str(t, r->time));
	snprintf(left, sizeof(left), "Operator %u", r->operator_number);
	row(p, left, "");
	rule(p, '-');

	for (uint8_t i = 0; i < r->n_lines; i++) {
		const struct pos_line *l = &r->line[i];

		row(p, l->name, l->voided ? "VOIDED" : "");
		snprintf(left, sizeof(left), "  %s %sx %s",
			 pos_qty_str(q, l->qty, l->unit),
			 l->unit == POS_UNIT_KG ? "kg " : "",
			 pos_money_str(m, l->price));
		if (l->voided) {
			row(p, left, "-");
			continue;
		}
		snprintf(right, sizeof(right), "%s %c",
			 pos_money_str(m, l->total), pos_vat_letter(l->vat));
		row(p, left, right);
	}
	rule(p, '-');

	if (r->status == POS_RECEIPT_CANCELLED) {
		money(p, "Total", r->total);
		centered(p, "*** CANCELLED ***");
		return;
	}
	vat_rows(p, r->vat);
	rule(p, '=');
	snprintf(right, sizeof(right), "%s %s", shop->currency,
		 pos_money_str(m, r->total));
	row(p, "TOTAL", right);
	if (r->payment == POS_PAY_CARD) {
		money(p, "Card", r->tendered);
	} else {
		money(p, "Cash", r->tendered);
		money(p, "Change", r->change);
	}
	rule(p, '-');
	centered(p, "Demonstration - not a fiscal receipt");
}

void pos_print_totals(struct pos_paper *p, const struct pos_shop *shop,
		      const char *title, uint32_t number, uint32_t time,
		      uint8_t operator_number, const struct pos_totals *t)
{
	char left[48], right[32], ts[POS_TIME_LEN];

	header(p, shop);
	if (number != 0) {
		snprintf(left, sizeof(left), "%s %u", title,
			 (unsigned int)number);
	} else {
		snprintf(left, sizeof(left), "%s", title);
	}
	row(p, left, pos_time_str(ts, time));
	snprintf(left, sizeof(left), "Operator %u", operator_number);
	row(p, left, "");
	rule(p, '-');

	if (t->n_paid + t->n_cancelled == 0) {
		row(p, "No receipts", "");
	} else {
		snprintf(right, sizeof(right), "%u - %u",
			 (unsigned int)t->first_number,
			 (unsigned int)t->last_number);
		row(p, "Receipts", right);
		row(p, "From", pos_time_str(ts, t->first_time));
		row(p, "To", pos_time_str(ts, t->last_time));
	}
	snprintf(right, sizeof(right), "%u", (unsigned int)t->n_paid);
	row(p, "Paid", right);
	snprintf(right, sizeof(right), "%u", (unsigned int)t->n_cancelled);
	row(p, "Cancelled", right);
	money(p, "Value of cancelled receipts", t->cancelled);
	rule(p, '-');
	vat_rows(p, t->vat);
	rule(p, '-');
	money(p, "Cash", t->cash);
	money(p, "Card", t->card);
	rule(p, '=');
	snprintf(left, sizeof(left), "SALES %s", shop->currency);
	money(p, left, t->total);
}

void pos_print_by_product(struct pos_paper *p, const struct pos_shop *shop,
			  const char *subtitle,
			  const struct pos_sales_by_product *s,
			  pos_name_fn name)
{
	char left[LINE_BYTES], right[48], m[POS_MONEY_LEN];
	uint64_t total = s->other;

	header(p, shop);
	row(p, "SALES BY PRODUCT", subtitle);
	rule(p, '-');
	for (uint16_t i = 0; i < s->n; i++) {
		const struct pos_product_sales *ps = &s->row[i];

		total += ps->total;
		if (!wanted(p)) {
			/* Skips the name lookup, which reads flash. */
			p->line(p, "");
			p->line(p, "");
			continue;
		}
		snprintf(left, sizeof(left), "%04u %s", ps->plu, name(ps->plu));
		row(p, left, "");
		snprintf(left, sizeof(left), "     %llu.%03u",
			 (unsigned long long)(ps->qty / POS_QTY_ONE),
			 (unsigned int)(ps->qty % POS_QTY_ONE));
		snprintf(right, sizeof(right), "%s", pos_money_str(m, ps->total));
		row(p, left, right);
	}
	if (s->other != 0) {
		money(p, "Other products", s->other);
	}
	rule(p, '=');
	money(p, "TOTAL", total);
}

void pos_print_by_operator(struct pos_paper *p, const struct pos_shop *shop,
			   const char *subtitle,
			   const struct pos_sales_by_operator *s,
			   pos_name_fn name)
{
	char left[LINE_BYTES];
	uint64_t total = 0;

	header(p, shop);
	row(p, "SALES BY OPERATOR", subtitle);
	rule(p, '-');
	for (int i = 0; i <= (int)POS_OPERATOR_MAX; i++) {
		const struct pos_operator_sales *op = &s->op[i];

		if (op->n_paid + op->n_cancelled == 0) {
			continue;
		}
		total += op->total;
		snprintf(left, sizeof(left), "%02d %s", i, name((uint16_t)i));
		row(p, left, "");
		snprintf(left, sizeof(left), "   %u paid, %u cancelled",
			 (unsigned int)op->n_paid,
			 (unsigned int)op->n_cancelled);
		money(p, left, op->total);
	}
	rule(p, '=');
	money(p, "TOTAL", total);
}
