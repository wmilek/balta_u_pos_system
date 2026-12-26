/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "ui.h"

/* The PLUs the list shows, so it can be scrolled both ways and searched. */
static uint16_t found[POS_PLU_MAX];
static char filter[POS_NAME_MAX + 1];

static const char *vat_choice(int slot)
{
	static char s[40];
	const struct pos_vat_rate *r = posdb_vat((uint8_t)slot);
	char rate[12];

	if (!r->active) {
		return NULL;
	}
	pos_vat_rate_str(rate, sizeof(rate), r->kind, r->rate_bp);
	snprintf(s, sizeof(s), "%c  %s  %s", pos_vat_letter((uint8_t)slot),
		 rate, r->label);
	return s;
}

static const char *unit_choice(int i)
{
	return i == POS_UNIT_KG ? "kg" : "piece";
}

static const char *yes_no(int i)
{
	return i != 0 ? "yes" : "no";
}

static bool matches(const struct pos_product *p)
{
	char plu[6];

	if (filter[0] == '\0') {
		return true;
	}
	snprintf(plu, sizeof(plu), "%u", p->plu);
	return pos_text_contains(p->name, filter) || strcmp(plu, filter) == 0 ||
	       (strlen(filter) >= 4 && strstr(p->barcode, filter) != NULL);
}

static int search(void)
{
	struct pos_product p;
	int n = 0, rc;

	ui_busy("Reading products...");
	for (uint16_t plu = 1; (rc = posdb_product_next(plu, &p)) == 0;
	     plu = p.plu + 1) {
		if (matches(&p)) {
			found[n++] = p.plu;
		}
	}
	if (rc != -ENODATA) {
		ui_say_error("Not all products could be read", rc);
	}
	return n;
}

static void product_row(int index, int row, enum term_attr attr)
{
	struct pos_product p;
	char m[POS_MONEY_LEN], rate[12];
	const struct pos_vat_rate *r;

	if (posdb_product_get(found[index], &p) != 0) {
		term_textf(row, 2, 60, attr, "%4u  cannot be read", found[index]);
		return;
	}
	r = posdb_vat(p.vat);
	pos_vat_rate_str(rate, sizeof(rate), r->kind, r->rate_bp);
	term_textf(row, 2, 38, attr, "%4u  %s", p.plu, p.name);
	term_text(row, 41, 15, attr, p.barcode);
	term_right(row, 56, 10, attr, pos_money_str(m, p.price));
	term_textf(row, 66, 3, attr, "%s", p.unit == POS_UNIT_KG ? "/kg" : "");
	term_textf(row, 70, 9, attr, "%c %s%s", pos_vat_letter(p.vat), rate,
		   p.active ? "" : " off");
}

#define HEAD " PLU  Name                             Barcode             " \
	     "  Price    VAT"

/* -- editing -------------------------------------------------------------- */

static struct {
	bool add;
	struct pos_product p;
	char plu[5];
	char price[12];
	char barcode[POS_BARCODE_MAX + 1];
} ed;

enum { F_PLU, F_NAME, F_BARCODE, F_PRICE, F_UNIT, F_VAT, F_ACTIVE, FIELDS };

