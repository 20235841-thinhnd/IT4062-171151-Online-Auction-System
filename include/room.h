#ifndef ROOM_H
#define ROOM_H

#include "protocol.h"

#define ROOM_MAX_ROOMS 32

typedef struct {
    int id;
    char name[MAX_ROOM_NAME_LEN];
    char owner[MAX_USERNAME_LEN];
    char members[MAX_CLIENTS][MAX_USERNAME_LEN];
    size_t member_count;
    bool active;
} RoomEntry;

void room_manager_init(void);
StatusCode room_create(const char *owner, const char *name, int *room_id);
const RoomEntry *room_get(int room_id);
StatusCode room_join(ClientSession *session, int room_id);
StatusCode room_leave(ClientSession *session);
size_t room_member_count(int room_id);

#endif
