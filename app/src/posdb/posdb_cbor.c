/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * See posdb_cbor.h.
 */

#include <errno.h>
#include <string.h>

#include <zcbor_decode.h>
#include <zcbor_encode.h>

#include "pos.h"
#include "posdb_cbor.h"

/* record -> list of rows -> row */
#define DEPTH 4

/* -- encoding ------------------------------------------------------------- */

#define U32(v)   zcbor_uint32_put(zs, (v))
#define U64(v)   zcbor_uint64_put(zs, (v))
#define BOOL(v)  zcbor_bool_put(zs, (v))
#define TEXT(s)  zcbor_tstr_put_term(zs, (s), sizeof(s))
#define BYTES(b) zcbor_bstr_encode_ptr(zs, (const char *)(b), sizeof(b))
#define OPEN(n)  zcbor_list_start_encode(zs, (n))
#define CLOSE(n) zcbor_list_end_encode(zs, (n))

static int encoded(const zcbor_state_t *zs, bool ok, const uint8_t *buf,
		   size_t *len)
{
	if (!ok) {
		return -ENOMEM;
	}
	*len = (size_t)(zs->payload - buf);
	return 0;
}

static bool vat_rows_put(zcbor_state_t *zs, const struct pos_vat_row *vat)
{
	bool ok = OPEN(POS_VAT_SLOTS);

	for (uint32_t i = 0; ok && i < POS_VAT_SLOTS; i++) {
		if (!vat[i].used) {
			continue;
		}
		ok = OPEN(5) && U32(i) && U32(vat[i].kind) &&
		     U32(vat[i].rate_bp) && U64(vat[i].gross) &&
		     U64(vat[i].vat) && CLOSE(5);
	}
	return ok && CLOSE(POS_VAT_SLOTS);
}

int sb_encode(const struct superblock *sb, uint8_t *buf, size_t sz, size_t *len)
{
	ZCBOR_STATE_E(zs, DEPTH, buf, sz, 1);
	const uint32_t n = 13;
	bool ok = OPEN(n) && U32(SB_VERSION) && BOOL(sb->ready) &&
		  BOOL(sb->barcodes_dirty) && TEXT(sb->shop.currency) &&
		  OPEN(POS_HEADER_LINES);

	for (int i = 0; ok && i < POS_HEADER_LINES; i++) {
		ok = TEXT(sb->shop.header[i]);
	}
	ok = ok && CLOSE(POS_HEADER_LINES) && OPEN(POS_VAT_SLOTS);
	for (int i = 0; ok && i < POS_VAT_SLOTS; i++) {
		const struct pos_vat_rate *r = &sb->vat[i];

		ok = OPEN(4) && BOOL(r->active) && U32(r->kind) &&
		     U32(r->rate_bp) && TEXT(r->label) && CLOSE(4);
	}
	ok = ok && CLOSE(POS_VAT_SLOTS) && U32(sb->clock) && U32(sb->z_next) &&
	     U32(sb->first_receipt) && U64(sb->journal) && U32(sb->oldest_z) &&
	     U32(sb->closed_bytes) && OPEN(SB_TABLES_MAX);
	for (int i = 0; ok && i < sb->n_tables; i++) {
		const struct sb_table *t = &sb->table[i];

		ok = OPEN(5) && U32(t->id) && U32(t->container) && U32(t->cls) &&
		     U32(t->schema) && U64(t->root) && CLOSE(5);
	}
	ok = ok && CLOSE(SB_TABLES_MAX) && CLOSE(n);
	return encoded(zs, ok, buf, len);
}

int product_encode(const struct pos_product *p, uint8_t *buf, size_t sz,
		   size_t *len)
{
	ZCBOR_STATE_E(zs, DEPTH, buf, sz, 1);
	bool ok = OPEN(8) && U32(p->plu) && TEXT(p->name) && TEXT(p->barcode) &&
		  U32(p->price) && U32(p->vat) && U32(p->unit) &&
		  BOOL(p->active) && U32(p->changed) && CLOSE(8);

	return encoded(zs, ok, buf, len);
}

