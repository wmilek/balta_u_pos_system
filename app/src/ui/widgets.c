/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "ui.h"

bool ui_edit(char *text, size_t size, int key)
{
	size_t n = strlen(text);

	if (key == KEY_BACKSPACE) {
		/* A whole character. */
		while (n > 0 && ((uint8_t)text[n - 1] & 0xc0) == 0x80) {
			n--;
		}
		text[n > 0 ? n - 1 : 0] = '\0';
		return true;
	}
	if (key == KEY_DEL) {
		text[0] = '\0';
		return true;
	}
	if (key < 0x20 || key >= KEY_SPECIAL) {
		return false;
	}
	if (key < 0x80) {
		if (n + 1 < size) {
			text[n] = (char)key;
			text[n + 1] = '\0';
		}
	} else {
		char u[5] = { 0 };

		if (key < 0x800) {
			u[0] = (char)(0xc0 | key >> 6);
			u[1] = (char)(0x80 | (key & 0x3f));
		} else if (key < 0x10000) {
			u[0] = (char)(0xe0 | key >> 12);
			u[1] = (char)(0x80 | (key >> 6 & 0x3f));
			u[2] = (char)(0x80 | (key & 0x3f));
		} else {
			u[0] = (char)(0xf0 | key >> 18);
			u[1] = (char)(0x80 | (key >> 12 & 0x3f));
			u[2] = (char)(0x80 | (key >> 6 & 0x3f));
			u[3] = (char)(0x80 | (key & 0x3f));
		}
		if (n + strlen(u) < size) {
			strcat(text, u);
		}
	}
	return true;
}

bool ui_confirm(const char *fmt, ...)
{
	char text[128];
	va_list ap;
	int w, col;

	va_start(ap, fmt);
	vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	w = CLAMP((int)pos_text_width(text) + 6, 30, 76);
	col = (TERM_COLS - w) / 2 + 1;
	for (;;) {
		int key;

		term_box(9, col, 6, w, "Please confirm");
		term_text(11, col + 3, w - 6, TERM_BOLD, text);
		term_text(12, col + 3, w - 6, TERM_NORMAL, "Y yes    N no");
		term_cursor(0, 0);
		key = ui_key();
		if (key == 'y' || key == 'Y') {
			return true;
		}
		if (key == 'n' || key == 'N' || key == KEY_ESC) {
			return false;
		}
	}
}

bool ui_ask(const char *title, const char *label, char *text, size_t size,
	    bool scan)
{
	for (;;) {
		int key;

		term_box(9, 15, 6, 52, title);
		term_text(11, 18, 46, TERM_NORMAL, label);
		term_text(12, 18, 46, TERM_REVERSE, text);
		term_cursor(12, 18 + (int)MIN(pos_text_width(text), 45));
		key = ui_key();
		if (key == KEY_ENTER) {
			return true;
		}
		if (key == KEY_ESC) {
			return false;
		}
		if (key == KEY_SCAN && scan && strlen(ui_scan()) < size) {
			strcpy(text, ui_scan());
			return true;
		}
		(void)ui_edit(text, size, key);
	}
}

/* -- form ----------------------------------------------------------------- */

static void choice_step(struct ui_field *f, int by)
{
	int v = f->value;

	do {
		v = (v + by + f->n_choices) % f->n_choices;
	} while (f->choice(v) == NULL && v != f->value);
	f->value = v;
}

static int focus_step(const struct ui_field *f, int n, int at, int by)
{
	int i = at;

	do {
		i = (i + by + n) % n;
	} while (f[i].kind == UI_INFO && i != at);
	return i;
}

bool ui_form(const char *title, struct ui_field *f, int n,
	     const char *(*submit)(struct ui_field *f, int *focus))
{
	int focus = f[0].kind == UI_INFO ? focus_step(f, n, 0, 1) : 0;
	int last = focus_step(f, n, 0, -1);

	for (;;) {
		struct ui_field *cur;
		int key;

		ui_frame(title, "Up/Down move  Left/Right choose  Del clear  "
			 "Enter next, save  Esc cancel");
		for (int i = 0; i < n; i++) {
			int row = 4 + 2 * i;
			enum term_attr a = i == focus ? TERM_REVERSE
						      : TERM_NORMAL;
			const char *s = f[i].text;
			char stars[POS_PIN_MAX + 1];

			term_text(row, 4, 22, i == focus ? TERM_BOLD
							 : TERM_NORMAL,
				  f[i].label);
			switch (f[i].kind) {
			case UI_CHOICE:
				term_textf(row, 27, 44, a, "< %s >",
					   f[i].choice(f[i].value));
				break;
			case UI_PIN:
				memset(stars, '*', sizeof(stars));
				stars[MIN(strlen(s), POS_PIN_MAX)] = '\0';
				s = stars;
				__fallthrough;
			default:
				term_text(row, 27, 44, a, s);
				if (i == focus) {
					term_cursor(row, 27 +
						(int)pos_text_width(s));
				}
				break;
			}
		}
		key = ui_key();
		cur = &f[focus];

		switch (key) {
		case KEY_ESC:
			return false;
		case KEY_UP:
			focus = focus_step(f, n, focus, -1);
			break;
		case KEY_DOWN:
		case KEY_TAB:
			focus = focus_step(f, n, focus, 1);
			break;
		case KEY_ENTER:
			if (focus != last) {
				focus = focus_step(f, n, focus, 1);
				break;
			}
			ui_busy("Saving...");
			{
				const char *wrong = submit(f, &focus);

				if (wrong == NULL) {
					return true;
				}
				ui_say("%s", wrong);
			}
			break;
		case KEY_SCAN:
			for (int i = 0; i < n; i++) {
				if (f[i].scan && strlen(ui_scan()) < f[i].size) {
					strcpy(f[i].text, ui_scan());
					focus = i;
				}
			}
			break;
		default:
			if (cur->kind == UI_CHOICE) {
				if (key == KEY_LEFT) {
					choice_step(cur, -1);
				} else if (key == KEY_RIGHT || key == ' ') {
					choice_step(cur, 1);
				}
			} else {
				(void)ui_edit(cur->text, cur->size, key);
			}
			break;
		}
	}
}

