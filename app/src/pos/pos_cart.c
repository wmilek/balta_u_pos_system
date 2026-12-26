/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * The receipt being sold.
 */

#include <errno.h>
#include <string.h>

#include "pos.h"

/* VAT is worked out once per rate on the receipt's total, not per line, so
 * rounding does not add up over many lines. */
static void recalculate(struct pos_receipt *r)
{
	memset(r->vat, 0, sizeof(r->vat));
	r->total = 0;

	for (uint8_t i = 0; i < r->n_lines; i++) {
		const struct pos_line *l = &r->line[i];
		struct pos_vat_row *row = &r->vat[l->vat];

		if (l->voided) {
			continue;
		}
		row->used = true;
		row->kind = l->vat_kind;
		row->rate_bp = l->rate_bp;
		row->gross += l->total;
		r->total += l->total;
	}
	for (int i = 0; i < POS_VAT_SLOTS; i++) {
		struct pos_vat_row *row = &r->vat[i];

		row->vat = pos_vat_of_gross(row->gross, row->rate_bp);
		row->net = row->gross - row->vat;
	}
}

void pos_cart_reset(struct pos_receipt *r, uint8_t operator_number)
{
	memset(r, 0, sizeof(*r));
	r->operator_number = operator_number;
}

int pos_cart_add(struct pos_receipt *r, const struct pos_product *p,
		 const struct pos_vat_rate *rate, uint32_t qty)
{
	struct pos_line *l = NULL;
	uint32_t old_total = 0;
	uint64_t total;

	if (qty == 0 || qty > POS_QTY_MAX || p->vat >= POS_VAT_SLOTS ||
	    (p->unit == POS_UNIT_PIECE && qty % POS_QTY_ONE != 0)) {
		return -EINVAL;
	}
	if (!p->active || !rate->active) {
		return -EACCES;
	}

	/* The product's line, unless its data was edited since. */
	for (uint8_t i = 0; i < r->n_lines; i++) {
		struct pos_line *have = &r->line[i];

		if (!have->voided && have->plu == p->plu &&
		    have->price == p->price && have->vat == p->vat &&
		    have->rate_bp == rate->rate_bp && have->unit == p->unit) {
			l = have;
			break;
		}
	}
	if (l != NULL) {
		old_total = l->total;
		qty += l->qty;
		if (qty > POS_QTY_MAX) {
			return -EOVERFLOW;
		}
	} else if (r->n_lines == POS_LINES_MAX) {
		return -ENOSPC;
	}

	total = ((uint64_t)p->price * qty + POS_QTY_ONE / 2) / POS_QTY_ONE;
	if (total + r->total - old_total > POS_TOTAL_MAX) {
		return -EOVERFLOW;
	}

	if (l == NULL) {
		l = &r->line[r->n_lines++];
		*l = (struct pos_line){
			.plu = p->plu,
			.price = p->price,
			.rate_bp = rate->rate_bp,
			.vat = p->vat,
			.vat_kind = rate->kind,
			.unit = p->unit,
		};
		strncpy(l->name, p->name, POS_NAME_MAX);
	}
	l->qty = qty;
	l->total = (uint32_t)total;
	recalculate(r);
	return 0;
}

int pos_cart_void(struct pos_receipt *r, uint8_t index)
{
	if (index >= r->n_lines) {
		return -EINVAL;
	}
	if (r->line[index].voided) {
		return -EALREADY;
	}
	r->line[index].voided = true;
	recalculate(r);
	return 0;
}

uint8_t pos_cart_live_lines(const struct pos_receipt *r)
{
	uint8_t n = 0;

	for (uint8_t i = 0; i < r->n_lines; i++) {
		n += r->line[i].voided ? 0 : 1;
	}
	return n;
}

int pos_cart_pay(struct pos_receipt *r, enum pos_payment how,
		 uint32_t tendered, uint32_t time)
{
	if (pos_cart_live_lines(r) == 0) {
		return -EINVAL;
	}
	switch (how) {
	case POS_PAY_CASH:
		if (tendered < r->total) {
			return -EINVAL;
		}
		break;
	case POS_PAY_CARD:
		tendered = r->total;
		break;
	default:
		return -EINVAL;
	}
	r->status = POS_RECEIPT_PAID;
	r->payment = how;
	r->tendered = tendered;
	r->change = tendered - r->total;
	r->time = time;
	return 0;
}

void pos_cart_cancel(struct pos_receipt *r, uint32_t time)
{
	r->status = POS_RECEIPT_CANCELLED;
	r->payment = POS_PAY_NONE;
	r->tendered = 0;
	r->change = 0;
	r->time = time;
}
