/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * See term.h. The key decoder and the use of the DEC line-drawing set follow
 * app_cbor_persondb/ui/term.c in baltadb (Apache-2.0).
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "term.h"

/* A cell is a code point, its attribute, and whether it is a line-drawing
 * character. */
#define CELL(cp, attr) ((uint32_t)(cp) | (uint32_t)(attr) << 21)
#define CELL_LINE      BIT(24)
#define CELL_CP(c)     ((c) & 0x1fffffu)
#define CELL_ATTR(c)   ((c) >> 21 & 7u)
#define BLANK          CELL(' ', TERM_NORMAL)

static const struct shell *shell;
static uint32_t want[TERM_ROWS][TERM_COLS];
static uint32_t have[TERM_ROWS][TERM_COLS];
static uint32_t saved[TERM_ROWS][TERM_COLS];
static int cur_row, cur_col, saved_row, saved_col;
static bool wipe_first;

/* -- bytes to the terminal ------------------------------------------------ */

static char out[128];
static size_t out_len;

static void send(void)
{
	if (out_len > 0) {
		out[out_len] = '\0';
		/* Never the text as the format: a name may hold a '%'. */
		shell_fprintf(shell, SHELL_NORMAL, "%s", out);
		out_len = 0;
	}
}

static void put(const char *s)
{
	size_t n = strlen(s);

	if (out_len + n >= sizeof(out)) {
		send();
	}
	memcpy(out + out_len, s, n);
	out_len += n;
}

static void put_cp(uint32_t cp)
{
	char s[5] = { 0 };

	if (cp < 0x80) {
		s[0] = (char)cp;
	} else if (cp < 0x800) {
		s[0] = (char)(0xc0 | cp >> 6);
		s[1] = (char)(0x80 | (cp & 0x3f));
	} else if (cp < 0x10000) {
		s[0] = (char)(0xe0 | cp >> 12);
		s[1] = (char)(0x80 | (cp >> 6 & 0x3f));
		s[2] = (char)(0x80 | (cp & 0x3f));
	} else {
		s[0] = (char)(0xf0 | cp >> 18);
		s[1] = (char)(0x80 | (cp >> 12 & 0x3f));
		s[2] = (char)(0x80 | (cp >> 6 & 0x3f));
		s[3] = (char)(0x80 | (cp & 0x3f));
	}
	put(s);
}

static void put_move(int row, int col)
{
	char s[16];

	snprintf(s, sizeof(s), "\x1b[%d;%dH", row, col);
	put(s);
}

static void put_style(uint32_t from, uint32_t to)
{
	static const char *const sgr[] = {
		[TERM_NORMAL]       = "\x1b[0m",
		[TERM_BOLD]         = "\x1b[0;1m",
		[TERM_DIM]          = "\x1b[0;2m",
		[TERM_REVERSE]      = "\x1b[0;7m",
		[TERM_BOLD_REVERSE] = "\x1b[0;1;7m",
	};

	if (CELL_ATTR(from) != CELL_ATTR(to)) {
		put(sgr[CELL_ATTR(to)]);
	}
	if ((from ^ to) & CELL_LINE) {
		put((to & CELL_LINE) ? "\x1b(0" : "\x1b(B");
	}
}

/* -- the screen ----------------------------------------------------------- */

static void blank(uint32_t screen[TERM_ROWS][TERM_COLS])
{
	for (int r = 0; r < TERM_ROWS; r++) {
		for (int c = 0; c < TERM_COLS; c++) {
			screen[r][c] = BLANK;
		}
	}
}

