/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * What only an admin sees: VAT rates, operators, settings.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "ui.h"

static const char *yes_no(int i)
{
	return i != 0 ? "yes" : "no";
}

/* -- VAT rates ------------------------------------------------------------ */

static uint8_t vat_slot;
static struct pos_vat_rate vat;
static char vat_percent[8];

static const char *kind_choice(int i)
{
	return pos_vat_kind_str((uint8_t)i);
}

enum { V_ACTIVE, V_KIND, V_PERCENT, V_LABEL, V_FIELDS };

static const char *vat_submit(struct ui_field *f, int *focus)
{
	struct pos_vat_rate r = vat;
	uint32_t bp;
	int rc;

	*focus = V_PERCENT;
	if (pos_parse_decimal(vat_percent, 2, 10000, &bp) != 0) {
		return "Not a percentage. Example: 5.5";
	}
	r.active = f[V_ACTIVE].value != 0;
	r.kind = (uint8_t)f[V_KIND].value;
	r.rate_bp = (uint16_t)bp;
	rc = pos_vat_rate_check(&r);
	if (rc != 0) {
		return "Zero-rated and exempt have 0 %, the others more.";
	}
	rc = posdb_vat_set(vat_slot, &r);
	if (rc != 0) {
		return ui_error(rc);
	}
	ui_audit(POSDB_EV_VAT_CHANGED, vat_slot);
	return NULL;
}

static void vat_edit(uint8_t slot)
{
	struct ui_field f[V_FIELDS] = {
		[V_ACTIVE] = { "In use", UI_CHOICE, .choice = yes_no,
			       .n_choices = 2 },
		[V_KIND] = { "Kind", UI_CHOICE, .choice = kind_choice,
			     .n_choices = POS_VAT_KINDS },
		[V_PERCENT] = { "Percent", UI_TEXT, vat_percent,
				sizeof(vat_percent) },
		[V_LABEL] = { "Name", UI_TEXT, vat.label, sizeof(vat.label) },
	};
	char m[POS_MONEY_LEN], title[16];

	vat_slot = slot;
	vat = *posdb_vat(slot);
	snprintf(vat_percent, sizeof(vat_percent), "%s",
		 pos_money_str(m, vat.rate_bp));
	snprintf(title, sizeof(title), "VAT RATE %c", pos_vat_letter(slot));
	f[V_ACTIVE].value = vat.active;
	f[V_KIND].value = vat.kind;
	if (ui_form(title, f, V_FIELDS, vat_submit)) {
		ui_say("Rate %c saved.", pos_vat_letter(slot));
	}
}

static void vat_row(int index, int row, enum term_attr attr)
{
	const struct pos_vat_rate *r = posdb_vat((uint8_t)index);
	char rate[12];

	if (!r->active) {
		term_textf(row, 4, 60, attr, "%c       not in use",
			   pos_vat_letter((uint8_t)index));
		return;
	}
	pos_vat_rate_str(rate, sizeof(rate), r->kind, r->rate_bp);
	term_textf(row, 4, 60, attr, "%c       %-10s  %-15s  %s",
		   pos_vat_letter((uint8_t)index), rate,
		   pos_vat_kind_str(r->kind), r->label);
}

void scr_vat(void)
{
	struct ui_list l = {
		.title = "VAT RATES",
		.hints = "Enter edit   Esc back",
		.head = "  Letter  Rate        Kind             Name",
		.empty = "",
		.count = POS_VAT_SLOTS,
		.row = vat_row,
	};

	for (;;) {
		int key = ui_list_key(&l);

		if (key == KEY_ESC) {
			return;
		}
		if (key == KEY_ENTER) {
			vat_edit((uint8_t)l.sel);
		}
	}
}

/* -- operators ------------------------------------------------------------ */

static uint8_t numbers[POS_OPERATOR_MAX];
static struct pos_operator oper;
static bool oper_add;
static char oper_number[3];
static char oper_pin[POS_PIN_MAX + 1];

static const char *role_choice(int i)
{
	return pos_role_str((uint8_t)i);
}

enum { O_NUMBER, O_NAME, O_ROLE, O_ACTIVE, O_PIN, O_FIELDS };

