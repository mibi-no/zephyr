/* Copyright (c) 2026 Nordic Semiconductor ASA
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BSIM_PSA_MIGRATION_COMMON_H_
#define BSIM_PSA_MIGRATION_COMMON_H_

#include <stdint.h>

#include <zephyr/bluetooth/addr.h>
#include <zephyr/bluetooth/conn.h>

#define BOND_COUNT_MAX 2

/* The central has a bond with each of the `bond_count` identities of the peripheral. The
 * peripheral has a bond with the central for each of its identities.
 */
struct scenario {
	uint8_t bond_count;
};

/* The identity addresses are fixed, so that the stored records match the devices after a reboot */
const bt_addr_le_t *central_identity(void);
const bt_addr_le_t *peripheral_identity(uint8_t id);

/* Create the identities of the device before `bt_enable()` */
void central_ids_create(void);
void peripheral_ids_create(const struct scenario *scenario);

/* Write the bonds the way the host version without PSA keys stored them. This does not use the
 * Bluetooth host, so the next boot is the first one that has the records of the old version.
 */
void central_records_seed(const struct scenario *scenario);
void peripheral_records_seed(const struct scenario *scenario);

/* Expect `count` records of the current version. Call after `settings_load()`. */
void records_check_migrated(uint8_t count);

/* Fail the test if the devices pair, as the stored bonds must be enough to encrypt the link */
void pairing_forbid(void);

/* Check the link of an encrypted connection with the bonded peer `peer` */
void link_check(struct bt_conn *conn, const bt_addr_le_t *peer);

void central_run(const struct scenario *scenario);
void peripheral_run(const struct scenario *scenario);

#endif /* BSIM_PSA_MIGRATION_COMMON_H_ */
