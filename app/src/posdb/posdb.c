/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * posdb on baltadb's L2 containers. The layout, the write orders and why each
 * crash point is safe are in DESIGN.md section 4; comments here say which step
 * is which.
 *
 *   rootreg['POSD', 0] -> superblock -> products, operators, zreports  (seq)
 *                                    -> barcodes                       (kvhash)
 *                                    -> audit                          (logring)
 *                                    -> the open period's journal      (seq)
 *                         zreports[] -> closed periods' journals       (seq)
 */

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <app/lib/blob_db.h>
#include <app/lib/containers/kvhash.h>
#include <app/lib/containers/logring.h>
#include <app/lib/containers/seq.h>
#include <app/lib/rootreg.h>

#include "pos.h"
#include "posdb.h"
#include "posdb_cbor.h"

LOG_MODULE_REGISTER(posdb, CONFIG_POS_LOG_LEVEL);

#define POSD_KEY ROOTREG_KEY(0x504f5344u /* 'POSD' */, 0)

/* Schema of the records in each table, one number per table. */
#define SCHEMA_1 1

/* What a stored receipt takes beyond its own bytes: its slot in the journal
 * and blob_db's framing. An estimate for the budget, not a promise. */
#define RECEIPT_OVERHEAD 32u

#define BUDGET ((uint32_t)CONFIG_POS_JOURNAL_BUDGET_KB * 1024u)

/* Receipts removed per posdb_idle() step: short enough not to be noticed. */
#define REMOVE_STEP 8u

static const struct seq_ops *const seq = &seq_array_ops;
static const struct map_ops *const map = &kvhash_map_ops;

static struct {
	bool open;
	/* An operation on the open period failed part-way; repair() looks at
	 * the flash again before the next one. */
	bool repair;
	uint64_t sb_id;
	struct superblock sb;
	uint64_t products, operators, zreports, barcodes;
	bool audit_open;
	logring_t audit;
	/* the open journal */
	uint32_t capacity;
	uint32_t n_receipts;
	uint32_t bytes;
	uint32_t last_time;
} db;

/* One encoded record. Every record fits one payload. */
static uint8_t rec[CONFIG_BLOB_DB_MAX_PAYLOAD_LEN];
/* Too big for a stack, and never both needed at once. */
static struct pos_receipt tmp_receipt;
static struct superblock tmp_sb;
static struct zrecord tmp_z;

/* -- superblock ----------------------------------------------------------- */

static int sb_write(const struct superblock *sb)
{
	size_t len;
	int rc = sb_encode(sb, rec, sizeof(rec), &len);

	if (rc != 0) {
		return rc;
	}
#if defined(CONFIG_BLOB_CONTAINERS_TEST_HOOKS)
	/* The containers' power-cut counter covers this write too, so a test
	 * can cut an operation anywhere. */
	if (container_test_cut_after == 0) {
		container_test_cut_fired = true;
		return -EINTR;
	}
	if (container_test_cut_after > 0) {
		container_test_cut_after--;
	}
#endif
	return blob_db_update(db.sb_id, rec, len);
}

/* Commit tmp_sb. The copy in RAM changes only if the flash did. */
static int sb_commit(void)
{
	int rc = sb_write(&tmp_sb);

	if (rc == 0) {
		db.sb = tmp_sb;
	}
	return rc;
}

static struct superblock *sb_edit(void)
{
	tmp_sb = db.sb;
	return &tmp_sb;
}

static struct sb_table *table_find(struct superblock *sb, uint8_t id)
{
	for (int i = 0; i < sb->n_tables; i++) {
		if (sb->table[i].id == id) {
			return &sb->table[i];
		}
	}
	return NULL;
}

/* -- the open period ------------------------------------------------------ */

static int zrecord_get(uint32_t number, struct zrecord *out)
{
	size_t len;
	int rc;

	if (number == 0 || number > CONFIG_POS_ZREPORTS_MAX) {
		return -ENOENT;
	}
	rc = seq->get(db.zreports, number - 1, rec, sizeof(rec), &len);
	return rc != 0 ? rc : zrecord_decode(rec, len, out);
}

/* The open journal's length and size, from its last receipt alone. */
static int journal_load(void)
{
	uint32_t before;
	size_t len;
	int rc = seq->len(db.sb.journal, &db.n_receipts);

	db.bytes = 0;
	if (rc != 0 || db.n_receipts == 0) {
		return rc;
	}
	rc = seq->get(db.sb.journal, db.n_receipts - 1, rec, sizeof(rec), &len);
	if (rc != 0) {
		return rc == -ENOENT ? -EIO : rc;
	}
	rc = receipt_decode(rec, len, &tmp_receipt, &before);
	if (rc != 0) {
		return rc;
	}
	db.bytes = before + len + RECEIPT_OVERHEAD;
	db.last_time = MAX(db.last_time, tmp_receipt.time);
	return 0;
}

