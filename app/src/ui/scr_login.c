/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Logging in, the lock screen, PINs and the clock.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>

#include "ui.h"

/* Uptime until which an operator cannot log in. The number of wrong PINs is
 * stored, so switching the power off does not shorten it. */
static int64_t locked_until[POS_OPERATOR_MAX + 1];

static void lock_after_failure(const struct pos_operator *op)
{
	locked_until[op->number] = k_uptime_get() +
		(int64_t)pos_lockout_s(op->failed) * MSEC_PER_SEC;
}

static uint32_t locked_for_s(uint8_t number)
{
	int64_t ms = locked_until[number] - k_uptime_get();

	return ms > 0 ? (uint32_t)(ms / MSEC_PER_SEC) + 1 : 0;
}

void scr_login_init(void)
{
	struct pos_operator op;

	for (uint8_t n = 1; posdb_operator_next(n, &op) == 0; n = op.number + 1) {
		lock_after_failure(&op);
	}
}

/* Check @p pin for operator @p number. Counts failures, and says what is
 * wrong. */
static bool authenticate(uint8_t number, const char *pin,
			 struct pos_operator *op)
{
	int rc = posdb_operator_get(number, op);
	uint32_t wait = locked_for_s(number);

	if (wait > 0) {
		ui_say("Too many wrong PINs. Wait %u s.", (unsigned int)wait);
		return false;
	}
	if (rc != 0 && rc != -ENOENT) {
		ui_say_error("Cannot read the operator", rc);
		return false;
	}
	/* The same answer whether the operator or the PIN is wrong. */
	if (rc != 0 || !op->active || !pos_pin_matches(op, pin)) {
		if (rc == 0) {
			op->failed += op->failed < UINT8_MAX;
			(void)posdb_operator_put(op);
			lock_after_failure(op);
			posdb_audit(ui_now(), number, POSDB_EV_WRONG_PIN,
				    op->failed);
		}
		ui_say("Wrong operator or PIN.");
		return false;
	}
	if (op->failed != 0) {
		op->failed = 0;
		(void)posdb_operator_put(op);
	}
	return true;
}

static void draw_login(const char *title, const char *hints,
		       const char *number, const char *pin, bool at_pin)
{
	char stars[POS_PIN_MAX + 1];

	memset(stars, '*', sizeof(stars));
	stars[strlen(pin)] = '\0';
	ui_frame(title, hints);
	for (int i = 0; i < POS_HEADER_LINES; i++) {
		const char *s = posdb_shop()->header[i];

		term_text(4 + i, 1 + (TERM_COLS - (int)pos_text_width(s)) / 2,
			  (int)pos_text_width(s), TERM_BOLD, s);
	}
	term_box(9, 26, 7, 29, NULL);
	term_text(11, 29, 10, TERM_NORMAL, "Operator");
	term_text(11, 40, 4, at_pin ? TERM_NORMAL : TERM_REVERSE, number);
	term_text(13, 29, 10, TERM_NORMAL, "PIN");
	term_text(13, 40, 10, at_pin ? TERM_REVERSE : TERM_NORMAL, stars);
	term_cursor(at_pin ? 13 : 11,
		    40 + (int)strlen(at_pin ? pin : number));
}

void scr_login(struct pos_operator *me)
{
	char number[3] = "", pin[POS_PIN_MAX + 1] = "";
	bool at_pin = false;

	for (;;) {
		int key;

		draw_login("LOG IN", "Operator number, Enter, PIN, Enter",
			   number, pin, at_pin);
		key = ui_key();
		if (key == KEY_ESC) {
			number[0] = pin[0] = '\0';
			at_pin = false;
		} else if (key == KEY_UP || (key == KEY_BACKSPACE && at_pin &&
					     pin[0] == '\0')) {
			at_pin = false;
		} else if (key == KEY_TAB || key == KEY_DOWN ||
			   (key == KEY_ENTER && !at_pin)) {
			at_pin = number[0] != '\0';
		} else if (key == KEY_ENTER) {
			uint32_t n;

			ui_busy("Checking...");
			if (pos_parse_decimal(number, 0, POS_OPERATOR_MAX,
					      &n) == 0 &&
			    authenticate((uint8_t)n, pin, me)) {
				return;
			}
			pin[0] = '\0';
		} else if ((key >= '0' && key <= '9') ||
			   key == KEY_BACKSPACE || key == KEY_DEL) {
			(void)ui_edit(at_pin ? pin : number,
				      at_pin ? sizeof(pin) : sizeof(number),
				      key);
		}
	}
}

