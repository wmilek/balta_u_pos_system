/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Events, the session, and moving between the screens and the shell.
 */

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/shell/shell_log_backend.h>
#include <zephyr/shell/shell_uart.h>

#if defined(CONFIG_POS_SCANNER_UART)
#include "scanner.h"
#endif
#if defined(CONFIG_BOARD_NATIVE_SIM)
#include <native_rtc.h>
#endif
#include "ui.h"

LOG_MODULE_REGISTER(ui, CONFIG_POS_LOG_LEVEL);

/* How long to wait for the rest of an escape sequence. */
#define ESC_MS 50

struct command {
	const struct shell *sh;
	size_t argc;
	char **argv;
	int (*fn)(const struct shell *sh, size_t argc, char **argv);
	int rc;
	struct k_sem done;
};

struct event {
	enum { EV_BYTE, EV_SCAN, EV_COMMAND } type;
	union {
		uint8_t byte;
		char code[POS_BARCODE_MAX + 2];  /* one more, to see too long */
		struct command *command;
	};
};

K_MSGQ_DEFINE(events, sizeof(struct event), 64, 4);

static const struct shell *shell;
static struct pos_operator me;
static bool logged_in;
static bool keep_session;
static bool logged_out;           /* by the timeout; screens are closing */
static atomic_t in_shell;
static bool shell_end;
static int64_t last_input;
static int64_t idle_after;        /* no background work before this */
static int unget_key;
static char scan[POS_BARCODE_MAX + 2];
static char message[TERM_COLS * 2];
static bool frame_drawn;

static bool clock_known;
static int64_t clock_base;        /* time when the uptime was 0 */

/* -- session -------------------------------------------------------------- */

const struct pos_operator *ui_me(void)
{
	return &me;
}

bool ui_may(enum pos_right right)
{
	return pos_role_may(me.role, right);
}

void ui_keep_session(bool keep)
{
	keep_session = keep;
}

void ui_audit(enum posdb_event_type type, uint32_t arg)
{
	posdb_audit(ui_now(), me.number, type, arg);
}

uint32_t ui_now(void)
{
	return (uint32_t)(clock_base + k_uptime_get() / 1000);
}

bool ui_clock_known(void)
{
	return clock_known;
}

void ui_clock_set(uint32_t time)
{
	clock_base = (int64_t)time - k_uptime_get() / 1000;
	clock_known = true;
}

static void clock_guess(void)
{
	uint32_t t = posdb_last_time();

#if defined(CONFIG_BOARD_NATIVE_SIM)
	/* The computer knows. It is UTC, so still only a suggestion. */
	uint64_t s;
	uint32_t ns;

	native_rtc_gettime(RTC_CLOCK_REALTIME, &ns, &s);
	t = MAX(t, (uint32_t)s);
#endif
	if (t == 0) {
		(void)pos_parse_time("2026-01-01 12:00", &t);
	}
	clock_base = (int64_t)t - k_uptime_get() / 1000;
}

const char *ui_error(int rc)
{
	static char other[24];

	switch (rc) {
	case -ENOSPC:   return "the flash is full";
	case -EIO:      return "flash error";
	case -ENOENT:   return "not found";
	case -ENODEV:   return "the store is not open";
	case -ESTALE:   return "receipts of that period were removed";
	case -EDQUOT:   return "the period is full, make a Z report first";
	case -ENODATA:  return "no receipts since the last Z report";
	case -EFBIG:    return "no room for more Z reports";
	case -EBADMSG:  return "wrong check digit in the barcode";
	case -EINVAL:   return "not a valid value";
	case -EPERM:    return "at least one active admin must remain";
	case -EBUSY:    return "sales were made, make a Z report first";
	case -EADDRINUSE: return "a product still uses this rate";
	default:
		snprintf(other, sizeof(other), "error %d", rc);
		return other;
	}
}

/* -- frame ---------------------------------------------------------------- */

static void draw_clock(void)
{
	char t[POS_TIME_LEN];

	term_right(1, TERM_COLS - 17, 17, TERM_BOLD_REVERSE,
		   clock_known ? pos_time_str(t, ui_now()) : "");
	term_text(1, TERM_COLS, 1, TERM_BOLD_REVERSE, "");
}

void ui_frame(const char *title, const char *hints)
{
	term_clear();
	term_textf(1, 1, TERM_COLS, TERM_BOLD_REVERSE, " %s", title);
	if (logged_in) {
		term_textf(1, 38, 24, TERM_BOLD_REVERSE, "%u %s", me.number,
			   me.name);
	}
	draw_clock();
	term_text(23, 2, TERM_COLS - 2, TERM_BOLD, message);
	/* One short of the edge: a character in the last corner makes some
	 * terminals scroll. */
	term_textf(24, 1, TERM_COLS - 1, TERM_REVERSE, " %s", hints);
	frame_drawn = true;
}

void ui_say(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(message, sizeof(message), fmt, ap);
	va_end(ap);
}

void ui_say_error(const char *what, int rc)
{
	ui_say("%s: %s.", what, ui_error(rc));
}

