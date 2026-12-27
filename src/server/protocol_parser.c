#include "protocol_parser.h"

#include <string.h>

typedef struct {
    const char *name;
    size_t min_args;
    size_t max_args;
} CommandSpec;

static const CommandSpec commands[] = {
    {CMD_REGISTER, 2, 2}, {CMD_LOGIN, 2, 2}, {CMD_LOGOUT, 0, 0},
    {CMD_CREATE_ROOM, 1, 1}, {CMD_LIST_ROOMS, 0, 0},
    {CMD_JOIN_ROOM, 1, 1}, {CMD_LEAVE_ROOM, 0, 0},
    {CMD_ADD_ITEM, 4, 5}, {CMD_DEL_ITEM, 2, 2},
    {CMD_GET_ITEM, 2, 2}, {CMD_LIST_ITEMS, 1, 1}, {CMD_START_AUCTION, 1, 1},
    {CMD_BID, 3, 3}, {CMD_BUY_NOW, 2, 2}, {CMD_PING, 0, 0},
    {"QUIT", 0, 0}
};

ProtocolParseStatus protocol_parse(char *line, ProtocolMessage *message) {
    if (line == NULL || message == NULL || line[0] == '\0' ||
        strnlen(line, MAX_LINE_LENGTH) >= MAX_LINE_LENGTH || strpbrk(line, "\r\n")) {
        return PROTOCOL_PARSE_BAD_REQUEST;
    }

    memset(message, 0, sizeof(*message));
    message->command = line;

    char *separator = strchr(line, FIELD_SEPARATOR_CHAR);
    if (separator != NULL) {
        *separator = '\0';
        char *field = separator + 1;
        while (true) {
            // Older clients send a trailing separator for an omitted description.
            if (!*field && message->arg_count == 4 &&
                strcmp(message->command, CMD_ADD_ITEM) == 0) break;
            if (*field == '\0' || message->arg_count >= MAX_ARGS) {
                return PROTOCOL_PARSE_BAD_REQUEST;
            }
            separator = strchr(field, FIELD_SEPARATOR_CHAR);
            if (separator != NULL) {
                if (separator == field) return PROTOCOL_PARSE_BAD_REQUEST;
                *separator = '\0';
            }
            message->args[message->arg_count++] = field;
            if (separator == NULL) break;
            field = separator + 1;
        }
    }

    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        if (strcmp(message->command, commands[i].name) == 0) {
            return message->arg_count >= commands[i].min_args &&
                   message->arg_count <= commands[i].max_args
                ? PROTOCOL_PARSE_OK : PROTOCOL_PARSE_BAD_REQUEST;
        }
    }
    return PROTOCOL_PARSE_UNKNOWN_COMMAND;
}
