/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * POS business logic. No storage and no terminal: everything here works on
 * the structures of pos_types.h, so it is tested on its own.
 */

#ifndef POS_H_
#define POS_H_

#include <stddef.h>

#include "pos_types.h"

/* -- VAT (pos_vat.c) ------------------------------------------------------ */

/** VAT contained in @p gross at @p rate_bp, rounded half up. */
uint64_t pos_vat_of_gross(uint64_t gross, uint16_t rate_bp);

/** -EINVAL unless kind, rate and label fit together (zero-rated and exempt
 *  carry 0 %, every other kind more than 0 and at most 100 %). */
int pos_vat_rate_check(const struct pos_vat_rate *r);

const char *pos_vat_kind_str(uint8_t kind);

/** "23%", "5.5%", "0%" or "exempt". */
void pos_vat_rate_str(char *buf, size_t sz, uint8_t kind, uint16_t rate_bp);

/* -- receipt being sold (pos_cart.c) -------------------------------------- */

void pos_cart_reset(struct pos_receipt *r, uint8_t operator_number);

/**
 * @brief Add @p qty of a product, on its existing line if there is one.
 *
 * @retval 0          added; totals updated
 * @retval -EINVAL    quantity 0, too large, or a fraction of a piece
 * @retval -EACCES    product or rate not active
 * @retval -ENOSPC    POS_LINES_MAX lines used
 * @retval -EOVERFLOW the line or the receipt would exceed POS_TOTAL_MAX
 */
int pos_cart_add(struct pos_receipt *r, const struct pos_product *p,
		 const struct pos_vat_rate *rate, uint32_t qty);

/** Void line @p index (0-based). -EINVAL if there is none, -EALREADY if it is
 *  voided. */
int pos_cart_void(struct pos_receipt *r, uint8_t index);

/** Lines that are not voided. */
uint8_t pos_cart_live_lines(const struct pos_receipt *r);

/** Finish as paid. Cash: @p tendered must cover the total. Card: it is
 *  ignored. -EINVAL if it does not, or nothing is on the receipt. */
int pos_cart_pay(struct pos_receipt *r, enum pos_payment how,
		 uint32_t tendered, uint32_t time);

/** Finish as cancelled. The lines and the total stay, for the journal. */
void pos_cart_cancel(struct pos_receipt *r, uint32_t time);

/* -- reports (pos_report.c) ----------------------------------------------- */

void pos_totals_add(struct pos_totals *t, const struct pos_receipt *r);

#define POS_SALES_PRODUCTS 512

struct pos_product_sales {
	uint16_t plu;
	uint64_t qty;
	uint64_t total;
};

/** Sales by product, in PLU order. What does not fit goes to @c other. */
struct pos_sales_by_product {
	uint16_t n;
	struct pos_product_sales row[POS_SALES_PRODUCTS];
	uint64_t other;
};

struct pos_operator_sales {
	uint32_t n_paid;
	uint32_t n_cancelled;
	uint64_t total;
};

struct pos_sales_by_operator {
	struct pos_operator_sales op[POS_OPERATOR_MAX + 1];
};

void pos_sales_by_product_add(struct pos_sales_by_product *s,
			      const struct pos_receipt *r);
void pos_sales_by_operator_add(struct pos_sales_by_operator *s,
			       const struct pos_receipt *r);

/* -- barcodes (pos_barcode.c) --------------------------------------------- */

/**
 * @brief Bring a scanned or typed code to the one form that is stored.
 *
 * A number of 8, 12, 13 or 14 digits is a GTIN and must have a right check
 * digit. UPC-A (12 digits) becomes the EAN-13 it is equivalent to. Anything
 * else is kept as it is.
 *
 * @retval 0        @p out filled
 * @retval -EINVAL  empty, too long, or a character that is not printable ASCII
 * @retval -EBADMSG wrong check digit
 */
int pos_barcode_normalize(const char *in, char out[POS_BARCODE_MAX + 1]);

/** Remove what a scanner is set up to send around each code. Text without it
 *  is left as it is. */
