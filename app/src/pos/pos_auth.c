/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Roles and PINs. The hash is salted, so equal PINs do not look equal in the
 * store, but a PIN is short: whoever can read the flash can try them all.
 */

#include <errno.h>
#include <string.h>

#include <psa/crypto.h>

#include "pos.h"

bool pos_role_may(uint8_t role, enum pos_right right)
{
	switch (right) {
	case POS_MAY_SELL:
	case POS_MAY_REPORT_OWN:
		return role < POS_ROLES;
	case POS_MAY_REPORT_ALL:
	case POS_MAY_CLOSE_PERIOD:
	case POS_MAY_EDIT_PRODUCTS:
		return role == POS_ROLE_MANAGER || role == POS_ROLE_ADMIN;
	case POS_MAY_ADMIN:
		return role == POS_ROLE_ADMIN;
	}
	return false;
}

const char *pos_role_str(uint8_t role)
{
	static const char *const str[POS_ROLES] = {
		[POS_ROLE_CASHIER] = "cashier",
		[POS_ROLE_MANAGER] = "manager",
		[POS_ROLE_ADMIN]   = "admin",
	};

	return role < POS_ROLES ? str[role] : "?";
}

bool pos_pin_valid(const char *pin)
{
	size_t n = strlen(pin);

	if (n < POS_PIN_MIN || n > POS_PIN_MAX) {
		return false;
	}
	for (size_t i = 0; i < n; i++) {
		if (pin[i] < '0' || pin[i] > '9') {
			return false;
		}
	}
	return true;
}

static int pin_hash(const uint8_t salt[POS_SALT_LEN], const char *pin,
		    uint8_t out[POS_HASH_LEN])
{
	uint8_t msg[POS_SALT_LEN + POS_PIN_MAX];
	size_t n = strlen(pin), got;
	psa_status_t st;

	memcpy(msg, salt, POS_SALT_LEN);
	memcpy(msg + POS_SALT_LEN, pin, n);
	st = psa_crypto_init();
	if (st == PSA_SUCCESS) {
		st = psa_hash_compute(PSA_ALG_SHA_256, msg, POS_SALT_LEN + n,
				      out, POS_HASH_LEN, &got);
	}
	return st == PSA_SUCCESS ? 0 : -EIO;
}

int pos_pin_set(struct pos_operator *op, const char *pin)
{
	uint8_t salt[POS_SALT_LEN], hash[POS_HASH_LEN];

	if (!pos_pin_valid(pin)) {
		return -EINVAL;
	}
	if (psa_crypto_init() != PSA_SUCCESS ||
	    psa_generate_random(salt, sizeof(salt)) != PSA_SUCCESS ||
	    pin_hash(salt, pin, hash) != 0) {
		return -EIO;
	}
	memcpy(op->salt, salt, sizeof(salt));
	memcpy(op->hash, hash, sizeof(hash));
	return 0;
}

bool pos_pin_matches(const struct pos_operator *op, const char *pin)
{
	uint8_t hash[POS_HASH_LEN];
	uint8_t diff = 0;

	if (!pos_pin_valid(pin) || pin_hash(op->salt, pin, hash) != 0) {
		return false;
	}
	for (int i = 0; i < POS_HASH_LEN; i++) {
		diff |= hash[i] ^ op->hash[i];
	}
	return diff == 0;
}

uint32_t pos_lockout_s(uint8_t failed)
{
	if (failed < 3) {
		return 0;
	}
	return failed >= 10 ? 3600u : 30u << (failed - 3);
}