int operator_encode(const struct pos_operator *op, uint8_t *buf, size_t sz,
		    size_t *len)
{
	ZCBOR_STATE_E(zs, DEPTH, buf, sz, 1);
	bool ok = OPEN(8) && U32(op->number) && TEXT(op->name) &&
		  U32(op->role) && BYTES(op->salt) && BYTES(op->hash) &&
		  U32(op->failed) && BOOL(op->must_change_pin) &&
		  BOOL(op->active) && CLOSE(8);

	return encoded(zs, ok, buf, len);
}

int receipt_encode(const struct pos_receipt *r, uint32_t before, uint8_t *buf,
		   size_t sz, size_t *len)
{
	ZCBOR_STATE_E(zs, DEPTH, buf, sz, 1);
	const uint32_t n = 12;
	bool ok = OPEN(n) && U32(before) && U32(r->number) &&
		  U32(r->z_number) && U32(r->time) && U32(r->operator_number) &&
		  U32(r->status) && U32(r->payment) && U32(r->total) &&
		  U32(r->tendered) && U32(r->change) &&
		  vat_rows_put(zs, r->vat) && OPEN(POS_LINES_MAX);

	for (int i = 0; ok && i < r->n_lines; i++) {
		const struct pos_line *l = &r->line[i];

		ok = OPEN(10) && U32(l->plu) && TEXT(l->name) && U32(l->qty) &&
		     U32(l->price) && U32(l->total) && U32(l->rate_bp) &&
		     U32(l->vat) && U32(l->vat_kind) && U32(l->unit) &&
		     BOOL(l->voided) && CLOSE(10);
	}
	ok = ok && CLOSE(POS_LINES_MAX) && CLOSE(n);
	return encoded(zs, ok, buf, len);
}

int zrecord_encode(const struct zrecord *z, uint8_t *buf, size_t sz, size_t *len)
{
	const struct pos_totals *t = &z->z.totals;

	ZCBOR_STATE_E(zs, DEPTH, buf, sz, 1);
	const uint32_t n = 18;
	bool ok = OPEN(n) && U32(z->z.number) && U32(z->z.time) &&
		  U32(z->z.operator_number) && U32(t->n_paid) &&
		  U32(t->n_cancelled) && U32(t->first_number) &&
		  U32(t->last_number) && U32(t->first_time) &&
		  U32(t->last_time) && U64(t->total) && U64(t->cash) &&
		  U64(t->card) && U64(t->cancelled) &&
		  vat_rows_put(zs, t->vat) && U64(z->journal) &&
		  U32(z->first_receipt) && U32(z->n_receipts) &&
		  U32(z->bytes) && CLOSE(n);

	return encoded(zs, ok, buf, len);
}

int event_encode(const struct posdb_event *ev, uint8_t *buf, size_t sz,
		 size_t *len)
{
	ZCBOR_STATE_E(zs, DEPTH, buf, sz, 1);
	bool ok = OPEN(4) && U32(ev->time) && U32(ev->operator_number) &&
		  U32(ev->type) && U32(ev->arg) && CLOSE(4);

	return encoded(zs, ok, buf, len);
}

#undef U32
#undef U64
#undef BOOL
#undef TEXT
#undef BYTES
#undef OPEN
#undef CLOSE

/* -- decoding ------------------------------------------------------------- */

#define U32(v)      zcbor_uint32_decode(zs, &(v))
#define U64(v)      zcbor_uint64_decode(zs, &(v))
#define BOOL(v)     zcbor_bool_decode(zs, &(v))
#define U8(v, end)  u8_get(zs, &(v), (end))
#define U16(v, end) u16_get(zs, &(v), (end))
#define TEXT(s)     text_get(zs, (s), sizeof(s))
#define BYTES(b)    bytes_get(zs, (b), sizeof(b))
#define OPEN()      zcbor_list_start_decode(zs)
#define CLOSE()     zcbor_list_end_decode(zs)
#define MORE()      (!zcbor_array_at_end(zs))

