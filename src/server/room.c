#include "room.h"

#include <string.h>

static AuctionRoom rooms[MAX_ROOMS];
static int next_room_id = 1;

void room_manager_init(void) {
    memset(rooms, 0, sizeof(rooms));
    next_room_id = 1;
}

StatusCode room_create(const char *owner, const char *name, int *room_id) {
    if (owner == NULL || owner[0] == '\0' || name == NULL || name[0] == '\0' ||
        room_id == NULL) {
        return ERR_BAD_REQUEST;
    }

    size_t name_len = strlen(name);
    if (name_len >= MAX_ROOM_NAME_LEN || strchr(name, FIELD_SEPARATOR_CHAR) != NULL ||
        strchr(name, '\r') != NULL || strchr(name, '\n') != NULL) {
        return ERR_BAD_REQUEST;
    }

    int free_slot = -1;
    for (int i = 0; i < MAX_ROOMS; ++i) {
        if (!rooms[i].active) {
            if (free_slot < 0) free_slot = i;
            continue;
        }
        if (strcmp(rooms[i].name, name) == 0) {
            return ERR_ROOM_ALREADY_EXISTS;
        }
    }

    if (free_slot < 0) {
        return ERR_ROOM_LIMIT;
    }

    AuctionRoom *room = &rooms[free_slot];
    room->id = next_room_id++;
    strncpy(room->name, name, sizeof(room->name) - 1);
    room->name[sizeof(room->name) - 1] = '\0';
    strncpy(room->owner, owner, sizeof(room->owner) - 1);
    room->owner[sizeof(room->owner) - 1] = '\0';
    room->active = true;
    *room_id = room->id;
    return STATUS_CREATED;
}