void pos_scan_strip(char *code, const char *prefix, const char *suffix);

/* -- operators (pos_auth.c) ----------------------------------------------- */

enum pos_right {
	POS_MAY_SELL,
	POS_MAY_REPORT_OWN,     /* X report of one's own sales */
	POS_MAY_REPORT_ALL,
	POS_MAY_CLOSE_PERIOD,   /* Z report */
	POS_MAY_EDIT_PRODUCTS,
	POS_MAY_ADMIN,          /* operators, VAT rates, settings, shell */
};

bool pos_role_may(uint8_t role, enum pos_right right);
const char *pos_role_str(uint8_t role);

/** 4 to 8 digits. */
bool pos_pin_valid(const char *pin);

/** Set a new PIN with a fresh salt. -EINVAL if not valid, -EIO if the crypto
 *  library fails. */
int pos_pin_set(struct pos_operator *op, const char *pin);

bool pos_pin_matches(const struct pos_operator *op, const char *pin);

/** Seconds an operator is locked after @p failed wrong PINs in a row: none
 *  before the third, then 30 s doubling up to an hour. */
uint32_t pos_lockout_s(uint8_t failed);

/* -- text (pos_text.c) ---------------------------------------------------- */

/** Largest sizes: "18446744073709551.61", "9999.999", "2026-12-26 10:30". */
#define POS_MONEY_LEN 24
#define POS_QTY_LEN   12
#define POS_TIME_LEN  17

const char *pos_money_str(char buf[POS_MONEY_LEN], uint64_t cents);

/** Pieces without decimals, kg with three. */
const char *pos_qty_str(char buf[POS_QTY_LEN], uint32_t qty, uint8_t unit);

/** "YYYY-MM-DD HH:MM" */
const char *pos_time_str(char buf[POS_TIME_LEN], uint32_t time);

/**
 * @brief Parse a decimal number with '.' or ',' into units of 10^-decimals.
 *
 * -EINVAL for anything but digits with at most @p decimals after the point,
 * -ERANGE above @p max.
 */
int pos_parse_decimal(const char *s, uint8_t decimals, uint32_t max,
		      uint32_t *out);

/** Parse "YYYY-MM-DD HH:MM", from 2024 to 2099. -EINVAL if it is not a valid
 *  date and time. */
int pos_parse_time(const char *s, uint32_t *out);

/** Columns a UTF-8 string takes, one per character. */
size_t pos_text_width(const char *s);

/** Bytes of the longest prefix of @p s that is at most @p cols characters. */
size_t pos_text_prefix(const char *s, size_t cols);

/** True if @p s is valid UTF-8 with no control characters. */
bool pos_text_valid(const char *s);

/** ASCII case-insensitive substring search. */
bool pos_text_contains(const char *haystack, const char *needle);

/* -- printing (pos_print.c) ----------------------------------------------- */

#define POS_PAPER_COLS 40

/** Where printed lines go: the screen, the shell, or a real printer. */
struct pos_paper {
	void (*line)(struct pos_paper *p, const char *text);
	/** Optional: false skips the work of formatting a line nobody will
	 *  see. */
	bool (*wanted)(struct pos_paper *p);
};

typedef const char *(*pos_name_fn)(uint16_t number);

void pos_print_receipt(struct pos_paper *p, const struct pos_shop *shop,
		       const struct pos_receipt *r);

/** @p title is "X REPORT" or "Z REPORT"; @p number 0 prints none. */
void pos_print_totals(struct pos_paper *p, const struct pos_shop *shop,
		      const char *title, uint32_t number, uint32_t time,
		      uint8_t operator_number, const struct pos_totals *t);

void pos_print_by_product(struct pos_paper *p, const struct pos_shop *shop,
			  const char *subtitle,
			  const struct pos_sales_by_product *s,
			  pos_name_fn name);

void pos_print_by_operator(struct pos_paper *p, const struct pos_shop *shop,
			   const char *subtitle,
			   const struct pos_sales_by_operator *s,
			   pos_name_fn name);

#endif /* POS_H_ */