/* Integers below @end. */
static bool u16_get(zcbor_state_t *zs, uint16_t *out, uint32_t end)
{
	uint32_t v;

	if (!U32(v) || v >= end) {
		return false;
	}
	*out = (uint16_t)v;
	return true;
}

static bool u8_get(zcbor_state_t *zs, uint8_t *out, uint32_t end)
{
	uint16_t v;

	if (!u16_get(zs, &v, end)) {
		return false;
	}
	*out = (uint8_t)v;
	return true;
}

static bool text_get(zcbor_state_t *zs, char *out, size_t sz)
{
	struct zcbor_string s;

	if (!zcbor_tstr_decode(zs, &s) || s.len >= sz) {
		return false;
	}
	memcpy(out, s.value, s.len);
	out[s.len] = '\0';
	return pos_text_valid(out);
}

static bool bytes_get(zcbor_state_t *zs, uint8_t *out, size_t sz)
{
	struct zcbor_string s;

	if (!zcbor_bstr_decode(zs, &s) || s.len != sz) {
		return false;
	}
	memcpy(out, s.value, sz);
	return true;
}

static bool vat_rows_get(zcbor_state_t *zs, struct pos_vat_row *vat)
{
	bool ok = OPEN();

	while (ok && MORE()) {
		uint8_t slot = 0;
		struct pos_vat_row row = { .used = true };

		ok = OPEN() && U8(slot, POS_VAT_SLOTS) &&
		     U8(row.kind, POS_VAT_KINDS) && U16(row.rate_bp, 10001) &&
		     U64(row.gross) && U64(row.vat) && row.vat <= row.gross &&
		     CLOSE();
		if (ok) {
			row.net = row.gross - row.vat;
			vat[slot] = row;
		}
	}
	return ok && CLOSE();
}

int sb_decode(const uint8_t *buf, size_t len, struct superblock *sb)
{
	ZCBOR_STATE_D(zs, DEPTH, buf, len, 1, 0);
	bool ok;

	memset(sb, 0, sizeof(*sb));
	if (!OPEN() || !U32(sb->version)) {
		return -EIO;
	}
	if (sb->version != SB_VERSION) {
		return -ENOTSUP;
	}
	ok = BOOL(sb->ready) && BOOL(sb->barcodes_dirty) &&
	     TEXT(sb->shop.currency) && OPEN();
	for (int i = 0; ok && i < POS_HEADER_LINES; i++) {
		ok = TEXT(sb->shop.header[i]);
	}
	ok = ok && CLOSE() && OPEN();
	for (int i = 0; ok && i < POS_VAT_SLOTS; i++) {
		struct pos_vat_rate *r = &sb->vat[i];

		ok = OPEN() && BOOL(r->active) && U8(r->kind, POS_VAT_KINDS) &&
		     U16(r->rate_bp, 10001) && TEXT(r->label) && CLOSE();
	}
	ok = ok && CLOSE() && U32(sb->clock) && U32(sb->z_next) &&
	     U32(sb->first_receipt) && U64(sb->journal) && U32(sb->oldest_z) &&
	     U32(sb->closed_bytes) && OPEN();
	while (ok && MORE()) {
		struct sb_table *t = &sb->table[sb->n_tables];

		if (sb->n_tables == SB_TABLES_MAX) {
			return -ENOTSUP;
		}
		ok = OPEN() && U8(t->id, 256) && U8(t->container, 256) &&
		     U8(t->cls, 256) && U8(t->schema, 256) && U64(t->root) &&
		     CLOSE();
		sb->n_tables++;
	}
	ok = ok && CLOSE() && CLOSE() && sb->z_next >= 1 &&
	     sb->first_receipt >= 1 && sb->oldest_z >= 1 &&
	     sb->oldest_z <= sb->z_next && sb->journal != 0;
	return ok ? 0 : -EIO;
}

