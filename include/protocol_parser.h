#ifndef PROTOCOL_PARSER_H
#define PROTOCOL_PARSER_H

#include "protocol.h"

typedef enum {
    PROTOCOL_PARSE_OK = 0,
    PROTOCOL_PARSE_BAD_REQUEST,
    PROTOCOL_PARSE_UNKNOWN_COMMAND
} ProtocolParseStatus;

typedef struct {
    char *command;
    char *args[MAX_ARGS];
    size_t arg_count;
} ProtocolMessage;

/* Parse a mutable, CRLF-stripped protocol line in place. */
ProtocolParseStatus protocol_parse(char *line, ProtocolMessage *message);

#endif
