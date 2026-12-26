/*
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef UTIL_H_
#define UTIL_H_

#include <zephyr/ztest.h>

#include "pos.h"
#include "posdb.h"

extern struct pos_receipt sale;

/** Blank flash, then a new store. */
void fresh_store(void);
void reopen(void);

struct pos_product make_product(uint16_t plu, const char *barcode,
				uint32_t price);
void put_product(uint16_t plu, const char *barcode, uint32_t price);

/** A 13-digit EAN with a right check digit, one per @p n. */
const char *make_ean(uint32_t n);

/** Put @p lines of PLU 1, 2, ... in `sale` and pay it. */
void make_sale(uint8_t lines, uint32_t time);
int add_sale(uint8_t lines, uint32_t time);

#endif /* UTIL_H_ */