/* Z closing, step 2: the Z report @p z is stored; start the next period. */
static int period_advance(const struct zrecord *z)
{
	struct superblock *sb = sb_edit();
	int rc;

	sb->z_next++;
	sb->first_receipt = z->first_receipt + z->n_receipts;
	sb->closed_bytes += z->bytes;
	sb->clock = MAX(sb->clock, z->z.time);
	/* Only reserved here. If power fails before step 3 creates the journal,
	 * period_open() finds the id unbound and creates it then. */
	sb->journal = blob_db_alloc_id();
	rc = sb->journal == 0 ? -ENOSPC : sb_commit();
	if (rc == 0) {
		db.n_receipts = 0;
		db.bytes = 0;
		db.last_time = MAX(db.last_time, sb->clock);
	}
	return rc;
}

/* Bring the open period to a consistent state, whatever was interrupted. */
static int period_open(void)
{
	struct seq_info info = { 0 };
	int rc;

	/* Closing stopped after step 1: this period's Z report is stored. */
	rc = zrecord_get(db.sb.z_next, &tmp_z);
	if (rc == 0) {
		LOG_INF("finishing Z report %u", (unsigned int)db.sb.z_next);
		rc = period_advance(&tmp_z);
		if (rc != 0) {
			return rc;
		}
	} else if (rc != -ENOENT) {
		return rc;
	}

	/* After step 2: the journal is named but not there. A journal is only
	 * ever destroyed once the superblock has moved on from it, so an id
	 * that does not resolve here was never used. */
	rc = seq->stat(db.sb.journal, &info);
	if (rc == -ENOENT) {
		const struct seq_config cfg = {
			.max_elems = CONFIG_POS_RECEIPTS_PER_PERIOD,
		};

		rc = seq->create(db.sb.journal, &cfg);
		info.capacity = cfg.max_elems;
	}
	db.capacity = info.capacity;
	return rc != 0 ? rc : journal_load();
}

static int repair(void)
{
	int rc;

	if (!db.repair) {
		return 0;
	}
	rc = period_open();
	db.repair = rc != 0;
	return rc;
}

/* -- creating and opening ------------------------------------------------- */

static void sb_defaults(struct superblock *sb)
{
	static const struct pos_vat_rate vat[] = {
#if defined(CONFIG_POS_VAT_PRESET_DE)
		{ true, POS_VAT_STANDARD, 1900, "Standard" },
		{ true, POS_VAT_REDUCED, 700, "Reduced" },
		{ true, POS_VAT_ZERO, 0, "Zero-rated" },
		{ true, POS_VAT_EXEMPT, 0, "Exempt" },
#else
		{ true, POS_VAT_STANDARD, 2300, "Standard" },
		{ true, POS_VAT_REDUCED, 800, "Reduced" },
		{ true, POS_VAT_SUPER_REDUCED, 500, "Super-reduced" },
		{ true, POS_VAT_ZERO, 0, "Zero-rated" },
		{ true, POS_VAT_EXEMPT, 0, "Exempt" },
#endif
	};

	BUILD_ASSERT(ARRAY_SIZE(vat) <= POS_VAT_SLOTS);
	BUILD_ASSERT(sizeof(CONFIG_POS_CURRENCY) <= POS_CURRENCY_MAX + 1,
		     "a currency code has three letters");

	memset(sb, 0, sizeof(*sb));
	sb->version = SB_VERSION;
	memcpy(sb->vat, vat, sizeof(vat));
	/* A free slot must be valid too, or nothing could be saved over it. */
	for (int i = ARRAY_SIZE(vat); i < POS_VAT_SLOTS; i++) {
		sb->vat[i].kind = POS_VAT_ZERO;
	}
	strcpy(sb->shop.currency, CONFIG_POS_CURRENCY);
	strcpy(sb->shop.header[0], "BALTA POS");
	strcpy(sb->shop.header[1], "Demonstration shop");
	sb->z_next = 1;
	sb->first_receipt = 1;
	sb->oldest_z = 1;
}

/*
 * A new store. The superblock comes first and names ids that are only
 * reserved; `ready` stays false until tables_create() has made the tables.
 * A power cut anywhere leaves something the next open completes, and no blob
 * that nothing names.
 */
