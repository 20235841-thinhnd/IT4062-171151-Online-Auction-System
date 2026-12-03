#ifndef PARSER_H
#define PARSER_H

#include "protocol.h"
#include <stddef.h>

typedef enum {
    REQUEST_PING,
    REQUEST_QUIT,
    REQUEST_REGISTER,
    REQUEST_LOGIN,
    REQUEST_LOGOUT,
    REQUEST_CREATE_ROOM,
    REQUEST_LIST_ROOMS,
    REQUEST_JOIN_ROOM,
    REQUEST_LEAVE_ROOM,
    REQUEST_ADD_ITEM,
    REQUEST_DEL_ITEM,
    REQUEST_LIST_ITEMS,
    REQUEST_START_AUCTION,
    REQUEST_BID,
    REQUEST_BUY_NOW
} RequestCommand;

typedef struct {
    RequestCommand command;
    size_t argc;
    char *argv[MAX_ARGS];
} Request;

typedef enum {
    PARSER_OK = 0,
    PARSER_BAD_REQUEST,
    PARSER_UNKNOWN_COMMAND
} ParserStatus;

/*
 * Parse one CRLF-stripped request in place. Argument strings point into line,
 * so they remain valid only while the caller keeps line alive.
 */
ParserStatus request_parse(char *line, Request *request,
                           char *error_message, size_t error_message_size);

/* Format a single OK/ERR response and append the protocol CRLF delimiter. */
int protocol_format_response(char *out, size_t out_size, bool success,
                             int code, const char *message);

#endif