/* -- list ----------------------------------------------------------------- */

int ui_list_key(struct ui_list *l)
{
	for (;;) {
		int key;

		l->sel = CLAMP(l->sel, 0, MAX(l->count - 1, 0));
		l->top = CLAMP(l->top, MAX(l->sel - UI_LIST_ROWS + 1, 0), l->sel);

		ui_frame(l->title, l->hints);
		term_text(3, 2, TERM_COLS - 2, TERM_BOLD, l->head);
		if (l->count == 0) {
			term_text(6, 4, TERM_COLS - 6, TERM_NORMAL, l->empty);
		} else {
			term_textf(22, 60, 19, TERM_DIM, "%8d of %d", l->sel + 1,
				   l->count);
		}
		for (int i = 0; i < UI_LIST_ROWS && l->top + i < l->count; i++) {
			enum term_attr a = l->top + i == l->sel ? TERM_REVERSE
								: TERM_NORMAL;

			term_text(4 + i, 1, TERM_COLS, a, "");
			l->row(l->top + i, 4 + i, a);
		}

		key = ui_key();
		switch (key) {
		case KEY_UP:
			l->sel--;
			break;
		case KEY_DOWN:
			l->sel++;
			break;
		case KEY_PGUP:
			l->sel -= UI_LIST_ROWS;
			break;
		case KEY_PGDN:
			l->sel += UI_LIST_ROWS;
			break;
		case KEY_HOME:
			l->sel = 0;
			break;
		case KEY_END:
			l->sel = l->count - 1;
			break;
		default:
			return key;
		}
	}
}

/* -- printed paper -------------------------------------------------------- */

#define PAPER_ROWS 19

struct screen_paper {
	struct pos_paper paper;
	int line;
	int top;
};

static bool paper_wanted(struct pos_paper *p)
{
	const struct screen_paper *sp = CONTAINER_OF(p, struct screen_paper,
						     paper);

	/* One line early, for callers that ask once and print two. */
	return sp->line >= sp->top - 1 && sp->line < sp->top + PAPER_ROWS;
}

static void paper_line(struct pos_paper *p, const char *text)
{
	struct screen_paper *sp = CONTAINER_OF(p, struct screen_paper, paper);
	int row = sp->line++ - sp->top;

	if (row >= 0 && row < PAPER_ROWS) {
		term_text(3 + row, 20, POS_PAPER_COLS, TERM_NORMAL, text);
	}
}

void ui_paper(const char *title, void (*print)(struct pos_paper *p))
{
	struct screen_paper sp = {
		.paper = { .line = paper_line, .wanted = paper_wanted },
	};

	for (;;) {
		int most;

		ui_frame(title, "Up/Down PgUp/PgDn scroll   Esc back");
		term_box(2, 18, PAPER_ROWS + 2, POS_PAPER_COLS + 4, NULL);
		sp.line = 0;
		print(&sp.paper);
		most = MAX(sp.line - PAPER_ROWS, 0);
		if (sp.top > most) {
			sp.top = most;
			continue;
		}
		if (sp.top < most) {
			term_text(2 + PAPER_ROWS + 1, 36, 8, TERM_BOLD, " more ");
		}

		switch (ui_key()) {
		case KEY_UP:
			sp.top = MAX(sp.top - 1, 0);
			break;
		case KEY_DOWN:
			sp.top++;
			break;
		case KEY_PGUP:
			sp.top = MAX(sp.top - PAPER_ROWS, 0);
			break;
		case KEY_PGDN:
		case ' ':
			sp.top += PAPER_ROWS;
			break;
		case KEY_HOME:
			sp.top = 0;
			break;
		case KEY_END:
			sp.top = most;
			break;
		case KEY_ESC:
		case KEY_ENTER:
			return;
		default:
			break;
		}
	}
}

int ui_menu(const char *title, const char *const *items, int n)
{
	int sel = 0;

	for (;;) {
		int key;

		ui_frame(title, "1-9 or Up/Down and Enter choose   Esc back");
		for (int i = 0; i < n; i++) {
			term_textf(5 + 2 * i, 25, 30,
				   i == sel ? TERM_REVERSE : TERM_NORMAL,
				   "  %d  %s", i + 1, items[i]);
		}
		key = ui_key();
		if (key >= '1' && key < '1' + n) {
			return key - '1';
		}
		switch (key) {
		case KEY_UP:
			sel = (sel + n - 1) % n;
			break;
		case KEY_DOWN:
			sel = (sel + 1) % n;
			break;
		case KEY_ENTER:
			return sel;
		case KEY_ESC:
			return -1;
		default:
			break;
		}
	}
}