static int store_create(void)
{
	static const struct sb_table tables[] = {
		{ SB_PRODUCTS, SB_SEQ, SB_REQUIRED, SCHEMA_1, 0 },
		{ SB_OPERATORS, SB_SEQ, SB_REQUIRED, SCHEMA_1, 0 },
		{ SB_ZREPORTS, SB_SEQ, SB_REQUIRED, SCHEMA_1, 0 },
		{ SB_BARCODES, SB_KVHASH, SB_DERIVED, SCHEMA_1, 0 },
	};

	sb_defaults(&tmp_sb);
	tmp_sb.n_tables = ARRAY_SIZE(tables);
	for (int i = 0; i < tmp_sb.n_tables; i++) {
		tmp_sb.table[i] = tables[i];
		tmp_sb.table[i].root = blob_db_alloc_id();
		if (tmp_sb.table[i].root == 0) {
			return -ENOSPC;
		}
	}
	tmp_sb.journal = blob_db_alloc_id();
	if (tmp_sb.journal == 0) {
		return -ENOSPC;
	}
	tmp_sb.barcodes_dirty = true;     /* barcodes_open() makes the map */
	LOG_INF("creating a new store");
	return sb_commit();
}

static int table_destroy(uint8_t container, uint64_t root)
{
	logring_t log;
	int rc;

	switch (container) {
	case SB_SEQ:
		rc = seq->destroy(root);
		break;
	case SB_KVHASH:
		rc = map->destroy(root);
		break;
	case SB_LOGRING:
		rc = logring_open(root, &log);
		if (rc == 0) {
			rc = logring_destroy(&log);
		}
		break;
	default:
		return -ENOTSUP;
	}
	return rc == -ENOENT ? 0 : rc;
}

/*
 * Match the store's tables with what this build knows. Decide about all of
 * them before writing anything, so that a store this build must refuse stays
 * as it is for the firmware that can read it.
 */
static int tables_resolve(void)
{
	static const struct {
		uint8_t id, container;
		bool required;
		uint64_t *root;
	} known[] = {
		{ SB_PRODUCTS, SB_SEQ, true, &db.products },
		{ SB_OPERATORS, SB_SEQ, true, &db.operators },
		{ SB_ZREPORTS, SB_SEQ, true, &db.zreports },
		{ SB_BARCODES, SB_KVHASH, false, &db.barcodes },
		{ SB_AUDIT, SB_LOGRING, false, NULL },
	};
	uint32_t drop = 0;
	int rc;

	for (size_t k = 0; k < ARRAY_SIZE(known); k++) {
		const struct sb_table *t = table_find(&db.sb, known[k].id);

		if (t == NULL) {
			if (known[k].required) {
				LOG_ERR("table %u missing", known[k].id);
				return -EIO;
			}
			continue;
		}
		if (t->container != known[k].container || t->schema != SCHEMA_1) {
			LOG_ERR("table %u: container %u, schema %u not known",
				t->id, t->container, t->schema);
			return -ENOTSUP;
		}
		if (known[k].root != NULL) {
			*known[k].root = t->root;
		}
	}
	for (int i = 0; i < db.sb.n_tables; i++) {
		const struct sb_table *t = &db.sb.table[i];

		if (t->id >= SB_PRODUCTS && t->id <= SB_AUDIT) {
			continue;
		}
		if (t->cls == SB_DERIVED && t->container >= SB_SEQ &&
		    t->container <= SB_LOGRING) {
			drop |= BIT(i);
		} else if (t->cls != SB_PRESERVE) {
			LOG_ERR("table %u of a newer firmware", t->id);
			return -ENOTSUP;
		}
	}
	if (drop == 0) {
		return 0;
	}

	struct superblock *sb = sb_edit();
	uint8_t n = 0;

	for (int i = 0; i < db.sb.n_tables; i++) {
		const struct sb_table *t = &db.sb.table[i];

		if (!(drop & BIT(i))) {
			sb->table[n++] = *t;
			continue;
		}
		/* The entry goes only after the table is gone, so a power cut
		 * in between leads back here. */
		rc = table_destroy(t->container, t->root);
		if (rc != 0) {
			return rc;
		}
	}
	sb->n_tables = n;
	return sb_commit();
}

static int seq_make(uint64_t root, uint32_t capacity)
{
	const struct seq_config cfg = { .max_elems = capacity };
	struct seq_info info;
	int rc = seq->stat(root, &info);

	return rc == -ENOENT ? seq->create(root, &cfg) : rc;
}

static int tables_create(void)
{
	struct pos_operator admin = {
		.number = 1, .name = "Admin", .role = POS_ROLE_ADMIN,
		.must_change_pin = true, .active = true,
	};
	int rc = seq_make(db.products, POS_PLU_MAX + 1);

	if (rc == 0) {
		rc = seq_make(db.operators, POS_OPERATOR_MAX + 1);
	}
	if (rc == 0) {
		rc = seq_make(db.zreports, CONFIG_POS_ZREPORTS_MAX);
	}
	if (rc == 0) {
		rc = pos_pin_set(&admin, "1234");
	}
	if (rc == 0) {
		rc = posdb_operator_put(&admin);
	}
	if (rc == 0) {
		sb_edit()->ready = true;
		rc = sb_commit();
	}
	return rc;
}

/* The audit trail is not worth refusing to start for. logring_create() picks
 * its own id, so a power cut right after it leaves that one empty log behind,
 * at most once per cut while a store is new. */
