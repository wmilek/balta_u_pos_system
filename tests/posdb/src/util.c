/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include <app/lib/blob_db.h>
#include <app/lib/containers/seq.h>

#include "util.h"

struct pos_receipt sale;

void fresh_store(void)
{
	posdb_close();
	container_test_cut_after = -1;
	container_test_cut_fired = false;
	zassert_ok(posdb_format());
	zassert_ok(posdb_open());
}

void reopen(void)
{
	posdb_close();
	zassert_ok(posdb_open());
}

struct pos_product make_product(uint16_t plu, const char *barcode,
				uint32_t price)
{
	struct pos_product p = {
		.plu = plu, .price = price, .vat = plu % 5, .active = true,
		.changed = 1000u + plu,
	};

	snprintf(p.name, sizeof(p.name), "Product %u", plu);
	strcpy(p.barcode, barcode);
	return p;
}

void put_product(uint16_t plu, const char *barcode, uint32_t price)
{
	struct pos_product p = make_product(plu, barcode, price);

	zassert_ok(posdb_product_put(&p, NULL), "PLU %u", plu);
}

const char *make_ean(uint32_t n)
{
	static char s[14];
	int sum = 0;

	snprintf(s, sizeof(s), "590%09u", (unsigned int)n);
	for (int i = 0; i < 12; i++) {
		sum += (s[i] - '0') * (i % 2 ? 3 : 1);
	}
	s[12] = (char)('0' + (10 - sum % 10) % 10);
	s[13] = '\0';
	return s;
}

void make_sale(uint8_t lines, uint32_t time)
{
	pos_cart_reset(&sale, 1);
	for (uint8_t i = 1; i <= lines; i++) {
		struct pos_product p = make_product(i, "", 100u * i + 99u);

		zassert_ok(pos_cart_add(&sale, &p, posdb_vat(p.vat), 1000));
	}
	zassert_ok(pos_cart_pay(&sale, time % 2 ? POS_PAY_CARD : POS_PAY_CASH,
				sale.total, time));
}

int add_sale(uint8_t lines, uint32_t time)
{
	make_sale(lines, time);
	return posdb_receipt_add(&sale);
}
