#include "unity.h"
#include "room.h"

#include <stdio.h>
#include <string.h>

void setUp(void) {
    room_manager_init();
}

void tearDown(void) {
}

static void test_create_room_assigns_incrementing_ids(void) {
    int first_id = -1;
    int second_id = -1;

    TEST_ASSERT_EQUAL(STATUS_CREATED, room_create("alice", "Vintage", &first_id));
    TEST_ASSERT_EQUAL(STATUS_CREATED, room_create("bob", "Collectibles", &second_id));
    TEST_ASSERT_EQUAL(1, first_id);
    TEST_ASSERT_EQUAL(2, second_id);
}

static void test_create_room_rejects_invalid_arguments(void) {
    int room_id = -1;

    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create(NULL, "Room", &room_id));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create("", "Room", &room_id));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create("alice", NULL, &room_id));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create("alice", "", &room_id));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create("alice", "Room", NULL));
}

static void test_create_room_rejects_invalid_names(void) {
    int room_id = -1;
    char too_long[MAX_ROOM_NAME_LEN + 1];
    memset(too_long, 'x', sizeof(too_long) - 1);
    too_long[sizeof(too_long) - 1] = '\0';

    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create("alice", "Bad|Name", &room_id));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create("alice", "Bad\nName", &room_id));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create("alice", "Bad\rName", &room_id));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, room_create("alice", too_long, &room_id));
}

static void test_create_room_rejects_duplicate_names(void) {
    int room_id = -1;

    TEST_ASSERT_EQUAL(STATUS_CREATED, room_create("alice", "Shared", &room_id));
    TEST_ASSERT_EQUAL(ERR_ROOM_ALREADY_EXISTS, room_create("bob", "Shared", &room_id));
}

static void test_create_room_enforces_room_limit(void) {
    int room_id = -1;
    char name[MAX_ROOM_NAME_LEN];

    for (int i = 0; i < MAX_ROOMS; ++i) {
        snprintf(name, sizeof(name), "Room%d", i);
        TEST_ASSERT_EQUAL(STATUS_CREATED, room_create("owner", name, &room_id));
    }
    TEST_ASSERT_EQUAL(ERR_ROOM_LIMIT, room_create("owner", "Overflow", &room_id));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_create_room_assigns_incrementing_ids);
    RUN_TEST(test_create_room_rejects_invalid_arguments);
    RUN_TEST(test_create_room_rejects_invalid_names);
    RUN_TEST(test_create_room_rejects_duplicate_names);
    RUN_TEST(test_create_room_enforces_room_limit);
    return UNITY_END();
}
