/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Selling. The input line takes a PLU or a barcode, with a quantity in front
 * if it is not one: 3*17, 0.255*4. A scanner that works as a keyboard types
 * into the same line.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "ui.h"

#define ROWS 15

static struct pos_receipt cart;
static char input[POS_BARCODE_MAX + 12];

static void print_cart(struct pos_paper *p)
{
	pos_print_receipt(p, posdb_shop(), &cart);
}

static void draw(void)
{
	char m[POS_MONEY_LEN], q[POS_QTY_LEN];
	int first = MAX((int)cart.n_lines - ROWS, 0);

	ui_frame("SALE", input[0] == '\0'
		? "[qty*]code Enter   / search   - void line   "
		  "Enter pay   Esc cancel"
		: "Enter add   Esc clear");
	term_text(3, 2, 78, TERM_BOLD, "  #  PLU  Name");
	term_right(3, 43, 9, TERM_BOLD, "Qty");
	term_right(3, 53, 10, TERM_BOLD, "Price");
	term_right(3, 64, 12, TERM_BOLD, "Total");
	term_text(3, 77, 4, TERM_BOLD, "VAT");
	for (int i = first; i < cart.n_lines; i++) {
		const struct pos_line *l = &cart.line[i];
		int row = 4 + i - first;
		enum term_attr a = l->voided ? TERM_DIM : TERM_NORMAL;

		term_textf(row, 2, 41, a, "%3d %4u  %s", i + 1, l->plu, l->name);
		term_right(row, 43, 9, a, pos_qty_str(q, l->qty, l->unit));
		term_right(row, 53, 10, a, pos_money_str(m, l->price));
		term_right(row, 64, 12, a, l->voided ? "VOIDED"
						     : pos_money_str(m, l->total));
		term_textf(row, 78, 1, a, "%c", pos_vat_letter(l->vat));
	}
	if (cart.n_lines == 0) {
		term_text(6, 8, 60, TERM_NORMAL, "Scan or type the first item.");
	}
	term_text(20, 53, 11, TERM_BOLD, "TOTAL");
	term_textf(20, 59, 4, TERM_NORMAL, "%s", posdb_shop()->currency);
	term_right(20, 64, 12, TERM_BOLD_REVERSE, pos_money_str(m, cart.total));
	term_text(20, 2, 6, TERM_NORMAL, "Item");
	term_text(20, 8, 34, TERM_REVERSE, input);
	term_cursor(20, 8 + (int)strlen(input));
}

static void add_product(const struct pos_product *p, uint32_t qty)
{
	char m[POS_MONEY_LEN];
	char text[12] = "";
	int rc;

	/* A period that is full must not take a receipt half-way. */
	rc = cart.n_lines == 0 ? posdb_receipt_check() : 0;
	if (rc != 0) {
		ui_say_error("No sale now", rc);
		return;
	}
	if (qty == 0) {
		qty = POS_QTY_ONE;
		if (p->unit == POS_UNIT_KG) {
			if (!ui_ask(p->name, "Weight in kg:", text,
				    sizeof(text), false)) {
				return;
			}
			if (pos_parse_decimal(text, 3, POS_QTY_MAX, &qty) != 0 ||
			    qty == 0) {
				ui_say("Not a weight: %s", text);
				return;
			}
		}
	}
	rc = pos_cart_add(&cart, p, posdb_vat(p->vat), qty);
	switch (rc) {
	case 0:
		ui_say("%s  %s", p->name, pos_money_str(m, p->price));
		break;
	case -EACCES:
		ui_say("%s is not for sale.", p->name);
		break;
	case -ENOSPC:
		ui_say("A receipt has %d lines at most. Finish this one first.",
		       POS_LINES_MAX);
		break;
	case -EOVERFLOW:
		ui_say("The amount is too large.");
		break;
	default:
		ui_say("%s is sold by the piece.", p->name);
		break;
	}
}

/* The quantity in front of a '*' in the input line, 0 if there is none.
 * @p code is what follows it. */
static int input_quantity(const char **code, uint32_t *qty)
{
	char text[sizeof(input)];
	const char *star = strchr(input, '*');

	*code = input;
	*qty = 0;
	if (star == NULL) {
		return 0;
	}
	memcpy(text, input, star - input);
	text[star - input] = '\0';
	*code = star + 1;
	if (pos_parse_decimal(text, 3, POS_QTY_MAX, qty) != 0 || *qty == 0) {
		ui_say("Not a quantity: %s", text);
		return -EINVAL;
	}
	return 0;
}

static void add_code(const char *code, uint32_t qty, bool plu_first)
{
	struct pos_product p;
	uint32_t plu;
	int rc = -ENOENT;

	if (plu_first && strlen(code) <= 4 &&
	    pos_parse_decimal(code, 0, POS_PLU_MAX, &plu) == 0) {
		rc = posdb_product_get((uint16_t)plu, &p);
	}
	if (rc == -ENOENT) {
		rc = posdb_product_by_barcode(code, &p);
	}
	if (rc == 0) {
		add_product(&p, qty);
	} else if (rc == -ENOENT) {
		ui_say("No product %s.", code);
	} else {
		ui_say_error(code, rc);
	}
}