static void audit_start(void)
{
	const struct logring_cfg cfg = {
		.capacity_bytes = CONFIG_POS_AUDIT_KB * 1024u,
	};
	struct sb_table *t = table_find(&db.sb, SB_AUDIT);
	uint64_t root;
	int rc;

	if (t == NULL && db.sb.n_tables < SB_TABLES_MAX) {
		rc = logring_create(&cfg, &root);
		if (rc == 0) {
			struct superblock *sb = sb_edit();

			sb->table[sb->n_tables++] = (struct sb_table){
				SB_AUDIT, SB_LOGRING, SB_PRESERVE, SCHEMA_1,
				root,
			};
			rc = sb_commit();
		}
		if (rc != 0) {
			LOG_WRN("no audit trail: %d", rc);
			return;
		}
		t = table_find(&db.sb, SB_AUDIT);
	}
	if (t != NULL) {
		rc = logring_open(t->root, &db.audit);
		db.audit_open = rc == 0;
		if (rc != 0) {
			LOG_WRN("audit trail unreadable: %d", rc);
		}
	}
}

static int barcodes_open(void)
{
	struct map_info info;

	if (!db.sb.barcodes_dirty && db.barcodes != 0) {
		int rc = map->stat(db.barcodes, &info);

		if (rc != -ENOENT) {
			return rc;
		}
	}
	return posdb_barcodes_rebuild();
}

static int open_store(void)
{
	size_t len;
	int rc = rootreg_init();

	if (rc != 0) {
		return rc;
	}
	rc = rootreg_get_or_create(POSD_KEY, &db.sb_id);
	if (rc != 0) {
		return rc;
	}
	rc = blob_db_get(db.sb_id, rec, sizeof(rec), &len);
	if (rc == -ENOENT) {
		rc = store_create();
	} else if (rc == 0) {
		rc = sb_decode(rec, len, &db.sb);
	}
	if (rc != 0) {
		return rc;
	}
	rc = tables_resolve();
	if (rc == 0 && !db.sb.ready) {
		rc = tables_create();
	}
	if (rc == 0) {
		rc = barcodes_open();
	}
	if (rc == 0) {
		db.last_time = db.sb.clock;
		rc = period_open();
	}
	if (rc == 0) {
		audit_start();
	}
	return rc;
}

int posdb_open(void)
{
	int rc;

	if (db.open) {
		return -EALREADY;
	}
	memset(&db, 0, sizeof(db));
	rc = blob_db_mount();
	if (rc != 0) {
		LOG_ERR("cannot mount the flash store: %d", rc);
		return rc;
	}
	db.open = true;
	rc = open_store();
	if (rc != 0) {
		LOG_ERR("cannot open the POS store: %d", rc);
		posdb_close();
	}
	return rc;
}

void posdb_close(void)
{
	db.open = false;
	(void)blob_db_unmount();
}

int posdb_format(void)
{
	int rc;

	if (db.open) {
		return -EBUSY;
	}
	rc = blob_db_format();
	(void)blob_db_unmount();       /* formatting mounts it */
	return rc;
}

uint32_t posdb_last_time(void)
{
	return db.last_time;
}

int posdb_clock_save(uint32_t time)
{
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	sb_edit()->clock = time;
	rc = sb_commit();
	if (rc == 0) {
		db.last_time = time;
	}
	return rc;
}

/* -- shop and VAT rates --------------------------------------------------- */

const struct pos_shop *posdb_shop(void)
{
	return &db.sb.shop;
}

int posdb_shop_set(const struct pos_shop *shop)
{
	if (!db.open) {
		return -ENODEV;
	}
	for (int i = 0; i < POS_HEADER_LINES; i++) {
		if (!pos_text_valid(shop->header[i])) {
			return -EINVAL;
		}
	}
	sb_edit()->shop = *shop;
	return sb_commit();
}

const struct pos_vat_rate *posdb_vat(uint8_t slot)
{
	return slot < POS_VAT_SLOTS ? &db.sb.vat[slot] : NULL;
}

int posdb_vat_set(uint8_t slot, const struct pos_vat_rate *rate)
{
	const struct pos_vat_rate *old = posdb_vat(slot);
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (old == NULL || pos_vat_rate_check(rate) != 0) {
		return -EINVAL;
	}
	rc = repair();
	if (rc != 0) {
		return rc;
	}
	if ((rate->kind != old->kind || rate->rate_bp != old->rate_bp) &&
	    db.n_receipts != 0) {
		return -EBUSY;
	}
	if (old->active && !rate->active) {
		struct pos_product p;
		uint16_t from = 1;

		while ((rc = posdb_product_next(from, &p)) == 0) {
			if (p.vat == slot) {
				return -EADDRINUSE;
			}
			from = p.plu + 1;
		}
		if (rc != -ENODATA) {
			return rc;
		}
	}
	sb_edit()->vat[slot] = *rate;
	return sb_commit();
}