void ui_busy(const char *text)
{
	term_text(23, 2, TERM_COLS - 2, TERM_BOLD, text);
	term_cursor(0, 0);
	term_flush();
}

/* -- input ---------------------------------------------------------------- */

void ui_unget(int key)
{
	unget_key = key;
}

const char *ui_scan(void)
{
	return scan;
}

/* Old receipts are removed while nobody types. */
static void idle_work(void)
{
	int rc = 0;

	if (k_uptime_get() < idle_after) {
		return;
	}
	while (k_msgq_num_used_get(&events) == 0 && (rc = posdb_idle()) == 1) {
	}
	if (rc < 0) {
		LOG_WRN("background work failed: %d", rc);
		idle_after = k_uptime_get() + 60 * MSEC_PER_SEC;
	}
}

static void timed_out(void)
{
	if (!keep_session) {
		ui_audit(POSDB_EV_LOGOUT, 0);
		logged_out = true;
		ui_say("Logged out after %d s without input.",
		       CONFIG_POS_AUTO_LOGOUT_S);
		return;
	}
	/* Cover the screen, and go on where it was. */
	logged_in = false;
	term_save();
	scr_locked(&me);
	term_restore();
	logged_in = true;
}

static int next_key(void)
{
	struct event ev;

	if (unget_key != KEY_NONE) {
		int key = unget_key;

		unget_key = KEY_NONE;
		return key;
	}
	for (;;) {
		int key;

		if (logged_out) {
			return KEY_ESC;
		}
		if (!term_key_pending()) {
			term_flush();
		}
		if (k_msgq_get(&events, &ev, term_key_pending() ? K_MSEC(ESC_MS)
							: K_SECONDS(1)) != 0) {
			key = term_key_timeout();
			if (key != KEY_NONE) {
				last_input = k_uptime_get();
				return key;
			}
			if (logged_in && k_uptime_get() - last_input >
				    CONFIG_POS_AUTO_LOGOUT_S * MSEC_PER_SEC) {
				last_input = k_uptime_get();
				timed_out();
				continue;
			}
			if (frame_drawn) {
				draw_clock();
			}
			idle_work();
			if (!logged_in && !keep_session) {
				/* Nobody is logged in, and perhaps a terminal
				 * has just been connected: show it all. */
				static int seconds;

				if (++seconds >= 5) {
					seconds = 0;
					term_redraw(false);
				}
			}
			continue;
		}
		last_input = k_uptime_get();
		switch (ev.type) {
		case EV_BYTE:
			key = term_key_feed(ev.byte);
			break;
		case EV_SCAN:
			strcpy(scan, ev.code);
			key = KEY_SCAN;
			break;
		default:
			/* A shell command that was waiting when the screens
			 * came back. */
			ev.command->rc = -EBUSY;
			k_sem_give(&ev.command->done);
			continue;
		}
		if (key == KEY_CTRL_L) {
			term_redraw(true);
		} else if (key != KEY_NONE) {
			return key;
		}
	}
}

int ui_key(void)
{
	int key = next_key();

	/* Shown once. Not lost to a logout: that message is for the login
	 * screen. */
	if (!logged_out) {
		message[0] = '\0';
	}
	return key;
}

static void on_bytes(const struct shell *sh, uint8_t *data, size_t len,
		     void *user_data)
{
	ARG_UNUSED(sh);
	ARG_UNUSED(user_data);
	for (size_t i = 0; i < len; i++) {
		struct event ev = { .type = EV_BYTE, .byte = data[i] };

		(void)k_msgq_put(&events, &ev, K_FOREVER);
	}
}

#if defined(CONFIG_POS_SCANNER_UART)
static void on_scan(const char *code)
{
	struct event ev = { .type = EV_SCAN };

	/* Not into the shell, where nobody would take it out again. */
	if (!atomic_get(&in_shell)) {
		strncpy(ev.code, code, sizeof(ev.code) - 1);
		(void)k_msgq_put(&events, &ev, K_NO_WAIT);
	}
}
#endif

/* -- screens and shell ---------------------------------------------------- */

/* Log messages would tear the screens. */
static void logs_mute(bool mute)
{
#if defined(CONFIG_SHELL_LOG_BACKEND)
	const struct log_backend *b = shell->log_backend->backend;

	if (mute) {
		log_backend_deactivate(b);
	} else {
		log_backend_activate(b, b->cb->ctx);
	}
#endif
}

static void screens_on(void)
{
	atomic_set(&in_shell, 0);
	logs_mute(true);
	shell_set_bypass(shell, on_bytes, NULL);
	last_input = k_uptime_get();
}

int ui_call(const struct shell *sh, size_t argc, char **argv,
	    int (*fn)(const struct shell *sh, size_t argc, char **argv))
{
	struct command cmd = { .sh = sh, .argc = argc, .argv = argv, .fn = fn };
	struct event ev = { .type = EV_COMMAND, .command = &cmd };

	if (!atomic_get(&in_shell)) {
		return -EBUSY;
	}
	k_sem_init(&cmd.done, 0, 1);
	(void)k_msgq_put(&events, &ev, K_FOREVER);
	(void)k_sem_take(&cmd.done, K_FOREVER);
	return cmd.rc;
}