void term_flush(void)
{
	uint32_t style = BLANK;
	bool sent = false;

	if (wipe_first) {
		put("\x1b[0m\x1b(B\x1b[2J");
		blank(have);
		wipe_first = false;
	}
	for (int r = 0; r < TERM_ROWS; r++) {
		int end = TERM_COLS;       /* blank from here to the edge */
		int at = -1;               /* where the cursor is */

		while (end > 0 && want[r][end - 1] == BLANK) {
			end--;
		}
		for (int c = 0; c < TERM_COLS; c++) {
			if (want[r][c] == have[r][c]) {
				continue;
			}
			if (!sent) {
				put("\x1b[?25l\x1b[0m\x1b(B");
				sent = true;
			}
			if (at != c) {
				put_move(r + 1, c + 1);
			}
			put_style(style, want[r][c]);
			style = want[r][c];
			if (c >= end) {
				put("\x1b[K");
				memcpy(&have[r][c], &want[r][c],
				       (TERM_COLS - c) * sizeof(want[0][0]));
				break;
			}
			put_cp(CELL_CP(want[r][c]));
			have[r][c] = want[r][c];
			at = c + 1;
		}
	}
	if (sent) {
		put_style(style, BLANK);
	}
	if (cur_row > 0) {
		put_move(cur_row, cur_col);
		put("\x1b[?25h");
	} else {
		put("\x1b[?25l");
	}
	send();
}

void term_redraw(bool wipe)
{
	memset(have, 0xff, sizeof(have));      /* like no cell drawn */
	wipe_first = wipe;
}

void term_enter(const struct shell *sh)
{
	shell = sh;
	/* The alternate screen, where there is one, keeps what the shell has
	 * printed. */
	put("\x1b[?1049h");
	term_clear();
	term_redraw(true);
}

void term_leave(void)
{
	put("\x1b[0m\x1b(B\x1b[2J\x1b[H\x1b[?25h\x1b[?1049l");
	send();
}

void term_clear(void)
{
	blank(want);
	cur_row = 0;
}

void term_save(void)
{
	memcpy(saved, want, sizeof(saved));
	saved_row = cur_row;
	saved_col = cur_col;
}

void term_restore(void)
{
	memcpy(want, saved, sizeof(saved));
	cur_row = saved_row;
	cur_col = saved_col;
}

void term_cursor(int row, int col)
{
	cur_row = row;
	cur_col = MIN(col, TERM_COLS);
}

/* The next code point. Stored text is valid UTF-8; anything else shows as
 * '?', and so does a control character. */
static uint32_t next_cp(const char **s)
{
	const uint8_t *p = (const uint8_t *)*s;
	uint32_t cp;
	int more;

	if (*p < 0x80) {
		cp = *p;
		more = 0;
	} else if ((*p & 0xe0) == 0xc0) {
		cp = *p & 0x1f;
		more = 1;
	} else if ((*p & 0xf0) == 0xe0) {
		cp = *p & 0x0f;
		more = 2;
	} else if ((*p & 0xf8) == 0xf0) {
		cp = *p & 0x07;
		more = 3;
	} else {
		cp = '?';
		more = 0;
	}
	for (p++; more > 0; more--, p++) {
		if ((*p & 0xc0) != 0x80) {
			cp = '?';
			break;
		}
		cp = cp << 6 | (*p & 0x3f);
	}
	*s = (const char *)p;
	return cp < 0x20 || (cp >= 0x7f && cp < 0xa0) ? '?' : cp;
}

static void cell(int row, int col, uint32_t v)
{
	if (row >= 1 && row <= TERM_ROWS && col >= 1 && col <= TERM_COLS) {
		want[row - 1][col - 1] = v;
	}
}

void term_text(int row, int col, int width, enum term_attr attr, const char *s)
{
	for (int i = 0; i < width; i++) {
		cell(row, col + i, CELL(*s != '\0' ? next_cp(&s) : ' ', attr));
	}
}

void term_textf(int row, int col, int width, enum term_attr attr,
		const char *fmt, ...)
{
	char buf[TERM_COLS * 4 + 1];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	term_text(row, col, width, attr, buf);
}

void term_right(int row, int col, int width, enum term_attr attr, const char *s)
{
	int n = 0;

	for (const char *p = s; *p != '\0'; n++) {
		(void)next_cp(&p);
	}
	n = MIN(n, width);
	term_text(row, col, width - n, attr, "");
	term_text(row, col + width - n, n, attr, s);
}

/* The DEC line-drawing set has the corners at l k m j and the lines at q x.
 * Unlike the UTF-8 box characters it works in a terminal set to an 8-bit
 * character set. */
