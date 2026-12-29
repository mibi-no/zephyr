/* Copyright (c) 2026 Nordic Semiconductor ASA
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>

#include "babblekit/testcase.h"
#include "bstests.h"
#include "common.h"

/* Each device runs two kinds of tests on the same flash:
 *  - `seed`: stores the bonds as the host version without PSA keys did, without the host.
 *  - `run`: boots the current host, which migrates the bonds, and encrypts the links with them.
 *    It runs again to boot with the bonds that are already migrated.
 */
#define SCENARIO_TESTS(_name, _bond_count)                                                         \
	static const struct scenario _name = {.bond_count = _bond_count};                          \
	static void _name##_central_seed(void)                                                     \
	{                                                                                          \
		central_records_seed(&_name);                                                      \
		TEST_PASS("Central seeded");                                                       \
	}                                                                                          \
	static void _name##_peripheral_seed(void)                                                  \
	{                                                                                          \
		peripheral_records_seed(&_name);                                                   \
		TEST_PASS("Peripheral seeded");                                                    \
	}                                                                                          \
	static void _name##_central_run(void)                                                      \
	{                                                                                          \
		central_run(&_name);                                                               \
	}                                                                                          \
	static void _name##_peripheral_run(void)                                                   \
	{                                                                                          \
		peripheral_run(&_name);                                                            \
	}

#define SCENARIO_TEST_DEFS(_name)                                                                  \
	{.test_id = #_name "_central_seed", .test_main_f = _name##_central_seed},                 \
	{.test_id = #_name "_peripheral_seed", .test_main_f = _name##_peripheral_seed},           \
	{.test_id = #_name "_central_run", .test_main_f = _name##_central_run},                   \
	{.test_id = #_name "_peripheral_run", .test_main_f = _name##_peripheral_run}

/* One bond per device */
SCENARIO_TESTS(single, 1)
/* The peripheral has a bond with the central on each of its two identities, so the central has two
 * bonds
 */
SCENARIO_TESTS(multi_id, 2)

static const struct bst_test_instance test_defs[] = {
	SCENARIO_TEST_DEFS(single),
	SCENARIO_TEST_DEFS(multi_id),
	BSTEST_END_MARKER,
};

static struct bst_test_list *install(struct bst_test_list *tests)
{
	return bst_add_tests(tests, test_defs);
}

bst_test_install_t test_installers[] = {install, NULL};

int main(void)
{
	bst_main();

	return 0;
}
