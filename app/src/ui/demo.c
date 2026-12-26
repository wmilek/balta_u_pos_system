/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Something to sell in a demonstration. The barcodes are in the range 20 to
 * 29, which GS1 leaves to shops for their own use, so they are no real
 * products'.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "ui.h"

static const struct {
	uint16_t plu;
	const char *name;
	const char *barcode;
	uint32_t price;
	uint8_t kind;           /* of VAT; the first active rate of the kind */
	uint8_t unit;
} demo[] = {
	{ 1, "Woda mineralna 1.5 l", "2000000000015", 249, POS_VAT_STANDARD },
	{ 2, "Kawa mielona 250 g", "2000000000022", 1899, POS_VAT_STANDARD },
	{ 3, "Czekolada mleczna 100 g", "2000000000039", 649, POS_VAT_STANDARD },
	{ 4, "Mydło w płynie 500 ml", "2000000000046", 899, POS_VAT_STANDARD },
	{ 5, "Baterie AA 4 szt.", "2000000000053", 1499, POS_VAT_STANDARD },
	{ 6, "Lek przeciwbólowy", "2000000000060", 1250, POS_VAT_REDUCED },
	{ 10, "Chleb żytni", "2000000000107", 599, POS_VAT_SUPER_REDUCED },
	{ 11, "Mleko 2% 1 l", "2000000000114", 379, POS_VAT_SUPER_REDUCED },
	{ 12, "Masło 200 g", "2000000000121", 799, POS_VAT_SUPER_REDUCED },
	{ 13, "Książka kucharska", "2000000000138", 4990, POS_VAT_SUPER_REDUCED },
	{ 20, "Jabłka", "", 399, POS_VAT_SUPER_REDUCED, POS_UNIT_KG },
	{ 21, "Ser żółty", "", 3999, POS_VAT_SUPER_REDUCED, POS_UNIT_KG },
	{ 30, "Znaczek pocztowy", "", 490, POS_VAT_EXEMPT },
};

static const struct {
	uint8_t number;
	const char *name;
	uint8_t role;
	const char *pin;
} staff[] = {
	{ 2, "Kierownik", POS_ROLE_MANAGER, "2222" },
	{ 3, "Kasjer", POS_ROLE_CASHIER, "3333" },
};

/* The first active rate of a kind, or the first active one at all: Germany,
 * for one, has no super-reduced rate. */
static int rate_of(uint8_t kind)
{
	int any = -EINVAL;

	for (int i = POS_VAT_SLOTS - 1; i >= 0; i--) {
		if (posdb_vat(i)->active) {
			any = i;
		}
	}
	for (int i = 0; i < POS_VAT_SLOTS; i++) {
		if (posdb_vat(i)->active && posdb_vat(i)->kind == kind) {
			return i;
		}
	}
	return any;
}

int demo_load(void)
{
	int added = 0;

	for (size_t i = 0; i < ARRAY_SIZE(demo); i++) {
		struct pos_product p;
		int rc = posdb_product_get(demo[i].plu, &p);
		int vat = rate_of(demo[i].kind);

		if (rc == 0) {
			continue;
		}
		if (rc != -ENOENT || vat < 0) {
			return rc != -ENOENT ? rc : vat;
		}
		p = (struct pos_product){
			.plu = demo[i].plu, .price = demo[i].price,
			.vat = (uint8_t)vat, .unit = demo[i].unit,
			.active = true, .changed = ui_now(),
		};
		strncpy(p.name, demo[i].name, sizeof(p.name) - 1);
		strncpy(p.barcode, demo[i].barcode, sizeof(p.barcode) - 1);
		rc = posdb_product_put(&p, NULL);
		if (rc == -EEXIST) {
			continue;
		}
		if (rc != 0) {
			return rc;
		}
		added++;
	}
	for (size_t i = 0; i < ARRAY_SIZE(staff); i++) {
		struct pos_operator op;
		int rc = posdb_operator_get(staff[i].number, &op);

		if (rc == 0) {
			continue;
		}
		op = (struct pos_operator){
			.number = staff[i].number, .role = staff[i].role,
			.must_change_pin = true, .active = true,
		};
		strncpy(op.name, staff[i].name, sizeof(op.name) - 1);
		rc = pos_pin_set(&op, staff[i].pin);
		if (rc == 0) {
			rc = posdb_operator_put(&op);
		}
		if (rc != 0) {
			return rc;
		}
	}
	return added;
}