static const char *product_submit(struct ui_field *f, int *focus)
{
	static char text[80];
	struct pos_product p = ed.p, other;
	uint16_t owner = 0;
	uint32_t v;
	int rc;

	if (ed.add) {
		*focus = F_PLU;
		if (pos_parse_decimal(ed.plu, 0, POS_PLU_MAX, &v) != 0 ||
		    v == 0) {
			return "A PLU is a number from 1 to 9999.";
		}
		p.plu = (uint16_t)v;
		if (posdb_product_get(p.plu, &other) == 0) {
			snprintf(text, sizeof(text), "PLU %u is in use: %s",
				 p.plu, other.name);
			return text;
		}
	}
	if (p.name[0] == '\0') {
		*focus = F_NAME;
		return "Please enter a name.";
	}
	if (pos_parse_decimal(ed.price, 2, POS_PRICE_MAX, &p.price) != 0) {
		*focus = F_PRICE;
		return "Not a price. Example: 12.99";
	}
	strcpy(p.barcode, ed.barcode);
	p.unit = (uint8_t)f[F_UNIT].value;
	p.vat = (uint8_t)f[F_VAT].value;
	p.active = f[F_ACTIVE].value != 0;
	p.changed = ui_now();
	rc = posdb_product_put(&p, &owner);
	if (rc == -EEXIST) {
		*focus = F_BARCODE;
		snprintf(text, sizeof(text), "Product %u has this barcode.",
			 owner);
		return text;
	}
	if (rc != 0) {
		*focus = F_BARCODE;
		return ui_error(rc);
	}
	ui_audit(POSDB_EV_PRODUCT_SAVED, p.plu);
	ed.p = p;
	return NULL;
}

/* The first PLU that is free. */
static uint16_t free_plu(void)
{
	struct pos_product p;
	uint16_t plu = 1;

	while (plu <= POS_PLU_MAX && posdb_product_next(plu, &p) == 0 &&
	       p.plu == plu) {
		plu++;
	}
	return plu <= POS_PLU_MAX ? plu : 0;
}

/* Edit @p plu, or add a product if it is 0. */
static bool edit(uint16_t plu, const char *barcode)
{
	struct ui_field f[FIELDS] = {
		[F_PLU] = { "PLU", plu == 0 ? UI_TEXT : UI_INFO, ed.plu,
			    sizeof(ed.plu) },
		[F_NAME] = { "Name", UI_TEXT, ed.p.name, sizeof(ed.p.name) },
		[F_BARCODE] = { "Barcode (or scan)", UI_TEXT, ed.barcode,
				sizeof(ed.barcode), .scan = true },
		[F_PRICE] = { "Price with VAT", UI_TEXT, ed.price,
			      sizeof(ed.price) },
		[F_UNIT] = { "Sold by", UI_CHOICE, .choice = unit_choice,
			     .n_choices = POS_UNITS },
		[F_VAT] = { "VAT rate", UI_CHOICE, .choice = vat_choice,
			    .n_choices = POS_VAT_SLOTS },
		[F_ACTIVE] = { "For sale", UI_CHOICE, .choice = yes_no,
			       .n_choices = 2 },
	};
	char m[POS_MONEY_LEN];
	int rc;

	memset(&ed, 0, sizeof(ed));
	ed.add = plu == 0;
	if (ed.add) {
		plu = free_plu();
		ed.p.active = true;
		strcpy(ed.barcode, barcode);
		while (ed.p.vat < POS_VAT_SLOTS - 1 &&
		       !posdb_vat(ed.p.vat)->active) {
			ed.p.vat++;
		}
		if (vat_choice(ed.p.vat) == NULL) {
			ui_say("There is no active VAT rate.");
			return false;
		}
	} else {
		rc = posdb_product_get(plu, &ed.p);
		if (rc != 0) {
			ui_say_error("Cannot read the product", rc);
			return false;
		}
		strcpy(ed.barcode, ed.p.barcode);
		snprintf(ed.price, sizeof(ed.price), "%s",
			 pos_money_str(m, ed.p.price));
	}
	if (plu != 0) {
		snprintf(ed.plu, sizeof(ed.plu), "%u", plu % 10000u);
	}
	f[F_UNIT].value = ed.p.unit;
	f[F_VAT].value = ed.p.vat;
	f[F_ACTIVE].value = ed.p.active;
	if (!ui_form(ed.add ? "NEW PRODUCT" : "EDIT PRODUCT", f, FIELDS,
		     product_submit)) {
		return false;
	}
	ui_say("Saved: %u %s", ed.p.plu, ed.p.name);
	return true;
}