/* -- products ------------------------------------------------------------- */

int posdb_product_get(uint16_t plu, struct pos_product *out)
{
	size_t len;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (plu == 0 || plu > POS_PLU_MAX) {
		return -ENOENT;
	}
	rc = seq->get(db.products, plu, rec, sizeof(rec), &len);
	return rc != 0 ? rc : product_decode(rec, len, out);
}

int posdb_product_next(uint16_t from, struct pos_product *out)
{
	uint32_t index;
	size_t len;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	rc = seq->next(db.products, from, &index, rec, sizeof(rec), &len);
	return rc != 0 ? rc : product_decode(rec, len, out);
}

/* The index holds a PLU as two bytes, little-endian. */
static int barcode_lookup(const char *code, uint16_t *plu)
{
	uint8_t v[2];
	size_t len;
	int rc = map->get(db.barcodes, code, strlen(code), v, sizeof(v), &len);

	if (rc != 0) {
		return rc == -ENOMEM ? -EIO : rc;
	}
	if (len != sizeof(v)) {
		return -EIO;
	}
	*plu = (uint16_t)(v[0] | v[1] << 8);
	return 0;
}

static int barcode_set(const char *code, uint16_t plu)
{
	uint8_t v[2] = { (uint8_t)plu, (uint8_t)(plu >> 8) };

	return map->set(db.barcodes, code, strlen(code), v, sizeof(v));
}

/*
 * Take @p code out of the index on behalf of @p plu, and only if the entry
 * names it. A product that lists a barcode does not always own it: a power cut
 * between the two writes of a save leaves the barcode listed but not indexed,
 * and another product may have been given it since.
 */
static int barcode_release(const char *code, uint16_t plu)
{
	uint16_t owner;
	int rc;

	if (code[0] == '\0') {
		return 0;
	}
	rc = barcode_lookup(code, &owner);
	if (rc == -ENOENT || (rc == 0 && owner != plu)) {
		return 0;
	}
	return rc != 0 ? rc : map->del(db.barcodes, code, strlen(code));
}

int posdb_product_by_barcode(const char *code, struct pos_product *out)
{
	char norm[POS_BARCODE_MAX + 1];
	uint16_t plu;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	rc = pos_barcode_normalize(code, norm);
	if (rc == 0) {
		rc = barcode_lookup(norm, &plu);
	}
	if (rc == 0) {
		rc = posdb_product_get(plu, out);
	}
	/* The entry counts only if the product agrees. */
	if (rc == 0 && strcmp(out->barcode, norm) != 0) {
		rc = -ENOENT;
	}
	return rc;
}

int posdb_product_put(const struct pos_product *in, uint16_t *owner)
{
	struct pos_product p = *in, old = { 0 }, other;
	uint16_t have = 0;
	size_t len;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (p.plu == 0 || p.plu > POS_PLU_MAX || p.name[0] == '\0' ||
	    !pos_text_valid(p.name) || p.price > POS_PRICE_MAX ||
	    p.unit >= POS_UNITS || p.vat >= POS_VAT_SLOTS ||
	    !db.sb.vat[p.vat].active) {
		return -EINVAL;
	}

	/* A barcode another product has is refused before anything is
	 * written. An entry its product does not confirm is a leftover. */
	if (p.barcode[0] != '\0') {
		rc = pos_barcode_normalize(in->barcode, p.barcode);
		if (rc != 0) {
			return rc;
		}
		rc = barcode_lookup(p.barcode, &have);
		if (rc == 0 && have != p.plu) {
			rc = posdb_product_get(have, &other);
			if (rc == 0 && strcmp(other.barcode, p.barcode) == 0) {
				if (owner != NULL) {
					*owner = have;
				}
				return -EEXIST;
			}
		}
		if (rc != 0 && rc != -ENOENT) {
			return rc;
		}
	}

	rc = posdb_product_get(p.plu, &old);
	if (rc != 0 && rc != -ENOENT) {
		return rc;
	}
	/* Old index entry, product, new index entry: a power cut in between
	 * leaves a barcode that is not found, never one that finds the wrong
	 * product. Saving again completes it. */
	if (strcmp(old.barcode, p.barcode) != 0) {
		rc = barcode_release(old.barcode, p.plu);
		if (rc != 0) {
			return rc;
		}
	}
	rc = product_encode(&p, rec, sizeof(rec), &len);
	if (rc == 0) {
		rc = seq->set(db.products, p.plu, rec, len);
	}
	if (rc == 0 && p.barcode[0] != '\0' && have != p.plu) {
		rc = barcode_set(p.barcode, p.plu);
	}
	return rc;
}

int posdb_product_delete(uint16_t plu)
{
	struct pos_product p;
	int rc = posdb_product_get(plu, &p);

	if (rc == 0) {
		rc = barcode_release(p.barcode, plu);
	}
	return rc != 0 ? rc : seq->del(db.products, plu);
}

