/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * VAT arithmetic (DESIGN.md section 5).
 */

#include <errno.h>
#include <stdio.h>

#include "pos.h"

uint64_t pos_vat_of_gross(uint64_t gross, uint16_t rate_bp)
{
	uint64_t div = 10000u + rate_bp;

	return (gross * rate_bp + div / 2) / div;
}

int pos_vat_rate_check(const struct pos_vat_rate *r)
{
	bool untaxed = r->kind == POS_VAT_ZERO || r->kind == POS_VAT_EXEMPT;

	if (r->kind >= POS_VAT_KINDS || r->rate_bp > 10000 ||
	    untaxed != (r->rate_bp == 0) || !pos_text_valid(r->label)) {
		return -EINVAL;
	}
	return 0;
}

const char *pos_vat_kind_str(uint8_t kind)
{
	static const char *const str[POS_VAT_KINDS] = {
		[POS_VAT_STANDARD]      = "standard",
		[POS_VAT_REDUCED]       = "reduced",
		[POS_VAT_SUPER_REDUCED] = "super-reduced",
		[POS_VAT_ZERO]          = "zero-rated",
		[POS_VAT_EXEMPT]        = "exempt",
	};

	return kind < POS_VAT_KINDS ? str[kind] : "?";
}

void pos_vat_rate_str(char *buf, size_t sz, uint8_t kind, uint16_t rate_bp)
{
	unsigned int whole = rate_bp / 100, frac = rate_bp % 100;

	if (kind == POS_VAT_EXEMPT) {
		snprintf(buf, sz, "exempt");
	} else if (frac == 0) {
		snprintf(buf, sz, "%u%%", whole);
	} else if (frac % 10 == 0) {
		snprintf(buf, sz, "%u.%u%%", whole, frac / 10);
	} else {
		snprintf(buf, sz, "%u.%02u%%", whole, frac);
	}
}