static void delete(uint16_t plu)
{
	struct pos_product p;
	int rc = posdb_product_get(plu, &p);

	if (rc == 0) {
		if (!ui_confirm("Delete %u %s?", p.plu, p.name)) {
			return;
		}
		rc = posdb_product_delete(plu);
	}
	if (rc != 0) {
		ui_say_error("Not deleted", rc);
		return;
	}
	ui_audit(POSDB_EV_PRODUCT_DELETED, plu);
	ui_say("Deleted: %u %s", p.plu, p.name);
}

static void select_plu(struct ui_list *l, uint16_t plu)
{
	for (int i = 0; i < l->count; i++) {
		if (found[i] == plu) {
			l->sel = i;
		}
	}
}

void scr_products(void)
{
	struct ui_list l = {
		.title = "PRODUCTS",
		.hints = "A add   Enter edit   D delete   / search   "
			 "scan to find   Esc back",
		.head = HEAD,
		.empty = "No products. A adds one, L loads some for a "
			 "demonstration.",
		.row = product_row,
	};
	struct pos_product p;
	int rc;

	filter[0] = '\0';
	l.count = search();
	for (;;) {
		int key;

		if (filter[0] != '\0') {
			l.title = "PRODUCTS - FOUND";
			l.empty = "Nothing found. Esc shows all products.";
		} else {
			l.title = "PRODUCTS";
			l.empty = "No products. A adds one, L loads some for a "
				  "demonstration.";
		}
		key = ui_list_key(&l);
		switch (key) {
		case KEY_ESC:
			if (filter[0] == '\0') {
				return;
			}
			filter[0] = '\0';
			l.count = search();
			break;
		case '/':
			if (ui_ask("SEARCH", "Name, PLU or barcode:", filter,
				   sizeof(filter), true)) {
				l.count = search();
				l.sel = 0;
			}
			break;
		case 'a':
		case 'A':
			if (edit(0, "")) {
				filter[0] = '\0';
				l.count = search();
				select_plu(&l, ed.p.plu);
			}
			break;
		case KEY_ENTER:
		case 'e':
		case 'E':
			if (l.count > 0) {
				(void)edit(found[l.sel], "");
			}
			break;
		case 'd':
		case 'D':
		case KEY_DEL:
			if (l.count > 0) {
				delete(found[l.sel]);
				l.count = search();
			}
			break;
		case 'l':
		case 'L':
			if (l.count > 0 || filter[0] != '\0') {
				break;
			}
			ui_busy("Loading...");
			rc = demo_load();
			if (rc < 0) {
				ui_say_error("Not loaded", rc);
			} else {
				ui_say("%d products added.", rc);
			}
			l.count = search();
			break;
		case KEY_SCAN:
			rc = posdb_product_by_barcode(ui_scan(), &p);
			if (rc == 0) {
				filter[0] = '\0';
				l.count = search();
				select_plu(&l, p.plu);
			} else if (rc != -ENOENT) {
				ui_say_error(ui_scan(), rc);
			} else if (ui_confirm("%s is new. Add a product?",
					      ui_scan()) &&
				   edit(0, ui_scan())) {
				filter[0] = '\0';
				l.count = search();
				select_plu(&l, ed.p.plu);
			}
			break;
		default:
			break;
		}
	}
}

uint16_t scr_pick_product(void)
{
	struct ui_list l = {
		.title = "CHOOSE A PRODUCT",
		.hints = "Enter choose   Esc back",
		.head = HEAD,
		.empty = "Nothing found.",
		.row = product_row,
	};

	filter[0] = '\0';
	if (!ui_ask("SEARCH", "Name, or Enter for all:", filter, sizeof(filter),
		    false)) {
		return 0;
	}
	l.count = search();
	for (;;) {
		int key = ui_list_key(&l);

		if (key == KEY_ESC) {
			return 0;
		}
		if (key == KEY_ENTER && l.count > 0) {
			return found[l.sel];
		}
	}
}