void term_box(int row, int col, int height, int width, const char *title)
{
	int bottom = row + height - 1, right = col + width - 1;

	for (int r = row; r <= bottom; r++) {
		for (int c = col; c <= right; c++) {
			bool h = r == row || r == bottom;
			bool v = c == col || c == right;
			char ch = h && v ? (r == row ? (c == col ? 'l' : 'k')
						     : (c == col ? 'm' : 'j'))
				  : h ? 'q' : v ? 'x' : ' ';

			cell(r, c, ch == ' ' ? BLANK
					     : CELL(ch, TERM_NORMAL) | CELL_LINE);
		}
	}
	if (title != NULL) {
		int n = 0;

		for (const char *p = title; *p != '\0'; n++) {
			(void)next_cp(&p);
		}
		term_textf(row, col + 2, MIN(n + 2, width - 4), TERM_BOLD,
			   " %s ", title);
	}
}

/* -- keys ----------------------------------------------------------------- */

static enum { GROUND, ESC, CSI, SS3, UTF8 } state;
static unsigned int param;
static bool param_done;        /* a ';' ended the first number */
static bool after_cr;
static uint32_t utf8_cp;
static int utf8_more;

bool term_key_pending(void)
{
	return state != GROUND;
}

int term_key_timeout(void)
{
	int key = state == ESC ? KEY_ESC : KEY_NONE;

	state = GROUND;
	return key;
}

static int csi_key(uint8_t c)
{
	switch (c) {
	case 'A': return KEY_UP;
	case 'B': return KEY_DOWN;
	case 'C': return KEY_RIGHT;
	case 'D': return KEY_LEFT;
	case 'H': return KEY_HOME;
	case 'F': return KEY_END;
	case '~':
		/* Home and End have two codes each, by terminal. */
		switch (param) {
		case 1: case 7: return KEY_HOME;
		case 3:         return KEY_DEL;
		case 4: case 8: return KEY_END;
		case 5:         return KEY_PGUP;
		case 6:         return KEY_PGDN;
		default:        return KEY_NONE;
		}
	default:
		return KEY_NONE;
	}
}

int term_key_feed(uint8_t c)
{
	bool was_cr = after_cr;

	after_cr = false;
	switch (state) {
	case ESC:
		if (c == '[' || c == 'O') {
			state = c == '[' ? CSI : SS3;
			param = 0;
			param_done = false;
			return KEY_NONE;
		}
		/* Esc and, within milliseconds, another key. Report the Esc
		 * and drop the other rather than return two keys. */
		state = GROUND;
		return KEY_ESC;
	case CSI:
		if (c >= '0' && c <= '9') {
			if (!param_done && param < 1000) {
				param = param * 10 + (c - '0');
			}
			return KEY_NONE;
		}
		if (c >= 0x20 && c <= 0x3f) {
			param_done = true;     /* modifiers are ignored */
			return KEY_NONE;
		}
		state = GROUND;
		return csi_key(c);
	case SS3:
		state = GROUND;
		param = 0;
		return csi_key(c);
	case UTF8:
		if ((c & 0xc0) == 0x80) {
			utf8_cp = utf8_cp << 6 | (c & 0x3f);
			if (--utf8_more > 0) {
				return KEY_NONE;
			}
			state = GROUND;
			return utf8_cp >= 0xa0 && utf8_cp < KEY_SPECIAL
				       ? (int)utf8_cp : KEY_NONE;
		}
		state = GROUND;
		break;
	case GROUND:
		break;
	}

	if (c >= 0xc2 && c <= 0xf4) {
		utf8_more = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
		utf8_cp = c & (0x3f >> utf8_more);
		state = UTF8;
		return KEY_NONE;
	}
	switch (c) {
	case 0x1b:
		state = ESC;
		return KEY_NONE;
	case '\r':
		after_cr = true;
		return KEY_ENTER;
	case '\n':
		return was_cr ? KEY_NONE : KEY_ENTER;   /* CR LF is one Enter */
	case 0x7f:
	case 0x08:
		return KEY_BACKSPACE;
	case KEY_TAB:
	case KEY_CTRL_L:
		return c;
	default:
		return c >= 0x20 && c < 0x7f ? c : KEY_NONE;
	}
}