/*
 * The superblock names the new map before it exists and says it is being
 * built, so a rebuild cut short starts over at the next open.
 */
int posdb_barcodes_rebuild(void)
{
	/* A product has one barcode at most, so this map cannot outgrow it. */
	const struct map_config cfg = {
		.expected_entries = POS_PLU_MAX,
		.typical_entry_bytes = 15,
		.max_entry_bytes = POS_BARCODE_MAX + 2,
	};
	struct superblock *sb;
	struct sb_table *t;
	struct pos_product p;
	uint16_t from = 1, owner;
	uint64_t root;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	/* From here to the end the old map is not to be trusted, and neither
	 * is its id: a destroyed one must not be written again. */
	if (!db.sb.barcodes_dirty) {
		sb_edit()->barcodes_dirty = true;
		rc = sb_commit();
		if (rc != 0) {
			return rc;
		}
	}
	if (db.barcodes != 0) {
		rc = map->destroy(db.barcodes);
		if (rc != 0 && rc != -ENOENT) {
			return rc;
		}
	}
	root = blob_db_alloc_id();
	if (root == 0) {
		return -ENOSPC;
	}
	sb = sb_edit();
	t = table_find(sb, SB_BARCODES);
	if (t == NULL) {
		if (sb->n_tables == SB_TABLES_MAX) {
			return -ENOSPC;
		}
		t = &sb->table[sb->n_tables++];
		*t = (struct sb_table){ SB_BARCODES, SB_KVHASH, SB_DERIVED,
					SCHEMA_1, 0 };
	}
	t->root = root;
	rc = sb_commit();
	if (rc != 0) {
		return rc;
	}
	db.barcodes = root;

	rc = map->create(root, &cfg);
	while (rc == 0 && (rc = posdb_product_next(from, &p)) == 0) {
		from = p.plu + 1;
		if (p.barcode[0] == '\0') {
			continue;
		}
		if (barcode_lookup(p.barcode, &owner) == 0) {
			LOG_WRN("PLU %u and %u have the same barcode; it stays "
				"with %u", owner, p.plu, owner);
			continue;
		}
		rc = barcode_set(p.barcode, p.plu);
	}
	if (rc != -ENODATA) {
		return rc;
	}
	sb_edit()->barcodes_dirty = false;
	return sb_commit();
}

/* -- operators ------------------------------------------------------------ */

int posdb_operator_get(uint8_t number, struct pos_operator *out)
{
	size_t len;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (number == 0 || number > POS_OPERATOR_MAX) {
		return -ENOENT;
	}
	rc = seq->get(db.operators, number, rec, sizeof(rec), &len);
	return rc != 0 ? rc : operator_decode(rec, len, out);
}

int posdb_operator_next(uint8_t from, struct pos_operator *out)
{
	uint32_t index;
	size_t len;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	rc = seq->next(db.operators, from, &index, rec, sizeof(rec), &len);
	return rc != 0 ? rc : operator_decode(rec, len, out);
}

/* 0 if an active admin other than @p number exists, else -EPERM. */
static int other_admin(uint8_t number)
{
	struct pos_operator op;
	uint8_t from = 1;
	int rc;

	while ((rc = posdb_operator_next(from, &op)) == 0) {
		if (op.number != number && op.active &&
		    op.role == POS_ROLE_ADMIN) {
			return 0;
		}
		from = op.number + 1;
	}
	return rc == -ENODATA ? -EPERM : rc;
}

int posdb_operator_put(const struct pos_operator *op)
{
	size_t len;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (op->number == 0 || op->number > POS_OPERATOR_MAX ||
	    op->name[0] == '\0' || !pos_text_valid(op->name) ||
	    op->role >= POS_ROLES) {
		return -EINVAL;
	}
	if (op->role != POS_ROLE_ADMIN || !op->active) {
		rc = other_admin(op->number);
		if (rc != 0) {
			return rc;
		}
	}
	rc = operator_encode(op, rec, sizeof(rec), &len);
	return rc != 0 ? rc : seq->set(db.operators, op->number, rec, len);
}

int posdb_operator_delete(uint8_t number)
{
	struct pos_operator op;
	int rc = posdb_operator_get(number, &op);

	if (rc == 0) {
		rc = other_admin(number);
	}
	return rc != 0 ? rc : seq->del(db.operators, number);
}

/* -- receipts ------------------------------------------------------------- */

void posdb_period(struct posdb_period *out)
{
	*out = (struct posdb_period){
		.z_number = db.sb.z_next,
		.first_receipt = db.sb.first_receipt,
		.n_receipts = db.n_receipts,
		.bytes = db.bytes,
		.closed_bytes = db.sb.closed_bytes,
		.oldest_z = db.sb.oldest_z,
	};
}

