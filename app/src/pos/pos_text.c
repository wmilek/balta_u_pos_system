/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Numbers, dates and names as text, both ways.
 */

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "pos.h"

const char *pos_money_str(char buf[POS_MONEY_LEN], uint64_t cents)
{
	snprintf(buf, POS_MONEY_LEN, "%llu.%02u",
		 (unsigned long long)(cents / 100), (unsigned int)(cents % 100));
	return buf;
}

const char *pos_qty_str(char buf[POS_QTY_LEN], uint32_t qty, uint8_t unit)
{
	unsigned int whole = qty / POS_QTY_ONE, frac = qty % POS_QTY_ONE;

	if (unit == POS_UNIT_PIECE) {
		snprintf(buf, POS_QTY_LEN, "%u", whole);
	} else {
		snprintf(buf, POS_QTY_LEN, "%u.%03u", whole, frac);
	}
	return buf;
}

/* Days since 1970-01-01 and back, proleptic Gregorian. Years are counted from
 * March, which puts the leap day last. */
static uint32_t days_from_date(uint32_t y, uint32_t m, uint32_t d)
{
	uint32_t era_y, doy;

	y -= m <= 2;
	era_y = y % 400;
	doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
	return y / 400 * 146097 + era_y * 365 + era_y / 4 - era_y / 100 + doy -
	       719468;
}

static void date_from_days(uint32_t days, uint32_t *y, uint32_t *m, uint32_t *d)
{
	uint32_t z = days + 719468;
	uint32_t doe = z % 146097;
	uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	uint32_t mp = (5 * doy + 2) / 153;

	*d = doy - (153 * mp + 2) / 5 + 1;
	*m = mp < 10 ? mp + 3 : mp - 9;
	*y = yoe + z / 146097 * 400 + (*m <= 2);
}

const char *pos_time_str(char buf[POS_TIME_LEN], uint32_t time)
{
	uint32_t y, m, d, s = time % 86400;

	date_from_days(time / 86400, &y, &m, &d);
	snprintf(buf, POS_TIME_LEN, "%04u-%02u-%02u %02u:%02u",
		 (unsigned int)(y % 10000), (unsigned int)(m % 100),
		 (unsigned int)(d % 100), (unsigned int)(s / 3600),
		 (unsigned int)(s / 60 % 60));
	return buf;
}

int pos_parse_time(const char *s, uint32_t *out)
{
	static const char form[] = "dddd-dd-dd dd:dd";
	uint32_t y, m, d, hh, mm, ry, rm, rd, days;

	if (strlen(s) != sizeof(form) - 1) {
		return -EINVAL;
	}
	for (size_t i = 0; i < sizeof(form) - 1; i++) {
		if (form[i] == 'd' ? !isdigit((unsigned char)s[i])
				   : s[i] != form[i]) {
			return -EINVAL;
		}
	}
#define D2(i) ((uint32_t)(s[i] - '0') * 10u + (uint32_t)(s[(i) + 1] - '0'))
	y = D2(0) * 100 + D2(2);
	m = D2(5);
	d = D2(8);
	hh = D2(11);
	mm = D2(14);
#undef D2
	if (y < 2024 || y > 2099 || m < 1 || m > 12 || d < 1 || d > 31 ||
	    hh > 23 || mm > 59) {
		return -EINVAL;
	}
	/* 31 February survives the ranges above, but not a round trip. */
	days = days_from_date(y, m, d);
	date_from_days(days, &ry, &rm, &rd);
	if (ry != y || rm != m || rd != d) {
		return -EINVAL;
	}
	*out = days * 86400 + hh * 3600 + mm * 60;
	return 0;
}

int pos_parse_decimal(const char *s, uint8_t decimals, uint32_t max,
		      uint32_t *out)
{
	uint64_t v = 0;
	int after = -1;      /* digits after the point; -1 before it */
	bool any = false;

	for (; *s != '\0'; s++) {
		if ((*s == '.' || *s == ',') && after < 0 && decimals > 0) {
			after = 0;
			continue;
		}
		if (!isdigit((unsigned char)*s) || after == decimals) {
			return -EINVAL;
		}
		v = v * 10 + (uint64_t)(*s - '0');
		if (v > UINT32_MAX) {
			return -ERANGE;
		}
		any = true;
		after += after >= 0;
	}
	if (!any) {
		return -EINVAL;
	}
	for (int i = after < 0 ? 0 : after; i < decimals; i++) {
		v *= 10;
	}
	if (v > max) {
		return -ERANGE;
	}
	*out = (uint32_t)v;
	return 0;
}

static bool is_continuation(char c)
{
	return ((unsigned char)c & 0xc0) == 0x80;
}

size_t pos_text_width(const char *s)
{
	size_t n = 0;

	for (; *s != '\0'; s++) {
		n += !is_continuation(*s);
	}
	return n;
}

size_t pos_text_prefix(const char *s, size_t cols)
{
	size_t i = 0;

	for (; s[i] != '\0'; i++) {
		if (!is_continuation(s[i])) {
			if (cols == 0) {
				break;
			}
			cols--;
		}
	}
	return i;
}

bool pos_text_valid(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	while (*p != '\0') {
		int more;

		if (*p < 0x20 || *p == 0x7f) {
			return false;
		}
		if (*p < 0x80) {
			more = 0;
		} else if (*p >= 0xc2 && *p <= 0xdf) {
			more = 1;
			/* U+0080..U+009F are control characters too: some
			 * terminals act on them. */
			if (*p == 0xc2 && p[1] < 0xa0) {
				return false;
			}
		} else if (*p >= 0xe0 && *p <= 0xef) {
			more = 2;
			if (*p == 0xe0 && p[1] < 0xa0) {
				return false;
			}
		} else if (*p >= 0xf0 && *p <= 0xf4) {
			more = 3;
		} else {
			return false;
		}
		for (p++; more > 0; more--, p++) {
			if ((*p & 0xc0) != 0x80) {
				return false;
			}
		}
	}
	return true;
}

bool pos_text_contains(const char *haystack, const char *needle)
{
	size_t n = strlen(needle);

	for (;; haystack++) {
		size_t i = 0;

		while (i < n && haystack[i] != '\0' &&
		       tolower((unsigned char)haystack[i]) ==
			       tolower((unsigned char)needle[i])) {
			i++;
		}
		if (i == n) {
			return true;
		}
		if (*haystack == '\0') {
			return false;
		}
	}
}
