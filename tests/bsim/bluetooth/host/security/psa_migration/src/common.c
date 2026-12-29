/* Copyright (c) 2026 Nordic Semiconductor ASA
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>

#include "babblekit/testcase.h"
#include "common.h"
#include "keys.h"
#include "settings.h"

LOG_MODULE_REGISTER(bt_bsim_psa_migration, LOG_LEVEL_DBG);

/* The records of the host before the keys moved to PSA, which are migrated. */
#define LEGACY_CFG_VERSION 17U

/* The maximum encryption key size, which the stored LTKs have */
#define ENC_KEY_SIZE 16U

BUILD_ASSERT(!IS_ENABLED(CONFIG_BT_KEYS_OVERWRITE_OLDEST),
	     "The legacy record layout of this test has no aging counter");

#define LEGACY_CFG_FLAGS (IS_ENABLED(CONFIG_BT_SMP_SC_PAIR_ONLY) ? BT_KEYS_CFG_SC_PAIR_ONLY : 0U)

/* A copy of the layout of the records of the host that does not use PSA keys, in which the values
 * of the keys are stored as they are. It must stay as it was in that host, so it must not be
 * changed to follow the current `struct bt_keys`.
 */
struct ltk_legacy {
	uint8_t rand_val[8];
	uint8_t ediv[2];
	uint8_t val[16];
};

struct irk_legacy {
	uint8_t val[16];
	bt_addr_t rpa;
};

struct keys_legacy {
	uint8_t id;
	bt_addr_le_t addr;
	uint8_t state;
	uint8_t storage_start[0] __aligned(sizeof(void *));
	uint8_t cfg_version;
	uint8_t cfg_flags[3];
	uint8_t enc_size;
	uint8_t flags;
	uint16_t keys;
	struct ltk_legacy ltk;
	struct irk_legacy irk;
#if !defined(CONFIG_BT_SMP_SC_PAIR_ONLY)
	struct ltk_legacy periph_ltk;
#endif
};

#define KEYS_LEGACY_LEN (sizeof(struct keys_legacy) - offsetof(struct keys_legacy, storage_start))

/* The identity addresses are static random, see Core v6.0, Vol 6, Part B, 1.3.2.1 */
static const bt_addr_le_t central_id = {
	.type = BT_ADDR_LE_RANDOM,
	.a = {{0x01, 0x00, 0x00, 0x00, 0x00, 0xC0}},
};

static const bt_addr_le_t peripheral_ids[BOND_COUNT_MAX] = {
	{.type = BT_ADDR_LE_RANDOM, .a = {{0x01, 0x00, 0x00, 0x00, 0x00, 0xC1}}},
	{.type = BT_ADDR_LE_RANDOM, .a = {{0x02, 0x00, 0x00, 0x00, 0x00, 0xC1}}},
};

/* The LTK of the bond of the peripheral identity `id`, the same on both devices */
static const uint8_t ltks[BOND_COUNT_MAX][16] = {
	{0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
	 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f},
	{0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
	 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f},
};

/* The IRKs of the devices, which are only used with the privacy */
static const uint8_t central_irk[16] = {
	0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47,
	0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
};

static const uint8_t peripheral_irks[BOND_COUNT_MAX][16] = {
	{0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57,
	 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f},
	{0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67,
	 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f},
};

const bt_addr_le_t *central_identity(void)
{
	return &central_id;
}

const bt_addr_le_t *peripheral_identity(uint8_t id)
{
	__ASSERT_NO_MSG(id < BOND_COUNT_MAX);

	return &peripheral_ids[id];
}

static void id_create(const bt_addr_le_t *addr, const uint8_t irk[16], uint8_t expected_id)
{
	bt_addr_le_t id_addr;
	uint8_t id_irk[16];
	int id;

	bt_addr_le_copy(&id_addr, addr);

	if (IS_ENABLED(CONFIG_BT_PRIVACY)) {
		(void)memcpy(id_irk, irk, sizeof(id_irk));
		id = bt_id_create(&id_addr, id_irk);
	} else {
		id = bt_id_create(&id_addr, NULL);
	}

	if (id != expected_id) {
		TEST_FAIL("Failed to create identity %u (err %d)", expected_id, id);
	}
}

void central_ids_create(void)
{
	id_create(&central_id, central_irk, BT_ID_DEFAULT);
}

void peripheral_ids_create(const struct scenario *scenario)
{
	for (uint8_t id = 0; id < scenario->bond_count; id++) {
		id_create(&peripheral_ids[id], peripheral_irks[id], id);
	}
}

