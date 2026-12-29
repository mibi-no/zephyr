/* Copyright (c) 2026 Nordic Semiconductor ASA
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gap.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>

#include "babblekit/flags.h"
#include "babblekit/testcase.h"
#include "common.h"

LOG_MODULE_DECLARE(bt_bsim_psa_migration, LOG_LEVEL_DBG);

static struct bt_conn *conns[BOND_COUNT_MAX];
static atomic_t connected_count;
static atomic_t secured_count;
static atomic_t disconnected_count;

static const struct bt_data ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
};

static void connected(struct bt_conn *conn, uint8_t err)
{
	struct bt_conn_info info;

	if (err != 0) {
		TEST_FAIL("Failed to connect (err 0x%02x)", err);
	}

	if (bt_conn_get_info(conn, &info) != 0) {
		TEST_FAIL("Failed to get the connection info");
	}

	LOG_DBG("Connected to %s on identity %u", bt_conn_dst_str(conn), info.id);

	/* Reference of the connection of the identity, released after the disconnection */
	conns[info.id] = bt_conn_ref(conn);
	(void)atomic_inc(&connected_count);
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	LOG_DBG("Disconnected from %s (reason 0x%02x)", bt_conn_dst_str(conn), reason);
	(void)atomic_inc(&disconnected_count);
}

static void security_changed(struct bt_conn *conn, bt_security_t level, enum bt_security_err err)
{
	if (err != BT_SECURITY_ERR_SUCCESS) {
		TEST_FAIL("Security with %s failed (err %d)", bt_conn_dst_str(conn), err);
	}

	LOG_DBG("Security with %s is level %u", bt_conn_dst_str(conn), level);
	(void)atomic_inc(&secured_count);
}

static struct bt_conn_cb conn_cb = {
	.connected = connected,
	.disconnected = disconnected,
	.security_changed = security_changed,
};

static void advertise(uint8_t id)
{
	struct bt_le_adv_param param = BT_LE_ADV_PARAM_INIT(BT_LE_ADV_OPT_CONN,
							    BT_GAP_ADV_FAST_INT_MIN_2,
							    BT_GAP_ADV_FAST_INT_MAX_2, NULL);
	int err;

	param.id = id;

	err = bt_le_adv_start(&param, ad, ARRAY_SIZE(ad), NULL, 0);
	if (err != 0) {
		TEST_FAIL("Failed to start advertising on identity %u (err %d)", id, err);
	}
}

void peripheral_run(const struct scenario *scenario)
{
	int err;

	peripheral_ids_create(scenario);

	err = bt_conn_cb_register(&conn_cb);
	if (err != 0) {
		TEST_FAIL("Failed to register the connection callbacks (err %d)", err);
	}

	err = bt_enable(NULL);
	if (err != 0) {
		TEST_FAIL("Failed to enable Bluetooth (err %d)", err);
	}

	pairing_forbid();

	err = settings_load();
	if (err != 0) {
		TEST_FAIL("Failed to load settings (err %d)", err);
	}

	records_check_migrated(scenario->bond_count);

	/* The central connects to the identities one after another, and encrypts the links with the
	 * stored bonds, which the peripheral can only do after the migration of its records.
	 */
	for (uint8_t id = 0; id < scenario->bond_count; id++) {
		advertise(id);
		WAIT_FOR_VAL(connected_count, id + 1);
		WAIT_FOR_VAL(secured_count, id + 1);
		link_check(conns[id], central_identity());
	}

	WAIT_FOR_VAL(disconnected_count, scenario->bond_count);

	for (uint8_t id = 0; id < scenario->bond_count; id++) {
		bt_conn_unref(conns[id]);
	}

	TEST_PASS("Peripheral passed");
}