int posdb_receipt_check(void)
{
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	rc = repair();
	if (rc != 0) {
		return rc;
	}
	return db.n_receipts >= db.capacity || db.bytes >= BUDGET ? -EDQUOT : 0;
}

int posdb_receipt_add(struct pos_receipt *r)
{
	uint32_t index = 0, n;
	size_t len;
	int rc;

	rc = posdb_receipt_check();
	if (rc != 0) {
		return rc;
	}
	/* Normally done while idle. Here only if nobody ever pauses, and one
	 * step frees more receipts than this adds. */
	if (db.bytes + db.sb.closed_bytes > BUDGET) {
		(void)posdb_idle();
	}

	n = db.n_receipts;
	r->number = db.sb.first_receipt + n;
	r->z_number = db.sb.z_next;
	rc = receipt_encode(r, db.bytes, rec, sizeof(rec), &len);
	if (rc != 0) {
		return rc;
	}
	rc = seq->append(db.sb.journal, rec, len, &index);
	if (rc != 0) {
		/* Did it get there all the same? Asking the operator to sell
		 * it again would then double it. */
		db.repair = true;
		return repair() == 0 && db.n_receipts == n + 1 ? 0 : rc;
	}
	db.n_receipts = index + 1;
	db.bytes += len + RECEIPT_OVERHEAD;
	db.last_time = MAX(db.last_time, r->time);
	return 0;
}

struct journal {
	uint64_t root;
	uint32_t first_receipt;
	uint32_t n;
};

static int journal_find(uint32_t z_number, struct journal *j)
{
	uint32_t stored;
	int rc;

	if (z_number == db.sb.z_next) {
		*j = (struct journal){ db.sb.journal, db.sb.first_receipt,
				       db.n_receipts };
		return 0;
	}
	if (z_number == 0 || z_number > db.sb.z_next) {
		return -ENOENT;
	}
	if (z_number < db.sb.oldest_z) {
		return -ESTALE;
	}
	rc = zrecord_get(z_number, &tmp_z);
	if (rc != 0) {
		return rc == -ENOENT ? -EIO : rc;
	}
	*j = (struct journal){ tmp_z.journal, tmp_z.first_receipt,
			       tmp_z.n_receipts };
	/* The oldest one may be half removed. Part of a period would make a
	 * wrong report, so it counts as gone. */
	rc = seq->len(j->root, &stored);
	if (rc == -ENOENT || (rc == 0 && stored != j->n)) {
		return -ESTALE;
	}
	return rc;
}

static int journal_read(const struct journal *j, uint32_t index,
			struct pos_receipt *out)
{
	uint32_t before;
	size_t len;
	int rc = seq->get(j->root, index, rec, sizeof(rec), &len);

	if (rc != 0) {
		return rc == -ENOENT ? -EIO : rc;
	}
	return receipt_decode(rec, len, out, &before);
}

int posdb_receipt_get(uint32_t number, struct pos_receipt *out)
{
	uint32_t lo = 1, hi = db.sb.z_next;
	struct journal j;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (number == 0 || number >= db.sb.first_receipt + db.n_receipts) {
		return -ENOENT;
	}
	/* The last period that starts at or before the receipt. Every period
	 * has receipts, so their first numbers only rise. */
	if (number < db.sb.first_receipt) {
		while (hi - lo > 1) {
			uint32_t mid = lo + (hi - lo) / 2;

			rc = zrecord_get(mid, &tmp_z);
			if (rc != 0) {
				return rc == -ENOENT ? -EIO : rc;
			}
			if (tmp_z.first_receipt <= number) {
				lo = mid;
			} else {
				hi = mid;
			}
		}
	} else {
		lo = db.sb.z_next;
	}
	rc = journal_find(lo, &j);
	return rc != 0 ? rc : journal_read(&j, number - j.first_receipt, out);
}

int posdb_receipt_next(uint32_t z_number, uint32_t *pos,
		       struct pos_receipt *out)
{
	/* Remembered between the calls of one walk: finding a closed period's
	 * journal reads its Z report. */
	static struct journal j;
	static uint32_t j_z;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (*pos == 0 || z_number != j_z || z_number == db.sb.z_next) {
		j_z = 0;
		rc = journal_find(z_number, &j);
		if (rc != 0) {
			return rc;
		}
		j_z = z_number;
	}
	if (*pos >= j.n) {
		return -ENODATA;
	}
	rc = journal_read(&j, *pos, out);
	*pos += rc == 0;
	return rc;
}

/* -- Z reports ------------------------------------------------------------ */