static void record_seed(const bt_addr_le_t *peer, uint8_t local_id, const uint8_t ltk[16],
			const uint8_t irk[16])
{
	struct keys_legacy legacy = {0};
	char id_str[sizeof("0")];
	char path[sizeof("bt/keys/001122334455t/0")];
	int err;

	legacy.cfg_version = LEGACY_CFG_VERSION;
	legacy.cfg_flags[0] = (uint8_t)(LEGACY_CFG_FLAGS & 0xFFU);
	legacy.enc_size = ENC_KEY_SIZE;
	legacy.flags = BT_KEYS_SC;
	legacy.keys = BT_KEYS_LTK_P256;
	(void)memcpy(legacy.ltk.val, ltk, sizeof(legacy.ltk.val));

	if (IS_ENABLED(CONFIG_BT_PRIVACY)) {
		legacy.keys |= BT_KEYS_IRK;
		(void)memcpy(legacy.irk.val, irk, sizeof(legacy.irk.val));
	}

	(void)snprintk(id_str, sizeof(id_str), "%u", local_id);
	err = bt_settings_encode_key(path, sizeof(path), "keys", peer,
				     (local_id == BT_ID_DEFAULT) ? NULL : id_str);
	if (err != 0) {
		TEST_FAIL("Failed to encode the key of %s (err %d)", bt_addr_le_str(peer), err);
	}

	err = settings_save_one(path, legacy.storage_start, KEYS_LEGACY_LEN);
	if (err != 0) {
		TEST_FAIL("Failed to store %s (err %d)", path, err);
	}

	LOG_DBG("Stored the legacy record %s (%zu bytes)", path, KEYS_LEGACY_LEN);
}

static void settings_init(void)
{
	int err = settings_subsys_init();

	if (err != 0) {
		TEST_FAIL("Failed to initialize settings (err %d)", err);
	}
}

void central_records_seed(const struct scenario *scenario)
{
	settings_init();

	for (uint8_t id = 0; id < scenario->bond_count; id++) {
		record_seed(&peripheral_ids[id], BT_ID_DEFAULT, ltks[id], peripheral_irks[id]);
	}
}

void peripheral_records_seed(const struct scenario *scenario)
{
	settings_init();

	for (uint8_t id = 0; id < scenario->bond_count; id++) {
		record_seed(&central_id, id, ltks[id], central_irk);
	}
}

struct record_count {
	uint8_t count;
};

static int record_check(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg,
			void *param)
{
	struct record_count *records = param;
	uint8_t cfg_version;
	ssize_t read_len = read_cb(cb_arg, &cfg_version, sizeof(cfg_version));

	if (read_len != sizeof(cfg_version)) {
		TEST_FAIL("Failed to read the record %s (err %zd)", key, read_len);
	}

	if ((cfg_version == LEGACY_CFG_VERSION) || (len == KEYS_LEGACY_LEN)) {
		TEST_FAIL("The record %s was not migrated (version %u, %zu bytes)", key,
			  cfg_version, len);
	}

	LOG_DBG("Record %s is of version %u (%zu bytes)", key, cfg_version, len);
	records->count++;

	return 0;
}

void records_check_migrated(uint8_t count)
{
	struct record_count records = {0};
	int err = settings_load_subtree_direct("bt/keys", record_check, &records);

	if (err != 0) {
		TEST_FAIL("Failed to read the key records (err %d)", err);
	}

	if (records.count != count) {
		TEST_FAIL("Expected %u key records, found %u", count, records.count);
	}
}

static void pairing_complete(struct bt_conn *conn, bool bonded)
{
	TEST_FAIL("Paired with %s, the stored bond was not used", bt_conn_dst_str(conn));
}

static void pairing_failed(struct bt_conn *conn, enum bt_security_err reason)
{
	TEST_FAIL("Pairing with %s failed (reason %d)", bt_conn_dst_str(conn), reason);
}

static struct bt_conn_auth_info_cb auth_info_cb = {
	.pairing_complete = pairing_complete,
	.pairing_failed = pairing_failed,
};

void pairing_forbid(void)
{
	int err = bt_conn_auth_info_cb_register(&auth_info_cb);

	if (err != 0) {
		TEST_FAIL("Failed to register the authentication callbacks (err %d)", err);
	}
}

void link_check(struct bt_conn *conn, const bt_addr_le_t *peer)
{
	struct bt_conn_info info;
	int err = bt_conn_get_info(conn, &info);

	if (err != 0) {
		TEST_FAIL("Failed to get the connection info (err %d)", err);
	}

	/* The address of the peer is its identity address, resolved with the migrated IRK */
	if (!bt_addr_eq(&info.le.dst->a, &peer->a) || BT_ADDR_IS_RPA(&info.le.dst->a)) {
		TEST_FAIL("Peer %s is not the identity %s", bt_addr_le_str(info.le.dst),
			  bt_addr_le_str(peer));
	}

	if (info.security.level < BT_SECURITY_L2) {
		TEST_FAIL("Link with %s is not encrypted (level %d)", bt_addr_le_str(peer),
			  info.security.level);
	}

	if (info.security.enc_key_size != ENC_KEY_SIZE) {
		TEST_FAIL("Link with %s has the key size %u", bt_addr_le_str(peer),
			  info.security.enc_key_size);
	}
}