static const char *operator_submit(struct ui_field *f, int *focus)
{
	struct pos_operator op = oper, other;
	uint32_t n;
	int rc;

	if (oper_add) {
		*focus = O_NUMBER;
		if (pos_parse_decimal(oper_number, 0, POS_OPERATOR_MAX, &n) !=
			    0 || n == 0) {
			return "The number is from 1 to 99.";
		}
		op.number = (uint8_t)n;
		if (posdb_operator_get(op.number, &other) == 0) {
			return "This number is in use.";
		}
	}
	if (op.name[0] == '\0') {
		*focus = O_NAME;
		return "Please enter a name.";
	}
	op.role = (uint8_t)f[O_ROLE].value;
	op.active = f[O_ACTIVE].value != 0;
	if (oper_add || oper_pin[0] != '\0') {
		*focus = O_PIN;
		rc = pos_pin_set(&op, oper_pin);
		if (rc != 0) {
			return rc == -EINVAL ? "A PIN has 4 to 8 digits."
					     : ui_error(rc);
		}
		op.failed = 0;
		/* The admin knows this one. */
		op.must_change_pin = op.number != ui_me()->number;
	}
	rc = posdb_operator_put(&op);
	if (rc != 0) {
		*focus = O_ROLE;
		return ui_error(rc);
	}
	ui_audit(POSDB_EV_OPERATOR_SAVED, op.number);
	oper = op;
	return NULL;
}

static bool operator_edit(uint8_t number)
{
	struct ui_field f[O_FIELDS] = {
		[O_NUMBER] = { "Number", number == 0 ? UI_TEXT : UI_INFO,
			       oper_number, sizeof(oper_number) },
		[O_NAME] = { "Name", UI_TEXT, oper.name, sizeof(oper.name) },
		[O_ROLE] = { "Role", UI_CHOICE, .choice = role_choice,
			     .n_choices = POS_ROLES },
		[O_ACTIVE] = { "May log in", UI_CHOICE, .choice = yes_no,
			       .n_choices = 2 },
		[O_PIN] = { number == 0 ? "First PIN" : "New PIN (or empty)",
			    UI_PIN, oper_pin, sizeof(oper_pin) },
	};
	bool ok;

	memset(&oper, 0, sizeof(oper));
	oper_pin[0] = oper_number[0] = '\0';
	oper_add = number == 0;
	if (oper_add) {
		oper.active = true;
	} else {
		int rc = posdb_operator_get(number, &oper);

		if (rc != 0) {
			ui_say_error("Cannot read the operator", rc);
			return false;
		}
		snprintf(oper_number, sizeof(oper_number), "%u", number % 100u);
	}
	f[O_ROLE].value = oper.role;
	f[O_ACTIVE].value = oper.active;
	ok = ui_form(oper_add ? "NEW OPERATOR" : "EDIT OPERATOR", f, O_FIELDS,
		     operator_submit);
	memset(oper_pin, 0, sizeof(oper_pin));
	if (ok) {
		/* The roles of the open screens stay as they were until the
		 * next login. */
		ui_say("Saved: %u %s", oper.number, oper.name);
		scr_login_init();
	}
	return ok;
}

static void operator_row(int index, int row, enum term_attr attr)
{
	struct pos_operator op;

	if (posdb_operator_get(numbers[index], &op) != 0) {
		term_textf(row, 4, 60, attr, "%2u  cannot be read",
			   numbers[index]);
		return;
	}
	term_textf(row, 4, 38, attr, "%2u    %s", op.number, op.name);
	term_text(row, 44, 10, attr, pos_role_str(op.role));
	term_text(row, 56, 24, attr,
		  !op.active ? "off"
		  : pos_lockout_s(op.failed) > 0 ? "locked: wrong PINs"
		  : op.must_change_pin ? "must change PIN" : "");
}

