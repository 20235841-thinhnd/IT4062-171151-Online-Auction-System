#include "parser.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name;
    RequestCommand command;
    size_t argc;
} CommandSpec;

static const CommandSpec COMMANDS[] = {
    {CMD_PING, REQUEST_PING, 0},
    {"QUIT", REQUEST_QUIT, 0},
    {CMD_REGISTER, REQUEST_REGISTER, 2},
    {CMD_LOGIN, REQUEST_LOGIN, 2},
    {CMD_LOGOUT, REQUEST_LOGOUT, 0},
    {CMD_CREATE_ROOM, REQUEST_CREATE_ROOM, 1},
    {CMD_LIST_ROOMS, REQUEST_LIST_ROOMS, 0},
    {CMD_JOIN_ROOM, REQUEST_JOIN_ROOM, 1},
    {CMD_LEAVE_ROOM, REQUEST_LEAVE_ROOM, 0},
    {CMD_ADD_ITEM, REQUEST_ADD_ITEM, 5},
    {CMD_DEL_ITEM, REQUEST_DEL_ITEM, 2},
    {CMD_LIST_ITEMS, REQUEST_LIST_ITEMS, 1},
    {CMD_START_AUCTION, REQUEST_START_AUCTION, 1},
    {CMD_BID, REQUEST_BID, 3},
    {CMD_BUY_NOW, REQUEST_BUY_NOW, 2}
};

static void set_error(char *buffer, size_t buffer_size, const char *format, ...) {
    if (buffer == NULL || buffer_size == 0) {
        return;
    }
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, buffer_size, format, args);
    va_end(args);
}

static bool parse_positive_integer(const char *text) {
    if (text == NULL || text[0] == '\0') {
        return false;
    }
    for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            return false;
        }
    }

    errno = 0;
    char *end = NULL;
    long value = strtol(text, &end, 10);
    return errno != ERANGE && end != text && *end == '\0' && value > 0;
}

static bool validate_lengths(const Request *request) {
    switch (request->command) {
        case REQUEST_REGISTER:
        case REQUEST_LOGIN:
            return strlen(request->argv[0]) < MAX_USERNAME_LEN &&
                   strlen(request->argv[1]) < MAX_PASSWORD_LEN;
        case REQUEST_CREATE_ROOM:
            return strlen(request->argv[0]) < MAX_ROOM_NAME_LEN;
        case REQUEST_ADD_ITEM:
            return strlen(request->argv[1]) < MAX_ITEM_NAME_LEN &&
                   strlen(request->argv[4]) < MAX_ITEM_DESC_LEN;
        default:
            return true;
    }
}

static bool validate_numeric_fields(const Request *request) {
    switch (request->command) {
        case REQUEST_JOIN_ROOM:
        case REQUEST_LIST_ITEMS:
        case REQUEST_START_AUCTION:
            return parse_positive_integer(request->argv[0]);
        case REQUEST_DEL_ITEM:
        case REQUEST_BUY_NOW:
            return parse_positive_integer(request->argv[0]) &&
                   parse_positive_integer(request->argv[1]);
        case REQUEST_ADD_ITEM:
            return parse_positive_integer(request->argv[0]) &&
                   parse_positive_integer(request->argv[2]) &&
                   parse_positive_integer(request->argv[3]);
        case REQUEST_BID:
            return parse_positive_integer(request->argv[0]) &&
                   parse_positive_integer(request->argv[1]) &&
                   parse_positive_integer(request->argv[2]);
        default:
            return true;
    }
}

ParserStatus request_parse(char *line, Request *request,
                           char *error_message, size_t error_message_size) {
    if (error_message != NULL && error_message_size > 0) {
        error_message[0] = '\0';
    }
    if (line == NULL || request == NULL || line[0] == '\0') {
        set_error(error_message, error_message_size, "Request is empty");
        return PARSER_BAD_REQUEST;
    }

    memset(request, 0, sizeof(*request));
    for (const char *p = line; *p != '\0'; p++) {
        if (*p == '\r' || *p == '\n') {
            set_error(error_message, error_message_size,
                      "Request must not contain a line delimiter");
            return PARSER_BAD_REQUEST;
        }
    }

    char *separator = strchr(line, FIELD_SEPARATOR_CHAR);
    char *command_name = line;
    if (separator != NULL) {
        *separator = '\0';
    }
    if (command_name[0] == '\0') {
        set_error(error_message, error_message_size, "Command name is empty");
        return PARSER_BAD_REQUEST;
    }

    const CommandSpec *spec = NULL;
    for (size_t i = 0; i < sizeof(COMMANDS) / sizeof(COMMANDS[0]); i++) {
        if (strcmp(command_name, COMMANDS[i].name) == 0) {
            spec = &COMMANDS[i];
            break;
        }
    }
    if (spec == NULL) {
        set_error(error_message, error_message_size, "Unknown command: %s", command_name);
        return PARSER_UNKNOWN_COMMAND;
    }

    request->command = spec->command;
    char *cursor = separator == NULL ? NULL : separator + 1;
    while (cursor != NULL) {
        if (request->argc >= MAX_ARGS) {
            set_error(error_message, error_message_size, "Too many arguments");
            return PARSER_BAD_REQUEST;
        }
        request->argv[request->argc++] = cursor;

        char *next_separator = strchr(cursor, FIELD_SEPARATOR_CHAR);
        if (next_separator == NULL) {
            cursor = NULL;
        } else {
            *next_separator = '\0';
            cursor = next_separator + 1;
        }
    }

    if (request->argc != spec->argc) {
        set_error(error_message, error_message_size,
                  "%s expects %zu argument(s), received %zu",
                  spec->name, spec->argc, request->argc);
        return PARSER_BAD_REQUEST;
    }

    for (size_t i = 0; i < request->argc; i++) {
        bool allow_empty_description = request->command == REQUEST_ADD_ITEM && i == 4;
        if (request->argv[i][0] == '\0' && !allow_empty_description) {
            set_error(error_message, error_message_size,
                      "Argument %zu must not be empty", i + 1);
            return PARSER_BAD_REQUEST;
        }
    }

    if (!validate_lengths(request)) {
        set_error(error_message, error_message_size, "Argument exceeds its maximum length");
        return PARSER_BAD_REQUEST;
    }
    if (!validate_numeric_fields(request)) {
        set_error(error_message, error_message_size,
                  "Numeric arguments must be positive integers in range");
        return PARSER_BAD_REQUEST;
    }

    return PARSER_OK;
}

int protocol_format_response(char *out, size_t out_size, bool success,
                             int code, const char *message) {
    if (out == NULL || out_size == 0 || message == NULL) {
        return -1;
    }

    int written = snprintf(out, out_size, "%s|%d|%s%s",
                           success ? RESP_OK : RESP_ERR,
                           code, message, PROTOCOL_DELIMITER);
    if (written < 0 || (size_t)written >= out_size) {
        return -1;
    }
    return written;
}
