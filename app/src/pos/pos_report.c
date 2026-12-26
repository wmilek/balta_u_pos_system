/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Adding receipts up into reports. Cancelled receipts are counted and their
 * value shown, but they are not sales.
 */

#include <string.h>

#include "pos.h"

void pos_totals_add(struct pos_totals *t, const struct pos_receipt *r)
{
	if (t->n_paid + t->n_cancelled == 0) {
		t->first_number = r->number;
		t->first_time = r->time;
	}
	t->last_number = r->number;
	t->last_time = r->time;

	if (r->status != POS_RECEIPT_PAID) {
		t->n_cancelled++;
		t->cancelled += r->total;
		return;
	}
	t->n_paid++;
	t->total += r->total;
	if (r->payment == POS_PAY_CARD) {
		t->card += r->total;
	} else {
		t->cash += r->total;
	}
	/* The receipts' own VAT is added up, not worked out again, so a report
	 * always equals the sum of its receipts. */
	for (int i = 0; i < POS_VAT_SLOTS; i++) {
		const struct pos_vat_row *from = &r->vat[i];
		struct pos_vat_row *to = &t->vat[i];

		if (!from->used) {
			continue;
		}
		to->used = true;
		to->kind = from->kind;
		to->rate_bp = from->rate_bp;
		to->gross += from->gross;
		to->net += from->net;
		to->vat += from->vat;
	}
}

static struct pos_product_sales *row_of(struct pos_sales_by_product *s,
					uint16_t plu)
{
	uint16_t lo = 0, hi = s->n;

	while (lo < hi) {
		uint16_t mid = (lo + hi) / 2;

		if (s->row[mid].plu < plu) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	if (lo < s->n && s->row[lo].plu == plu) {
		return &s->row[lo];
	}
	if (s->n == POS_SALES_PRODUCTS) {
		return NULL;
	}
	memmove(&s->row[lo + 1], &s->row[lo], (s->n - lo) * sizeof(s->row[0]));
	s->n++;
	s->row[lo] = (struct pos_product_sales){ .plu = plu };
	return &s->row[lo];
}

void pos_sales_by_product_add(struct pos_sales_by_product *s,
			      const struct pos_receipt *r)
{
	if (r->status != POS_RECEIPT_PAID) {
		return;
	}
	for (uint8_t i = 0; i < r->n_lines; i++) {
		const struct pos_line *l = &r->line[i];
		struct pos_product_sales *row;

		if (l->voided) {
			continue;
		}
		row = row_of(s, l->plu);
		if (row == NULL) {
			s->other += l->total;
			continue;
		}
		row->qty += l->qty;
		row->total += l->total;
	}
}

void pos_sales_by_operator_add(struct pos_sales_by_operator *s,
			       const struct pos_receipt *r)
{
	struct pos_operator_sales *op;

	if (r->operator_number > POS_OPERATOR_MAX) {
		return;
	}
	op = &s->op[r->operator_number];
	if (r->status == POS_RECEIPT_PAID) {
		op->n_paid++;
		op->total += r->total;
	} else {
		op->n_cancelled++;
	}
}
