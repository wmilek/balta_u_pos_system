/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * An 80x24 VT100 screen on the shell's UART, and key decoding. The only file
 * that knows escape sequences. Works in picocom, minicom, screen and PuTTY.
 *
 * Drawing changes a copy of the screen in RAM; term_flush() sends the cells
 * that differ from what the terminal shows. So a screen can be drawn anew for
 * every key, and only the changes cross the serial line.
 */

#ifndef TERM_H_
#define TERM_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/shell/shell.h>

#define TERM_ROWS 24
#define TERM_COLS 80

enum term_attr {
	TERM_NORMAL,
	TERM_BOLD,
	TERM_DIM,
	TERM_REVERSE,
	TERM_BOLD_REVERSE,
};

/** Rows and columns count from 1. Drawing outside the screen is cut off. */

void term_enter(const struct shell *sh);
void term_leave(void);

/** Blank the copy in RAM, and hide the cursor. */
void term_clear(void);

/** Draw UTF-8 text cut or padded to exactly @p width columns. */
void term_text(int row, int col, int width, enum term_attr attr, const char *s);
void term_textf(int row, int col, int width, enum term_attr attr,
		const char *fmt, ...) __printf_like(5, 6);

/** As term_text(), at the right edge of the field. */
void term_right(int row, int col, int width, enum term_attr attr, const char *s);

void term_box(int row, int col, int height, int width, const char *title);

/** Show the cursor here; row 0 hides it. */
void term_cursor(int row, int col);

/** Send the changes. */
void term_flush(void);

/** Have the next term_flush() send every cell; @p wipe the terminal first. */
void term_redraw(bool wipe);

/** Keep the screen while something else covers it. One level deep. */
void term_save(void);
void term_restore(void);

/** Keys: a printable character is its Unicode code point. */
enum term_key {
	KEY_NONE = 0,
	KEY_CTRL_L = 0x0c,
	KEY_TAB = 0x09,
	KEY_ENTER = 0x0d,
	KEY_ESC = 0x1b,

	KEY_SPECIAL = 0x110000,     /* past the last code point */
	KEY_BACKSPACE,
	KEY_UP,
	KEY_DOWN,
	KEY_LEFT,
	KEY_RIGHT,
	KEY_HOME,
	KEY_END,
	KEY_PGUP,
	KEY_PGDN,
	KEY_DEL,
	KEY_SCAN,                   /* a barcode: see ui_scan() */
};

/** @return the key this byte completes, or KEY_NONE. */
int term_key_feed(uint8_t c);

/** An escape sequence may be under way: Esc alone and the start of an arrow
 *  key look the same until the next byte comes, or does not. */
bool term_key_pending(void);

/** Nothing came: KEY_ESC if it was that key. */
int term_key_timeout(void);

#endif /* TERM_H_ */
