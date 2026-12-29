/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * posdb: everything the POS stores, in the POS's own terms. Nothing above
 * this header knows about blobs, containers or CBOR (DESIGN.md section 4).
 *
 * One store per image. Every call must come from one thread at a time: the
 * containers below share their working buffers.
 *
 * Errors every call may return: -EIO flash error or unreadable data,
 * -ENOSPC flash full, -ENODEV not open. Others are listed per call.
 */

#ifndef POSDB_H_
#define POSDB_H_

#include "pos_types.h"

/* -- life cycle ----------------------------------------------------------- */

/**
 * @brief Open the store. On blank flash, create it: the configured VAT rates,
 *        and operator 1 "Admin" with PIN 1234, to be changed at first login.
 *
 * Finishes whatever a power cut interrupted.
 *
 * @retval -ENOTSUP written by a newer firmware, or not by a POS at all; the
 *                  flash is left as it was
 */
int posdb_open(void);

void posdb_close(void);

/** Erase everything, other applications' data on the partition included.
 *  Only while closed; posdb_open() then creates a new store. */
int posdb_format(void);

/** One step of background work: removing the receipts of old periods while
 *  they exceed their budget. @return 1 if there is more, 0 if not. */
int posdb_idle(void);

/** Latest time known to have been: where the clock restarts after a reboot. */
uint32_t posdb_last_time(void);
int posdb_clock_save(uint32_t time);

/* -- shop and VAT rates --------------------------------------------------- */

const struct pos_shop *posdb_shop(void);
int posdb_shop_set(const struct pos_shop *shop);

/** Rate slot 0..POS_VAT_SLOTS-1, active or not. */
const struct pos_vat_rate *posdb_vat(uint8_t slot);

/**
 * @retval -EINVAL     kind and rate do not fit together
 * @retval -EBUSY      kind or rate would change while the open period has
 *                     receipts: a period has one rate per letter, so make a
 *                     Z report first
 * @retval -EADDRINUSE would be switched off while a product uses it
 */
int posdb_vat_set(uint8_t slot, const struct pos_vat_rate *rate);

/* -- products ------------------------------------------------------------- */

/** @retval -ENOENT no such product */
int posdb_product_get(uint16_t plu, struct pos_product *out);

/** First product with a PLU of @p from or more. @retval -ENODATA none */
int posdb_product_next(uint16_t from, struct pos_product *out);

/** @p code as scanned. @retval -ENOENT unknown · -EINVAL, -EBADMSG as for
 *  pos_barcode_normalize() */
int posdb_product_by_barcode(const char *code, struct pos_product *out);

/**
 * @brief Add or replace a product. Its barcode is stored normalized.
 *
 * @retval -EINVAL  a field is out of range, or the VAT rate is not active
 * @retval -EBADMSG wrong check digit in the barcode
 * @retval -EEXIST  another product has the barcode; @p owner (may be NULL) is
 *                  its PLU
 */
int posdb_product_put(const struct pos_product *p, uint16_t *owner);

int posdb_product_delete(uint16_t plu);

/** Build the barcode index anew from the products. */
int posdb_barcodes_rebuild(void);

/* -- operators ------------------------------------------------------------ */

int posdb_operator_get(uint8_t number, struct pos_operator *out);
int posdb_operator_next(uint8_t from, struct pos_operator *out);

/** @retval -EPERM no active admin would be left */
int posdb_operator_put(const struct pos_operator *op);
int posdb_operator_delete(uint8_t number);

/* -- receipts ------------------------------------------------------------- */

struct posdb_period {
	uint32_t z_number;      /* the Z report that will close it */
	uint32_t first_receipt;
	uint32_t n_receipts;
	uint32_t bytes;         /* stored receipts, this period */
	uint32_t closed_bytes;  /* and all closed ones still stored */
	uint32_t oldest_z;      /* first period whose receipts are stored */
};

void posdb_period(struct posdb_period *out);

/** 0 if the open period takes one more receipt, of any size. -EDQUOT if it is
 *  full. To be asked before selling, so that no receipt gets stuck. */
int posdb_receipt_check(void);

/**
 * @brief Store a finished receipt. Fills in its number and period.
 *
 * Atomic: after a power cut the receipt is there completely or not at all.
 *
 * @retval -EDQUOT the period is full: make a Z report first
 */
int posdb_receipt_add(struct pos_receipt *r);

/** @retval -ENOENT never existed · -ESTALE removed, its Z report remains */
int posdb_receipt_get(uint32_t number, struct pos_receipt *out);

/**
 * @brief Walk the receipts of period @p z_number, oldest first. Start with
 *        *pos = 0; it is moved on past the receipt returned.
 *
 * @retval -ENODATA end · -ENOENT no such period · -ESTALE removed
 */
int posdb_receipt_next(uint32_t z_number, uint32_t *pos,
		       struct pos_receipt *out);

/* -- Z reports ------------------------------------------------------------ */

/**
 * @brief Close the open period and start the next.
 *
 * @retval -ENODATA the period has no receipts
 * @retval -EFBIG   CONFIG_POS_ZREPORTS_MAX reports stored
 */
int posdb_z_close(uint8_t operator_number, uint32_t time,
		  struct pos_zreport *out);

/** @retval -ENOENT no such report */
int posdb_zreport_get(uint32_t number, struct pos_zreport *out);

/* -- audit trail ---------------------------------------------------------- */

enum posdb_event_type {
	POSDB_EV_START,
	POSDB_EV_LOGIN,
	POSDB_EV_LOGOUT,
	POSDB_EV_WRONG_PIN,
	POSDB_EV_PIN_CHANGED,
	POSDB_EV_Z_REPORT,          /* arg: its number */
	POSDB_EV_PRODUCT_SAVED,     /* arg: PLU */
	POSDB_EV_PRODUCT_DELETED,
	POSDB_EV_VAT_CHANGED,       /* arg: slot */
	POSDB_EV_OPERATOR_SAVED,    /* arg: number */
	POSDB_EV_OPERATOR_DELETED,
	POSDB_EV_CLOCK_SET,
	POSDB_EV_SETTINGS,
	POSDB_EV_SHELL,
	POSDB_EVENTS
};

struct posdb_event {
	uint32_t time;
	uint8_t  operator_number;
	uint8_t  type;
	uint32_t arg;
};

/** Best effort: a failure is logged, not returned, because no operation
 *  should fail for want of its audit record. */
void posdb_audit(uint32_t time, uint8_t operator_number,
		 enum posdb_event_type type, uint32_t arg);

typedef void (*posdb_event_fn)(const struct posdb_event *ev, void *user);

/** Every stored event, oldest first. */
int posdb_audit_walk(posdb_event_fn fn, void *user);

#endif /* POSDB_H_ */
