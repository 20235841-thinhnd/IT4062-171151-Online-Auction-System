#include "unity.h"
#include "protocol_parser.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void assert_parse_ok(char *line, const char *command, size_t argc) {
    ProtocolMessage message;
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_OK, protocol_parse(line, &message));
    TEST_ASSERT_EQUAL_STRING(command, message.command);
    TEST_ASSERT_EQUAL(argc, message.arg_count);
}

static void test_commands_and_arguments_parse(void) {
    char register_line[] = "REGISTER|alice|secret";
    assert_parse_ok(register_line, CMD_REGISTER, 2);
    char *register_args[] = {"alice", "secret"};
    char register_check[] = "REGISTER|alice|secret";
    ProtocolMessage message;
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_OK, protocol_parse(register_check, &message));
    TEST_ASSERT_EQUAL_STRING(register_args[0], message.args[0]);
    TEST_ASSERT_EQUAL_STRING(register_args[1], message.args[1]);

    char bid_line[] = "BID|7|3|120000";
    assert_parse_ok(bid_line, CMD_BID, 3);
    char add_line[] = "ADD_ITEM|7|Camera|100000|300000|Used";
    assert_parse_ok(add_line, CMD_ADD_ITEM, 5);
    char simple_line[] = "LIST_ROOMS";
    assert_parse_ok(simple_line, CMD_LIST_ROOMS, 0);
}

static void test_parser_splits_fields_in_place(void) {
    char line[] = "JOIN_ROOM|12";
    ProtocolMessage message;
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_OK, protocol_parse(line, &message));
    TEST_ASSERT_EQUAL_STRING(CMD_JOIN_ROOM, message.command);
    TEST_ASSERT_EQUAL(1, message.arg_count);
    TEST_ASSERT_EQUAL_STRING("12", message.args[0]);
}

static void test_missing_or_extra_arguments_are_rejected(void) {
    ProtocolMessage message;
    char missing[] = "LOGIN|alice";
    char extra[] = "PING|unexpected";
    char trailing[] = "BID|1|2|";
    char middle_empty[] = "BID|1||10000";
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(missing, &message));
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(extra, &message));
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(trailing, &message));
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(middle_empty, &message));
}

static void test_invalid_lines_and_unknown_command(void) {
    ProtocolMessage message;
    char empty[] = "";
    char unknown[] = "FLY|now";
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(NULL, &message));
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(empty, &message));
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse("PING", NULL));
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_UNKNOWN_COMMAND, protocol_parse(unknown, &message));
}

static void test_too_many_arguments_and_overlong_line_are_rejected(void) {
    ProtocolMessage message;
    char too_many[] = "BID|1|2|3|4|5|6|7|8";
    char long_line[MAX_LINE_LENGTH + 1];
    memset(long_line, 'x', sizeof(long_line) - 1);
    long_line[sizeof(long_line) - 1] = '\0';
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(too_many, &message));
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(long_line, &message));
}

static void test_optional_description_and_item_lookup(void) {
    char omitted[] = "ADD_ITEM|1|Book|10000|20000";
    char trailing[] = "ADD_ITEM|1|Book|10000|20000|";
    char lookup[] = "GET_ITEM|1|2";
    char missing[] = "GET_ITEM|1";
    char embedded[] = "CREATE_ROOM|name\nPING";
    ProtocolMessage msg;
    assert_parse_ok(omitted, CMD_ADD_ITEM, 4);
    assert_parse_ok(trailing, CMD_ADD_ITEM, 4);
    assert_parse_ok(lookup, CMD_GET_ITEM, 2);
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(missing, &msg));
    TEST_ASSERT_EQUAL(PROTOCOL_PARSE_BAD_REQUEST, protocol_parse(embedded, &msg));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_optional_description_and_item_lookup);
    RUN_TEST(test_commands_and_arguments_parse);
    RUN_TEST(test_parser_splits_fields_in_place);
    RUN_TEST(test_missing_or_extra_arguments_are_rejected);
    RUN_TEST(test_invalid_lines_and_unknown_command);
    RUN_TEST(test_too_many_arguments_and_overlong_line_are_rejected);
    return UNITY_END();
}