void scr_locked(struct pos_operator *me)
{
	char number[4], pin[POS_PIN_MAX + 1] = "";
	struct pos_operator op;

	snprintf(number, sizeof(number), "%u", me->number);
	for (;;) {
		int key;

		draw_login("LOCKED - RECEIPT NOT FINISHED",
			   "Enter your PIN to go on", number, pin, true);
		key = ui_key();
		if (key == KEY_ENTER) {
			if (authenticate(me->number, pin, &op)) {
				*me = op;
				return;
			}
			pin[0] = '\0';
		} else if ((key >= '0' && key <= '9') ||
			   key == KEY_BACKSPACE || key == KEY_DEL) {
			(void)ui_edit(pin, sizeof(pin), key);
		}
	}
}

/* -- PIN ------------------------------------------------------------------ */

static char pin_new[POS_PIN_MAX + 1], pin_again[POS_PIN_MAX + 1];
static struct pos_operator *pin_of;

static const char *pin_submit(struct ui_field *f, int *focus)
{
	struct pos_operator op = *pin_of;
	int rc;

	ARG_UNUSED(f);
	if (!pos_pin_valid(pin_new)) {
		*focus = 1;
		return "A PIN has 4 to 8 digits.";
	}
	if (strcmp(pin_new, pin_again) != 0) {
		*focus = 2;
		return "The two PINs differ.";
	}
	if (pos_pin_matches(&op, pin_new)) {
		*focus = 1;
		return "That is the PIN you have now.";
	}
	rc = pos_pin_set(&op, pin_new);
	if (rc == 0) {
		op.must_change_pin = false;
		rc = posdb_operator_put(&op);
	}
	if (rc != 0) {
		return ui_error(rc);
	}
	*pin_of = op;
	ui_audit(POSDB_EV_PIN_CHANGED, op.number);
	return NULL;
}

bool scr_change_pin(struct pos_operator *me)
{
	struct ui_field f[] = {
		{ .label = "Operator", .kind = UI_INFO, .text = me->name },
		{ .label = "New PIN", .kind = UI_PIN, .text = pin_new,
		  .size = sizeof(pin_new) },
		{ .label = "New PIN again", .kind = UI_PIN, .text = pin_again,
		  .size = sizeof(pin_again) },
	};
	bool ok;

	pin_new[0] = pin_again[0] = '\0';
	pin_of = me;
	if (me->must_change_pin) {
		ui_say("Please choose a PIN of your own.");
	}
	ok = ui_form("CHANGE MY PIN", f, ARRAY_SIZE(f), pin_submit);
	if (ok) {
		ui_say("PIN changed.");
	}
	memset(pin_new, 0, sizeof(pin_new));
	memset(pin_again, 0, sizeof(pin_again));
	return ok;
}

/* -- clock ---------------------------------------------------------------- */

static char clock_text[POS_TIME_LEN];

static const char *clock_submit(struct ui_field *f, int *focus)
{
	uint32_t t;
	int rc;

	ARG_UNUSED(f);
	ARG_UNUSED(focus);
	if (pos_parse_time(clock_text, &t) != 0) {
		return "Not a date and time. Example: 2026-12-26 10:30";
	}
	/* The minute shown may have begun before the last receipt. */
	if (t + 60 < posdb_last_time() &&
	    !ui_confirm("This is before the last receipt or report. Use it?")) {
		return "Not changed.";
	}
	rc = posdb_clock_save(t);
	if (rc != 0) {
		return ui_error(rc);
	}
	ui_clock_set(t);
	ui_audit(POSDB_EV_CLOCK_SET, t);
	return NULL;
}

bool scr_clock(void)
{
	struct ui_field f[] = {
		{ .label = "Date and time", .kind = UI_TEXT, .text = clock_text,
		  .size = sizeof(clock_text) },
	};

	(void)pos_time_str(clock_text, ui_now());
	if (!ui_clock_known()) {
		ui_say("The clock does not run without power. Please set it.");
	}
	return ui_form("DATE AND TIME", f, ARRAY_SIZE(f), clock_submit);
}