void ui_shell_end(void)
{
	shell_end = true;
}

void ui_shell(void)
{
	struct event ev;

	ui_audit(POSDB_EV_SHELL, 0);
	term_leave();
	atomic_set(&in_shell, 1);
	logs_mute(false);
	shell_set_bypass(shell, NULL, NULL);
	/* Prints the prompt after it, too. */
	shell_print(shell, "POS shell. `pos` lists the commands, `pos ui` "
		    "returns to the screens.");

	shell_end = false;
	while (!shell_end) {
		if (k_msgq_get(&events, &ev,
			       K_SECONDS(CONFIG_POS_AUTO_LOGOUT_S)) != 0) {
			break;
		}
		if (ev.type != EV_COMMAND) {
			continue;
		}
		ev.command->rc = ev.command->fn(ev.command->sh,
						ev.command->argc,
						ev.command->argv);
		if (shell_end) {
			/* Before the command returns, or the shell would
			 * print its prompt over the screen. */
			screens_on();
		}
		k_sem_give(&ev.command->done);
	}
	if (!shell_end) {
		screens_on();
	}
	k_msleep(50);
	term_enter(shell);
	/* Whoever is at the terminal now logs in anew. */
	ui_audit(POSDB_EV_LOGOUT, 0);
	logged_out = true;
}

/* -- the program ---------------------------------------------------------- */

static bool open_store(void)
{
	char text[12] = "";
	int rc = posdb_open();

	if (rc == 0) {
		return true;
	}
	ui_frame("STORE CANNOT BE OPENED", "E erase   any other key: try again");
	term_textf(5, 4, 72, TERM_BOLD, "The flash store cannot be opened: %s.",
		   rc == -ENOTSUP ? "its format is not one of this firmware"
				  : ui_error(rc));
	term_text(7, 4, 72, TERM_NORMAL,
		  "Nothing has been changed. Another firmware may still read it.");
	term_text(8, 4, 72, TERM_NORMAL,
		  "Erasing removes all products, operators, receipts and reports.");
	rc = ui_key();
	if ((rc == 'e' || rc == 'E') &&
	    ui_ask("ERASE EVERYTHING", "Type ERASE to confirm:", text,
		   sizeof(text), false) && strcmp(text, "ERASE") == 0) {
		ui_busy("Erasing...");
		(void)posdb_format();
	}
	return false;
}

static void main_menu(void)
{
	static const struct {
		const char *name;
		enum pos_right right;
		void (*run)(void);
	} entry[] = {
		{ "Sale", POS_MAY_SELL, scr_sale },
		{ "Products", POS_MAY_EDIT_PRODUCTS, scr_products },
		{ "Reports", POS_MAY_REPORT_OWN, scr_reports },
		{ "VAT rates", POS_MAY_ADMIN, scr_vat },
		{ "Operators", POS_MAY_ADMIN, scr_operators },
		{ "Settings", POS_MAY_ADMIN, scr_settings },
	};
	const char *items[ARRAY_SIZE(entry) + 2];
	int which[ARRAY_SIZE(entry)], n = 0;

	for (size_t i = 0; i < ARRAY_SIZE(entry); i++) {
		if (ui_may(entry[i].right)) {
			which[n] = i;
			items[n++] = entry[i].name;
		}
	}
	items[n] = "Change my PIN";
	items[n + 1] = "Log out";
	for (;;) {
		int i = ui_menu("MAIN MENU", items, n + 2);

		if (i < 0 || i == n + 1) {
			return;
		}
		if (i == n) {
			(void)scr_change_pin(&me);
		} else {
			entry[which[i]].run();
		}
	}
}

void ui_run(void)
{
	shell = shell_backend_uart_get_ptr();
	while (!shell_ready(shell)) {
		k_msleep(10);
	}
#if defined(CONFIG_POS_SCANNER_UART)
	int rc = scanner_start(on_scan);

	if (rc != 0) {
		LOG_ERR("no scanner: %d", rc);
	}
#endif
	screens_on();
	term_enter(shell);
	ui_frame("BALTA POS", "");
	ui_busy("Opening the store...");
	while (!open_store()) {
	}
	clock_guess();
	scr_login_init();
	posdb_audit(ui_now(), 0, POSDB_EV_START, 0);

	for (;;) {
		logged_in = false;
		logged_out = false;
		keep_session = false;
		scr_login(&me);
		logged_in = true;
		ui_audit(POSDB_EV_LOGIN, 0);

		if ((!me.must_change_pin || scr_change_pin(&me)) &&
		    (clock_known || scr_clock())) {
			main_menu();
		}
		if (!logged_out) {
			ui_audit(POSDB_EV_LOGOUT, 0);
		}
		memset(&me, 0, sizeof(me));
	}
}