void scr_operators(void)
{
	struct ui_list l = {
		.title = "OPERATORS",
		.hints = "A add   Enter edit, new PIN, unlock   D delete   "
			 "Esc back",
		.head = "  No    Name                                "
			"Role",
		.empty = "",
		.row = operator_row,
	};

	for (;;) {
		struct pos_operator op;
		int key, rc;

		l.count = 0;
		for (uint8_t n = 1; posdb_operator_next(n, &op) == 0;
		     n = op.number + 1) {
			numbers[l.count++] = op.number;
		}
		key = ui_list_key(&l);
		switch (key) {
		case KEY_ESC:
			return;
		case 'a':
		case 'A':
			(void)operator_edit(0);
			break;
		case KEY_ENTER:
		case 'e':
		case 'E':
			(void)operator_edit(numbers[l.sel]);
			break;
		case 'd':
		case 'D':
		case KEY_DEL:
			if (posdb_operator_get(numbers[l.sel], &op) != 0) {
				break;
			}
			if (op.number == ui_me()->number) {
				ui_say("You are logged in as this operator.");
				break;
			}
			if (!ui_confirm("Delete %u %s?", op.number, op.name)) {
				break;
			}
			rc = posdb_operator_delete(op.number);
			if (rc != 0) {
				ui_say_error("Not deleted", rc);
				break;
			}
			ui_audit(POSDB_EV_OPERATOR_DELETED, op.number);
			ui_say("Deleted: %u %s", op.number, op.name);
			break;
		default:
			break;
		}
	}
}

/* -- settings ------------------------------------------------------------- */

static struct pos_shop shop;

static const char *shop_submit(struct ui_field *f, int *focus)
{
	int rc = posdb_shop_set(&shop);

	ARG_UNUSED(f);
	ARG_UNUSED(focus);
	if (rc != 0) {
		return ui_error(rc);
	}
	ui_audit(POSDB_EV_SETTINGS, 0);
	return NULL;
}

static void shop_edit(void)
{
	struct ui_field f[POS_HEADER_LINES];
	static const char *const label[POS_HEADER_LINES] = {
		"Receipt header", "Second line", "Third line (tax number)",
	};

	shop = *posdb_shop();
	for (int i = 0; i < POS_HEADER_LINES; i++) {
		f[i] = (struct ui_field){ label[i], UI_TEXT, shop.header[i],
					  sizeof(shop.header[i]) };
	}
	if (ui_form("SHOP", f, POS_HEADER_LINES, shop_submit)) {
		ui_say("Saved.");
	}
}

/* @p p in, one line out per event. */
static void audit_line(const struct posdb_event *ev, void *user)
{
	struct pos_paper *p = user;
	char s[64];

	if (p->wanted == NULL || p->wanted(p)) {
		rep_event_str(s, sizeof(s), ev);
	} else {
		s[0] = '\0';
	}
	p->line(p, s);
}

static void print_audit(struct pos_paper *p)
{
	int rc = posdb_audit_walk(audit_line, p);

	if (rc != 0) {
		p->line(p, ui_error(rc));
	}
}

static void print_status(struct pos_paper *p)
{
	struct posdb_period per;
	char s[64];

	posdb_period(&per);
	snprintf(s, sizeof(s), "Open period: %u, %u receipts of %u",
		 (unsigned int)per.z_number, (unsigned int)per.n_receipts,
		 CONFIG_POS_RECEIPTS_PER_PERIOD);
	p->line(p, s);
	snprintf(s, sizeof(s), "Receipts stored: %u of %u KiB",
		 (unsigned int)((per.bytes + per.closed_bytes) / 1024),
		 CONFIG_POS_JOURNAL_BUDGET_KB);
	p->line(p, s);
	snprintf(s, sizeof(s), "Receipts kept since period %u",
		 (unsigned int)per.oldest_z);
	p->line(p, s);
	snprintf(s, sizeof(s), "Z reports: %u of %u",
		 (unsigned int)(per.z_number - 1), CONFIG_POS_ZREPORTS_MAX);
	p->line(p, s);
}

void scr_settings(void)
{
	static const char *const items[] = {
		"Date and time", "Shop name on receipts", "Storage",
		"Audit trail", "Shell",
	};

	for (;;) {
		switch (ui_menu("SETTINGS", items, ARRAY_SIZE(items))) {
		case 0:
			if (scr_clock()) {
				ui_say("Clock set.");
			}
			break;
		case 1:
			shop_edit();
			break;
		case 2:
			ui_paper("STORAGE", print_status);
			break;
		case 3:
			ui_paper("AUDIT TRAIL", print_audit);
			break;
		case 4:
			ui_shell();
			return;
		default:
			return;
		}
	}
}
