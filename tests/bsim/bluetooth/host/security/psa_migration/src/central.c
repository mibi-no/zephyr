/* Copyright (c) 2026 Nordic Semiconductor ASA
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci_types.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>

#include "babblekit/flags.h"
#include "babblekit/testcase.h"
#include "common.h"

LOG_MODULE_DECLARE(bt_bsim_psa_migration, LOG_LEVEL_DBG);

static struct bt_conn *conns[BOND_COUNT_MAX];
static const bt_addr_le_t *wanted_peer;
static atomic_t connected_count;
static atomic_t secured_count;
static atomic_t disconnected_count;

static void device_found(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
			 struct net_buf_simple *ad)
{
	/* The address is the identity address when the IRK of the peripheral is used to resolve
	 * its RPA. Connect with the identity address, as the host would after a pairing.
	 */
	const bt_addr_le_t peer = {.type = BT_ADDR_LE_RANDOM, .a = addr->a};
	int err;

	if ((wanted_peer == NULL) || (type != BT_GAP_ADV_TYPE_ADV_IND) ||
	    !bt_addr_eq(&addr->a, &wanted_peer->a)) {
		return;
	}

	LOG_DBG("Found %s", bt_addr_le_str(&peer));
	wanted_peer = NULL;

	err = bt_le_scan_stop();
	if (err != 0) {
		TEST_FAIL("Failed to stop scanning (err %d)", err);
	}

	err = bt_conn_le_create(&peer, BT_CONN_LE_CREATE_CONN, BT_LE_CONN_PARAM_DEFAULT,
				&conns[atomic_get(&connected_count)]);
	if (err != 0) {
		TEST_FAIL("Failed to connect to %s (err %d)", bt_addr_le_str(&peer), err);
	}
}

static void connected(struct bt_conn *conn, uint8_t err)
{
	if (err != 0) {
		TEST_FAIL("Failed to connect to %s (err 0x%02x)", bt_conn_dst_str(conn), err);
	}

	LOG_DBG("Connected to %s", bt_conn_dst_str(conn));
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

static void connect_and_encrypt(uint8_t id)
{
	int err;

	wanted_peer = peripheral_identity(id);

	err = bt_le_scan_start(BT_LE_SCAN_PASSIVE, device_found);
	if (err != 0) {
		TEST_FAIL("Failed to start scanning (err %d)", err);
	}

	WAIT_FOR_VAL(connected_count, id + 1);

	/* The keys of the stored bond are used. If they are lost, this pairs and the test fails */
	err = bt_conn_set_security(conns[id], BT_SECURITY_L2);
	if (err != 0) {
		TEST_FAIL("Failed to set the security (err %d)", err);
	}

	WAIT_FOR_VAL(secured_count, id + 1);
	link_check(conns[id], peripheral_identity(id));
}

void central_run(const struct scenario *scenario)
{
	int err;

	central_ids_create();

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

	for (uint8_t id = 0; id < scenario->bond_count; id++) {
		connect_and_encrypt(id);
	}

	for (uint8_t id = 0; id < scenario->bond_count; id++) {
		err = bt_conn_disconnect(conns[id], BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		if (err != 0) {
			TEST_FAIL("Failed to disconnect (err %d)", err);
		}
	}

	WAIT_FOR_VAL(disconnected_count, scenario->bond_count);

	for (uint8_t id = 0; id < scenario->bond_count; id++) {
		bt_conn_unref(conns[id]);
	}

	TEST_PASS("Central passed");
}
