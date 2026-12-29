/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * `pos` in the shell. Every command runs on the UI thread, which owns the
 * store; see ui_call().
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>

#include "ui.h"

struct shell_paper {
	struct pos_paper paper;
	const struct shell *sh;
};

static void paper_line(struct pos_paper *p, const char *text)
{
	const struct shell_paper *sp = CONTAINER_OF(p, struct shell_paper,
						    paper);

	shell_print(sp->sh, "%s", text);
}

#define PAPER(name, shell) \
	struct shell_paper name = { { .line = paper_line }, (shell) }

static int result(const struct shell *sh, int rc)
{
	if (rc != 0) {
		shell_error(sh, "%s", ui_error(rc));
	}
	return rc;
}

/* A number in @p text, up to @p max. */
static int number(const struct shell *sh, const char *text, uint32_t max,
		  uint32_t *out)
{
	int rc = pos_parse_decimal(text, 0, max, out);

	if (rc != 0) {
		shell_error(sh, "not a number up to %u: %s", (unsigned int)max,
			    text);
	}
	return rc;
}

static int do_ui(const struct shell *sh, size_t argc, char **argv)
{
	ui_shell_end();
	return 0;
}

static int do_status(const struct shell *sh, size_t argc, char **argv)
{
	struct posdb_period per;
	struct pos_product p;
	unsigned int n = 0;

	for (uint16_t plu = 1; posdb_product_next(plu, &p) == 0;
	     plu = p.plu + 1) {
		n++;
	}
	posdb_period(&per);
	shell_print(sh, "products          %u", n);
	shell_print(sh, "open period       %u", (unsigned int)per.z_number);
	shell_print(sh, "its receipts      %u from number %u",
		    (unsigned int)per.n_receipts,
		    (unsigned int)per.first_receipt);
	shell_print(sh, "receipts stored   %u of %u KiB, since period %u",
		    (unsigned int)((per.bytes + per.closed_bytes) / 1024),
		    CONFIG_POS_JOURNAL_BUDGET_KB, (unsigned int)per.oldest_z);
	return 0;
}

static int do_demo(const struct shell *sh, size_t argc, char **argv)
{
	int rc = demo_load();

	if (rc < 0) {
		return result(sh, rc);
	}
	shell_print(sh, "%d products added. Operators: 2 (manager, PIN 2222) "
		    "and 3 (cashier, PIN 3333), if the numbers were free", rc);
	return 0;
}

static int do_products(const struct shell *sh, size_t argc, char **argv)
{
	struct pos_product p;
	char m[POS_MONEY_LEN];

	for (uint16_t plu = 1; posdb_product_next(plu, &p) == 0;
	     plu = p.plu + 1) {
		shell_print(sh, "%4u  %c  %10s  %-14s  %s%s", p.plu,
			    pos_vat_letter(p.vat), pos_money_str(m, p.price),
			    p.barcode, p.name, p.active ? "" : "  (off)");
	}
	return 0;
}

/* pos add <plu> <name> <price> <vat letter> [barcode] */
static int do_add(const struct shell *sh, size_t argc, char **argv)
{
	struct pos_product p = { .active = true, .changed = ui_now() };
	uint32_t plu;
	int rc;

	if (number(sh, argv[1], POS_PLU_MAX, &plu) != 0) {
		return -EINVAL;
	}
	if (strlen(argv[2]) > POS_NAME_MAX ||
	    (argc > 5 && strlen(argv[5]) > POS_BARCODE_MAX)) {
		shell_error(sh, "name or barcode too long");
		return -EINVAL;
	}
	if (pos_parse_decimal(argv[3], 2, POS_PRICE_MAX, &p.price) != 0) {
		shell_error(sh, "not a price: %s", argv[3]);
		return -EINVAL;
	}
	if (posdb_product_get((uint16_t)plu, &(struct pos_product){ 0 }) == 0) {
		shell_error(sh, "PLU %u is in use", (unsigned int)plu);
		return -EEXIST;
	}
	p.plu = (uint16_t)plu;
	p.vat = (uint8_t)((argv[4][0] | 0x20) - 'a');
	strcpy(p.name, argv[2]);
	if (argc > 5) {
		strcpy(p.barcode, argv[5]);
	}
	rc = posdb_product_put(&p, NULL);
	if (rc == -EEXIST) {
		shell_error(sh, "another product has this barcode");
		return rc;
	}
	if (rc == 0) {
		ui_audit(POSDB_EV_PRODUCT_SAVED, p.plu);
	}
	return result(sh, rc);
}