int posdb_z_close(uint8_t operator_number, uint32_t time,
		  struct pos_zreport *out)
{
	const uint32_t number = db.sb.z_next;
	uint32_t pos = 0;
	size_t len;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	rc = repair();
	if (rc != 0) {
		return rc;
	}
	if (db.sb.z_next != number) {
		/* An attempt that failed half-way is now complete. */
		return posdb_zreport_get(number, out);
	}
	if (db.n_receipts == 0) {
		return -ENODATA;
	}
	if (db.sb.z_next > CONFIG_POS_ZREPORTS_MAX) {
		return -EFBIG;
	}

	/* Built in *out: reading receipts uses the scratch records. */
	*out = (struct pos_zreport){
		.number = db.sb.z_next,
		.time = time,
		.operator_number = operator_number,
	};
	while ((rc = posdb_receipt_next(db.sb.z_next, &pos, &tmp_receipt)) == 0) {
		pos_totals_add(&out->totals, &tmp_receipt);
	}
	if (rc != -ENODATA) {
		return rc;
	}
	tmp_z = (struct zrecord){
		.z = *out,
		.journal = db.sb.journal,
		.first_receipt = db.sb.first_receipt,
		.n_receipts = db.n_receipts,
		.bytes = db.bytes,
	};
	rc = zrecord_encode(&tmp_z, rec, sizeof(rec), &len);
	if (rc != 0) {
		return rc;
	}

	/* Step 1 is the Z report itself. Once it is stored the period is
	 * closed, so the rest is what period_open() does after a power cut
	 * too. Until it succeeds, `repair` keeps sales out of a period that
	 * already has its report. */
	db.repair = true;
	rc = seq->set(db.zreports, db.sb.z_next - 1, rec, len);
	if (rc == 0) {
		rc = repair();
	}
	if (rc != 0 && db.sb.z_next != number) {
		/* Closed all the same. What is missing is the new period's
		 * journal, and the first sale tries that again. */
		LOG_WRN("no journal for the new period yet: %d", rc);
		return 0;
	}
	return rc;
}

int posdb_zreport_get(uint32_t number, struct pos_zreport *out)
{
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (number >= db.sb.z_next) {
		return -ENOENT;
	}
	rc = zrecord_get(number, &tmp_z);
	if (rc == 0) {
		*out = tmp_z.z;
	}
	return rc;
}

int posdb_idle(void)
{
	struct superblock *sb;
	uint32_t len;
	int rc;

	if (!db.open) {
		return -ENODEV;
	}
	if (db.bytes + db.sb.closed_bytes <= BUDGET ||
	    db.sb.oldest_z >= db.sb.z_next) {
		return 0;
	}
	rc = zrecord_get(db.sb.oldest_z, &tmp_z);
	if (rc != 0) {
		return rc == -ENOENT ? -EIO : rc;
	}

	/* A few receipts at a time, newest first, then the empty journal, then
	 * the superblock. Each step can be repeated. */
	rc = seq->len(tmp_z.journal, &len);
	if (rc == 0 && len > 0) {
		rc = seq->truncate(tmp_z.journal,
				   len > REMOVE_STEP ? len - REMOVE_STEP : 0);
		return rc != 0 ? rc : 1;
	}
	if (rc != 0 && rc != -ENOENT) {
		return rc;
	}
	/* -ENOENT too: a journal whose removal was cut short answers that, and
	 * only destroy() releases the rest of it. */
	rc = seq->destroy(tmp_z.journal);
	if (rc != 0 && rc != -ENOENT) {
		return rc;
	}
	LOG_INF("receipts of Z report %u removed", (unsigned int)db.sb.oldest_z);
	sb = sb_edit();
	sb->oldest_z++;
	sb->closed_bytes -= MIN(sb->closed_bytes, tmp_z.bytes);
	rc = sb_commit();
	return rc != 0 ? rc : 1;
}

/* -- audit trail ---------------------------------------------------------- */

void posdb_audit(uint32_t time, uint8_t operator_number,
		 enum posdb_event_type type, uint32_t arg)
{
	const struct posdb_event ev = { time, operator_number, type, arg };
	uint8_t buf[24];
	size_t len;
	int rc;

	if (!db.open || !db.audit_open) {
		return;
	}
	rc = event_encode(&ev, buf, sizeof(buf), &len);
	if (rc == 0) {
		rc = logring_append(&db.audit, buf, len, NULL);
	}
	if (rc != 0) {
		LOG_WRN("audit record lost: %d", rc);
	}
}

int posdb_audit_walk(posdb_event_fn fn, void *user)
{
	struct posdb_event ev;
	logring_cursor c;
	uint8_t buf[24];
	size_t len;
	int rc;

	if (!db.open || !db.audit_open) {
		return -ENODEV;
	}
	rc = logring_seek_oldest(&db.audit, &c);
	while (rc == 0) {
		rc = logring_next(&db.audit, &c, buf, sizeof(buf), &len, NULL);
		if (rc == 0 && event_decode(buf, len, &ev) == 0) {
			fn(&ev, user);
		}
	}
	return rc == -ENOENT ? 0 : rc;
}
