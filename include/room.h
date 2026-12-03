#ifndef ROOM_H
#define ROOM_H

#include "protocol.h"

#define MAX_ROOMS MAX_CLIENTS

typedef struct {
    int id;
    char name[MAX_ROOM_NAME_LEN];
    char owner[MAX_USERNAME_LEN];
    bool active;
} AuctionRoom;

void room_manager_init(void);
StatusCode room_create(const char *owner, const char *name, int *room_id);

#endif