int product_decode(const uint8_t *buf, size_t len, struct pos_product *p)
{
	ZCBOR_STATE_D(zs, DEPTH, buf, len, 1, 0);

	memset(p, 0, sizeof(*p));
	return OPEN() && U16(p->plu, POS_PLU_MAX + 1) && TEXT(p->name) &&
	       TEXT(p->barcode) && U32(p->price) && p->price <= POS_PRICE_MAX &&
	       U8(p->vat, POS_VAT_SLOTS) && U8(p->unit, POS_UNITS) &&
	       BOOL(p->active) && U32(p->changed) && CLOSE() ? 0 : -EIO;
}

int operator_decode(const uint8_t *buf, size_t len, struct pos_operator *op)
{
	ZCBOR_STATE_D(zs, DEPTH, buf, len, 1, 0);

	memset(op, 0, sizeof(*op));
	return OPEN() && U8(op->number, POS_OPERATOR_MAX + 1) &&
	       TEXT(op->name) && U8(op->role, POS_ROLES) && BYTES(op->salt) &&
	       BYTES(op->hash) && U8(op->failed, 256) &&
	       BOOL(op->must_change_pin) && BOOL(op->active) && CLOSE()
		       ? 0 : -EIO;
}

int receipt_decode(const uint8_t *buf, size_t len, struct pos_receipt *r,
		   uint32_t *before)
{
	ZCBOR_STATE_D(zs, DEPTH, buf, len, 1, 0);
	bool ok;

	memset(r, 0, sizeof(*r));
	ok = OPEN() && U32(*before) && U32(r->number) && U32(r->z_number) &&
	     U32(r->time) && U8(r->operator_number, POS_OPERATOR_MAX + 1) &&
	     U8(r->status, POS_RECEIPT_STATUSES) &&
	     U8(r->payment, POS_PAYMENTS) && U32(r->total) &&
	     U32(r->tendered) && U32(r->change) && vat_rows_get(zs, r->vat) &&
	     OPEN();
	while (ok && MORE()) {
		struct pos_line *l = &r->line[r->n_lines];

		ok = r->n_lines < POS_LINES_MAX && OPEN() &&
		     U16(l->plu, POS_PLU_MAX + 1) && TEXT(l->name) &&
		     U32(l->qty) && U32(l->price) && U32(l->total) &&
		     U16(l->rate_bp, 10001) && U8(l->vat, POS_VAT_SLOTS) &&
		     U8(l->vat_kind, POS_VAT_KINDS) && U8(l->unit, POS_UNITS) &&
		     BOOL(l->voided) && CLOSE();
		r->n_lines += ok;
	}
	return ok && CLOSE() && CLOSE() ? 0 : -EIO;
}

int zrecord_decode(const uint8_t *buf, size_t len, struct zrecord *z)
{
	struct pos_totals *t = &z->z.totals;

	ZCBOR_STATE_D(zs, DEPTH, buf, len, 1, 0);

	memset(z, 0, sizeof(*z));
	return OPEN() && U32(z->z.number) && U32(z->z.time) &&
	       U8(z->z.operator_number, POS_OPERATOR_MAX + 1) &&
	       U32(t->n_paid) && U32(t->n_cancelled) && U32(t->first_number) &&
	       U32(t->last_number) && U32(t->first_time) && U32(t->last_time) &&
	       U64(t->total) && U64(t->cash) && U64(t->card) &&
	       U64(t->cancelled) && vat_rows_get(zs, t->vat) &&
	       U64(z->journal) && U32(z->first_receipt) && U32(z->n_receipts) &&
	       U32(z->bytes) && CLOSE() ? 0 : -EIO;
}

int event_decode(const uint8_t *buf, size_t len, struct posdb_event *ev)
{
	ZCBOR_STATE_D(zs, DEPTH, buf, len, 1, 0);

	memset(ev, 0, sizeof(*ev));
	return OPEN() && U32(ev->time) &&
	       U8(ev->operator_number, POS_OPERATOR_MAX + 1) &&
	       U8(ev->type, 256) && U32(ev->arg) && CLOSE() ? 0 : -EIO;
}
