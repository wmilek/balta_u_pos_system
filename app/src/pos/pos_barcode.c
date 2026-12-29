/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include "pos.h"

/* The GTIN rule for every length: from the right, digits weigh 1, 3, 1, ...
 * and the sum is a multiple of 10. */
static bool gtin_ok(const char *s, size_t n)
{
	unsigned int sum = 0;

	for (size_t i = 0; i < n; i++) {
		sum += (unsigned int)(s[n - 1 - i] - '0') * (i % 2 ? 3u : 1u);
	}
	return sum % 10 == 0;
}

int pos_barcode_normalize(const char *in, char out[POS_BARCODE_MAX + 1])
{
	size_t n = strlen(in);
	bool digits = true;

	if (n == 0 || n > POS_BARCODE_MAX) {
		return -EINVAL;
	}
	for (size_t i = 0; i < n; i++) {
		if (in[i] <= 0x20 || in[i] > 0x7e) {
			return -EINVAL;
		}
		digits = digits && in[i] >= '0' && in[i] <= '9';
	}
	if (digits && (n == 8 || n == 12 || n == 13 || n == 14)) {
		if (!gtin_ok(in, n)) {
			return -EBADMSG;
		}
		if (n == 12) {
			out[0] = '0';
			memcpy(out + 1, in, n + 1);
			return 0;
		}
	}
	memmove(out, in, n + 1);
	return 0;
}

void pos_scan_strip(char *code, const char *prefix, const char *suffix)
{
	size_t n = strlen(code), np = strlen(prefix), ns = strlen(suffix);

	if (ns > 0 && n >= ns && strcmp(code + n - ns, suffix) == 0) {
		n -= ns;
		code[n] = '\0';
	}
	if (np > 0 && strncmp(code, prefix, np) == 0) {
		memmove(code, code + np, n - np + 1);
	}
}