static void void_line(void)
{
	char text[4] = "";
	uint32_t n;

	for (int i = cart.n_lines; i > 0; i--) {
		if (!cart.line[i - 1].voided) {
			snprintf(text, sizeof(text), "%d", i);
			break;
		}
	}
	if (text[0] == '\0') {
		ui_say("Nothing to void.");
		return;
	}
	if (!ui_ask("VOID A LINE", "Line number:", text, sizeof(text), false)) {
		return;
	}
	if (pos_parse_decimal(text, 0, POS_LINES_MAX, &n) != 0 || n == 0 ||
	    pos_cart_void(&cart, (uint8_t)(n - 1)) != 0) {
		ui_say("No line %s to void.", text);
	}
}

static void next_receipt(void)
{
	pos_cart_reset(&cart, ui_me()->number);
	ui_keep_session(false);
}

/* Back to selling after a sale that is stored. */
static void show_change(void)
{
	char m[POS_MONEY_LEN];

	ui_keep_session(false);
	for (;;) {
		int key;

		ui_frame("SALE - PAID", "Enter next receipt   P show receipt");
		term_box(8, 20, 9, 42, NULL);
		term_textf(10, 24, 34, TERM_NORMAL, "Receipt %u",
			   (unsigned int)cart.number);
		term_text(12, 24, 14, TERM_NORMAL, "Total");
		term_right(12, 38, 18, TERM_NORMAL, pos_money_str(m, cart.total));
		term_text(14, 24, 14, TERM_BOLD, "CHANGE");
		term_right(14, 38, 18, TERM_BOLD_REVERSE,
			   pos_money_str(m, cart.change));
		key = ui_key();
		if (key == 'p' || key == 'P') {
			ui_paper("RECEIPT", print_cart);
			continue;
		}
		/* The first item of the next receipt may come at once. */
		if (key == KEY_SCAN || (key >= '0' && key <= '9')) {
			ui_unget(key);
		}
		return;
	}
}

static bool store(void)
{
	int rc;

	ui_busy("Storing the receipt...");
	rc = posdb_receipt_add(&cart);
	if (rc != 0) {
		ui_say_error("Receipt NOT stored", rc);
	}
	return rc == 0;
}

static void pay(void)
{
	char m[POS_MONEY_LEN], text[12] = "";
	uint32_t given = cart.total;

	for (;;) {
		int key;

		term_box(7, 18, 9, 46, "PAYMENT");
		term_text(9, 22, 12, TERM_BOLD, "To pay");
		term_right(9, 40, 18, TERM_BOLD_REVERSE,
			   pos_money_str(m, cart.total));
		term_text(11, 22, 38, TERM_NORMAL, "1  Cash");
		term_text(12, 22, 38, TERM_NORMAL, "2  Card");
		term_text(14, 22, 38, TERM_DIM, "Esc  back to the receipt");
		term_cursor(0, 0);
		key = ui_key();
		if (key == KEY_ESC) {
			return;
		}
		if (key == '2') {
			(void)pos_cart_pay(&cart, POS_PAY_CARD, 0, ui_now());
			break;
		}
		if (key != '1') {
			continue;
		}
		if (!ui_ask("CASH", "Amount given (Enter for exact):", text,
			    sizeof(text), false)) {
			return;
		}
		if (text[0] != '\0' &&
		    pos_parse_decimal(text, 2, POS_TOTAL_MAX, &given) != 0) {
			ui_say("Not an amount: %s", text);
			return;
		}
		if (pos_cart_pay(&cart, POS_PAY_CASH, given, ui_now()) != 0) {
			ui_say("%s is less than the total.", text);
			return;
		}
		break;
	}
	if (store()) {
		show_change();
		next_receipt();
	}
}

static void cancel(void)
{
	if (!ui_confirm("Cancel the whole receipt? It will be recorded.")) {
		return;
	}
	pos_cart_cancel(&cart, ui_now());
	if (store()) {
		ui_say("Receipt %u cancelled.", (unsigned int)cart.number);
	} else if (!ui_confirm("It cannot be recorded. Drop it anyway?")) {
		return;
	}
	next_receipt();
}

void scr_sale(void)
{
	const char *code;
	uint32_t qty;

	next_receipt();
	input[0] = '\0';
	for (;;) {
		int key;

		ui_keep_session(cart.n_lines > 0);
		draw();
		key = ui_key();

		if (key == KEY_SCAN) {
			if (input_quantity(&code, &qty) == 0) {
				add_code(ui_scan(), qty, false);
			}
			input[0] = '\0';
		} else if (key == KEY_ENTER && input[0] != '\0') {
			if (input_quantity(&code, &qty) == 0) {
				if (code[0] != '\0') {
					add_code(code, qty, true);
				} else {
					ui_say("Which product?");
				}
			}
			input[0] = '\0';
		} else if (key == KEY_ENTER) {
			if (pos_cart_live_lines(&cart) > 0) {
				pay();
			}
		} else if (key == KEY_ESC) {
			if (input[0] != '\0') {
				input[0] = '\0';
			} else if (cart.n_lines == 0) {
				return;
			} else {
				cancel();
			}
		} else if (key == '-' && input[0] == '\0') {
			void_line();
		} else if (key == '/' &&
			   (input[0] == '\0' ||
			    input[strlen(input) - 1] == '*')) {
			struct pos_product p;
			uint16_t plu;

			if (input_quantity(&code, &qty) == 0) {
				plu = scr_pick_product();
				if (plu != 0 &&
				    posdb_product_get(plu, &p) == 0) {
					add_product(&p, qty);
				}
			}
			input[0] = '\0';
		} else if (key < 0x7f || key == KEY_BACKSPACE ||
			   key == KEY_DEL) {
			(void)ui_edit(input, sizeof(input), key);
		}
	}
}