static int do_receipt(const struct shell *sh, size_t argc, char **argv)
{
	static struct pos_receipt r;
	PAPER(p, sh);
	uint32_t n;
	int rc;

	if (number(sh, argv[1], UINT32_MAX, &n) != 0) {
		return -EINVAL;
	}
	rc = posdb_receipt_get(n, &r);
	if (rc == 0) {
		pos_print_receipt(&p.paper, posdb_shop(), &r);
	}
	return result(sh, rc);
}

static int do_x(const struct shell *sh, size_t argc, char **argv)
{
	static struct pos_totals t;
	PAPER(p, sh);
	int rc = rep_totals(0, 0, &t);

	if (rc == 0) {
		pos_print_totals(&p.paper, posdb_shop(), "X REPORT", 0,
				 ui_now(), ui_me()->number, &t);
	}
	return result(sh, rc);
}

static int do_z(const struct shell *sh, size_t argc, char **argv)
{
	static struct pos_zreport z;
	PAPER(p, sh);
	uint32_t n;
	int rc;

	if (number(sh, argv[1], UINT32_MAX, &n) != 0) {
		return -EINVAL;
	}
	rc = posdb_zreport_get(n, &z);
	if (rc == 0) {
		pos_print_totals(&p.paper, posdb_shop(), "Z REPORT", z.number,
				 z.time, z.operator_number, &z.totals);
	}
	return result(sh, rc);
}

static int do_by_product(const struct shell *sh, size_t argc, char **argv)
{
	PAPER(p, sh);
	uint32_t z = 0;

	if (argc > 1 && number(sh, argv[1], UINT32_MAX, &z) != 0) {
		return -EINVAL;
	}
	return result(sh, rep_print_products(&p.paper, z));
}

static int do_by_operator(const struct shell *sh, size_t argc, char **argv)
{
	PAPER(p, sh);
	uint32_t z = 0;

	if (argc > 1 && number(sh, argv[1], UINT32_MAX, &z) != 0) {
		return -EINVAL;
	}
	return result(sh, rep_print_operators(&p.paper, z));
}

static void audit_line(const struct posdb_event *ev, void *user)
{
	char s[64];

	rep_event_str(s, sizeof(s), ev);
	shell_print((const struct shell *)user, "%s", s);
}

static int do_audit(const struct shell *sh, size_t argc, char **argv)
{
	return result(sh, posdb_audit_walk(audit_line, (void *)sh));
}

static int do_reindex(const struct shell *sh, size_t argc, char **argv)
{
	int rc = posdb_barcodes_rebuild();

	if (rc == 0) {
		shell_print(sh, "barcode index built anew");
	}
	return result(sh, rc);
}

/* Hand the command to the UI thread. */
#define ON_UI(name)                                                            \
	static int cmd_##name(const struct shell *sh, size_t argc, char **argv) \
	{                                                                      \
		return ui_call(sh, argc, argv, do_##name);                     \
	}

ON_UI(ui)
ON_UI(status)
ON_UI(demo)
ON_UI(products)
ON_UI(add)
ON_UI(receipt)
ON_UI(x)
ON_UI(z)
ON_UI(by_product)
ON_UI(by_operator)
ON_UI(audit)
ON_UI(reindex)

SHELL_STATIC_SUBCMD_SET_CREATE(pos_cmds,
	SHELL_CMD_ARG(ui, NULL, "Back to the screens, at the login",
		      cmd_ui, 1, 0),
	SHELL_CMD_ARG(status, NULL, "What is stored", cmd_status, 1, 0),
	SHELL_CMD_ARG(products, NULL, "List all products", cmd_products, 1, 0),
	SHELL_CMD_ARG(add, NULL,
		      "Add a product: <plu> <name> <price> <VAT letter> "
		      "[barcode]", cmd_add, 5, 1),
	SHELL_CMD_ARG(demo, NULL, "Add demonstration products and operators",
		      cmd_demo, 1, 0),
	SHELL_CMD_ARG(receipt, NULL, "Show a receipt: <number>",
		      cmd_receipt, 2, 0),
	SHELL_CMD_ARG(x, NULL, "X report of the open period", cmd_x, 1, 0),
	SHELL_CMD_ARG(z, NULL, "Show a Z report made earlier: <number>",
		      cmd_z, 2, 0),
	SHELL_CMD_ARG(by_product, NULL, "Sales by product: [Z number]",
		      cmd_by_product, 1, 1),
	SHELL_CMD_ARG(by_operator, NULL, "Sales by operator: [Z number]",
		      cmd_by_operator, 1, 1),
	SHELL_CMD_ARG(audit, NULL, "Show the audit trail", cmd_audit, 1, 0),
	SHELL_CMD_ARG(reindex, NULL, "Build the barcode index anew",
		      cmd_reindex, 1, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(pos, &pos_cmds, "Point of sale", NULL);
