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

    for (int i = 0; i < ROOM_MAX_ROOMS; ++i) {
        snprintf(name, sizeof(name), "Room%d", i);
        TEST_ASSERT_EQUAL(STATUS_CREATED, room_create("owner", name, &room_id));
    }
    TEST_ASSERT_EQUAL(ERR_ROOM_LIMIT, room_create("owner", "Overflow", &room_id));
}

static void init_user(ClientSession *session, const char *name) {
    memset(session, 0, sizeof(*session));
    session->is_authenticated = true;
    session->current_room_id = -1;
    snprintf(session->username, sizeof(session->username), "%s", name);
}

static void test_join_leave_tracks_members_and_enforces_single_room(void) {
    ClientSession alice, bob;
    int first, second;
    init_user(&alice, "alice");
    init_user(&bob, "bob");
    TEST_ASSERT_EQUAL(STATUS_CREATED, room_create("alice", "One", &first));
    TEST_ASSERT_EQUAL(STATUS_CREATED, room_create("bob", "Two", &second));
    TEST_ASSERT_EQUAL(ERR_ROOM_NOT_FOUND, room_join(&alice, 99));
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, room_join(&alice, first));
    TEST_ASSERT_EQUAL(1, room_member_count(first));
    TEST_ASSERT_EQUAL(ERR_ALREADY_IN_ROOM, room_join(&alice, second));
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, room_join(&bob, first));
    TEST_ASSERT_EQUAL(2, room_member_count(first));
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, room_leave(&alice));
    TEST_ASSERT_EQUAL(1, room_member_count(first));
    TEST_ASSERT_EQUAL(-1, alice.current_room_id);
    TEST_ASSERT_EQUAL(ERR_NOT_IN_ROOM, room_leave(&alice));
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, room_join(&alice, second));
    TEST_ASSERT_EQUAL(1, room_member_count(second));
}

static void test_room_get_and_authentication_checks(void) {
    ClientSession guest, user;
    int id;
    init_user(&guest, "guest");
    guest.is_authenticated = false;
    init_user(&user, "user");
    TEST_ASSERT_EQUAL(STATUS_CREATED, room_create("owner", "Room", &id));
    TEST_ASSERT_NULL(room_get(0));
    TEST_ASSERT_NOT_NULL(room_get(id));
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, room_join(&guest, id));
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, room_leave(&guest));
    TEST_ASSERT_EQUAL(0, room_member_count(99));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_create_room_assigns_incrementing_ids);
    RUN_TEST(test_create_room_rejects_invalid_arguments);
    RUN_TEST(test_create_room_rejects_invalid_names);
    RUN_TEST(test_create_room_rejects_duplicate_names);
    RUN_TEST(test_create_room_enforces_room_limit);
    RUN_TEST(test_join_leave_tracks_members_and_enforces_single_room);
    RUN_TEST(test_room_get_and_authentication_checks);
    return UNITY_END();
}
