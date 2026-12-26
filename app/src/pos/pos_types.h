/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * The domain model: what the business logic computes and posdb stores.
 * Money is in cents, rates in basis points, quantities in thousandths.
 */

#ifndef POS_TYPES_H_
#define POS_TYPES_H_

#include <stdbool.h>
#include <stdint.h>

#define POS_NAME_MAX     32  /* bytes of UTF-8, without the terminator */
#define POS_BARCODE_MAX  20
#define POS_HEADER_LINES 3
#define POS_HEADER_MAX   38
#define POS_CURRENCY_MAX 3
#define POS_VAT_LABEL_MAX 15

#define POS_PLU_MAX      9999u
#define POS_OPERATOR_MAX 99u
#define POS_VAT_SLOTS    7
#define POS_LINES_MAX    40

#define POS_QTY_ONE      1000u        /* one piece, or 1 kg */
#define POS_QTY_MAX      9999999u     /* 9999.999 */
#define POS_PRICE_MAX    9999999u     /* 99 999.99 */
#define POS_TOTAL_MAX    99999999u    /* 999 999.99, one receipt */

#define POS_PIN_MIN      4
#define POS_PIN_MAX      8
#define POS_SALT_LEN     16
#define POS_HASH_LEN     32

enum pos_vat_kind {
	POS_VAT_STANDARD,
	POS_VAT_REDUCED,
	POS_VAT_SUPER_REDUCED,
	POS_VAT_ZERO,      /* taxable at 0 % */
	POS_VAT_EXEMPT,    /* outside VAT: reported apart from zero-rated */
	POS_VAT_KINDS
};

/** One rate slot. Its letter is 'A' + index. */
struct pos_vat_rate {
	bool     active;
	uint8_t  kind;                 /* enum pos_vat_kind */
	uint16_t rate_bp;              /* 2300 = 23.00 % */
	char     label[POS_VAT_LABEL_MAX + 1];
};

enum pos_unit {
	POS_UNIT_PIECE,
	POS_UNIT_KG,
	POS_UNITS
};

struct pos_product {
	uint16_t plu;                  /* 1..POS_PLU_MAX */
	char     name[POS_NAME_MAX + 1];
	char     barcode[POS_BARCODE_MAX + 1]; /* normalized; "" for none */
	uint32_t price;                /* gross */
	uint8_t  vat;                  /* rate slot */
	uint8_t  unit;                 /* enum pos_unit */
	bool     active;
	uint32_t changed;              /* time of the last change */
};

enum pos_role {
	POS_ROLE_CASHIER,
	POS_ROLE_MANAGER,
	POS_ROLE_ADMIN,
	POS_ROLES
};

struct pos_operator {
	uint8_t  number;               /* 1..POS_OPERATOR_MAX */
	char     name[POS_NAME_MAX + 1];
	uint8_t  role;                 /* enum pos_role */
	uint8_t  salt[POS_SALT_LEN];
	uint8_t  hash[POS_HASH_LEN];
	uint8_t  failed;               /* wrong PINs since the last login */
	bool     must_change_pin;
	bool     active;
};

struct pos_line {
	uint16_t plu;
	char     name[POS_NAME_MAX + 1];
	uint32_t qty;
	uint32_t price;
	uint32_t total;
	uint16_t rate_bp;
	uint8_t  vat;                  /* rate slot */
	uint8_t  vat_kind;
	uint8_t  unit;
	bool     voided;
};

/** Totals of one rate. In a receipt or report, row i belongs to slot i. */
struct pos_vat_row {
	bool     used;
	uint8_t  kind;
	uint16_t rate_bp;
	uint64_t gross;
	uint64_t net;
	uint64_t vat;
};

enum pos_receipt_status {
	POS_RECEIPT_PAID,
	POS_RECEIPT_CANCELLED,
	POS_RECEIPT_STATUSES
};

enum pos_payment {
	POS_PAY_NONE,                  /* cancelled receipts */
	POS_PAY_CASH,
	POS_PAY_CARD,
	POS_PAYMENTS
};

struct pos_receipt {
	uint32_t number;
	uint32_t z_number;             /* the period it belongs to */
	uint32_t time;                 /* seconds since 1970, local time */
	uint8_t  operator_number;
	uint8_t  status;
	uint8_t  payment;
	uint8_t  n_lines;
	uint32_t total;
	uint32_t tendered;
	uint32_t change;
	struct pos_vat_row vat[POS_VAT_SLOTS];
	struct pos_line    line[POS_LINES_MAX];
};

/** Totals over a set of receipts: the body of X and Z reports. */
struct pos_totals {
	uint32_t n_paid;
	uint32_t n_cancelled;
	uint32_t first_number;         /* 0 when there are no receipts */
	uint32_t last_number;
	uint32_t first_time;
	uint32_t last_time;
	uint64_t total;
	uint64_t cash;
	uint64_t card;
	uint64_t cancelled;            /* value of cancelled receipts */
	struct pos_vat_row vat[POS_VAT_SLOTS];
};

struct pos_zreport {
	uint32_t number;
	uint32_t time;
	uint8_t  operator_number;
	struct pos_totals totals;
};

struct pos_shop {
	char header[POS_HEADER_LINES][POS_HEADER_MAX + 1];
	char currency[POS_CURRENCY_MAX + 1];
};

static inline char pos_vat_letter(uint8_t slot)
{
	return (char)('A' + slot);
}

#endif /* POS_TYPES_H_ */
