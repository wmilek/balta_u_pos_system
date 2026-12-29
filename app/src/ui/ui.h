/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * What the screens share. Everything here runs on one thread, so a screen is
 * an ordinary function: draw, wait for a key, act, return when done.
 */

#ifndef UI_H_
#define UI_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pos.h"
#include "posdb.h"
#include "term.h"

/** The whole user interface. Does not return. */
void ui_run(void);

/* -- session (ui.c) ------------------------------------------------------- */

/** The operator logged in. */
const struct pos_operator *ui_me(void);
bool ui_may(enum pos_right right);

/** Date and time, or the best guess until someone has set it. */
uint32_t ui_now(void);
bool ui_clock_known(void);
void ui_clock_set(uint32_t time);

void ui_audit(enum posdb_event_type type, uint32_t arg);

/** While true, running out of time locks the screen instead of logging the
 *  operator out: there is an unfinished receipt. */
void ui_keep_session(bool keep);

/** Leave the screens for the shell, until `pos ui` or the logout time. */
void ui_shell(void);

/** Text for an error code of posdb. */
const char *ui_error(int rc);

/* -- input and frame (ui.c) ----------------------------------------------- */

/**
 * @brief Show what has been drawn and wait for a key.
 *
 * KEY_SCAN: a code came from the scanner, ui_scan() has it. After an
 * automatic logout this returns KEY_ESC every time, so every screen must end
 * after some number of those.
 */
int ui_key(void);
const char *ui_scan(void);

/** Have the next ui_key() return @p key at once. */
void ui_unget(int key);

/** Start a screen: blank, with a title and one line of key hints. */
void ui_frame(const char *title, const char *hints);

/** Message above the hints, shown until the next key. */
void ui_say(const char *fmt, ...) __printf_like(1, 2);

/** ui_say() what went wrong with @p what. */
void ui_say_error(const char *what, int rc);

/** Show at once, for something that takes a while. */
void ui_busy(const char *text);

/* -- widgets (widgets.c) -------------------------------------------------- */

/** Apply a key to a line of text of at most @p size - 1 bytes. True if it was
 *  an editing key. Del clears the line. */
bool ui_edit(char *text, size_t size, int key);

/** Y or N. */
bool ui_confirm(const char *fmt, ...) __printf_like(1, 2);

/** One line of input in a dialog. @p text is the default. False on Esc. A
 *  scanned code is taken as input if @p scan. */
bool ui_ask(const char *title, const char *label, char *text, size_t size,
	    bool scan);

enum ui_field_kind {
	UI_TEXT,
	UI_PIN,
	UI_CHOICE,
	UI_INFO,                /* cannot be changed */
};

struct ui_field {
	const char *label;
	enum ui_field_kind kind;
	char *text;             /* all but UI_CHOICE */
	size_t size;
	const char *(*choice)(int i); /* UI_CHOICE; NULL for one not offered */
	int n_choices;
	int value;
	bool scan;              /* a scanned code goes here */
};

/**
 * @brief Let the user fill in @p f. Enter on the last field submits.
 *
 * @p submit checks and stores. It returns NULL when done, or what is wrong,
 * and may move the cursor by setting @p *focus.
 *
 * @return false if left with Esc
 */
bool ui_form(const char *title, struct ui_field *f, int n,
	     const char *(*submit)(struct ui_field *f, int *focus));

struct ui_list {
	const char *title;
	const char *hints;
	const char *head;       /* column titles */
	const char *empty;      /* text for a list without rows */
	int count;
	int sel;
	int top;
	void (*row)(int index, int screen_row, enum term_attr attr);
};

#define UI_LIST_ROWS 17

/** Show a list, move around in it, and return any other key. */
int ui_list_key(struct ui_list *l);

/** Show something printed. @p print is called for every redraw. */
void ui_paper(const char *title, void (*print)(struct pos_paper *p));

/** A menu. Entries are chosen with their number, or arrows and Enter.
 *  @return the index, or -1 for Esc */
int ui_menu(const char *title, const char *const *items, int n);

/* -- screens -------------------------------------------------------------- */

/** Returns with an operator logged in. */
void scr_login(struct pos_operator *me);
/** Ask for @p me's PIN until it is right. */
void scr_locked(struct pos_operator *me);
void scr_login_init(void);
/** False on Esc. */
bool scr_change_pin(struct pos_operator *me);
bool scr_clock(void);

void scr_sale(void);
void scr_products(void);
/** Search and choose a product. 0 for none. */
uint16_t scr_pick_product(void);
void scr_reports(void);
void scr_vat(void);
void scr_operators(void);
void scr_settings(void);

/** Add demonstration products and operators, where nothing has their number
 *  yet. @return how many products, or an error */
int demo_load(void);

/* -- shell commands (shell_cmds.c, reports) ------------------------------- */

/** Run @p fn on the UI thread, from a shell command. -EBUSY while the screens
 *  are on. */
int ui_call(const struct shell *sh, size_t argc, char **argv,
	    int (*fn)(const struct shell *sh, size_t argc, char **argv));

/** Have the UI thread go back to the screens after the current command. */
void ui_shell_end(void);

/** Add up the receipts of a period; the open one for 0. */
int rep_totals(uint32_t z_number, uint8_t only_operator, struct pos_totals *t);
int rep_print_products(struct pos_paper *p, uint32_t z_number);
int rep_print_operators(struct pos_paper *p, uint32_t z_number);
void rep_event_str(char *buf, size_t sz, const struct posdb_event *ev);

#endif /* UI_H_ */
