#include "room.h"

#include <stdio.h>
#include <string.h>

static RoomEntry rooms[ROOM_MAX_ROOMS];
static int next_room_id = 1;

void room_manager_init(void) {
    memset(rooms, 0, sizeof(rooms));
    next_room_id = 1;
}

StatusCode room_create(const char *owner, const char *name, int *room_id) {
    if (owner == NULL || owner[0] == '\0' || name == NULL || name[0] == '\0' || room_id == NULL)
        return ERR_BAD_REQUEST;
    size_t len = strlen(name);
    if (len >= MAX_ROOM_NAME_LEN || strchr(name, FIELD_SEPARATOR_CHAR) || strpbrk(name, ":;") ||
        strchr(name, '\r') || strchr(name, '\n')) return ERR_BAD_REQUEST;

    int free_slot = -1;
    for (int i = 0; i < ROOM_MAX_ROOMS; ++i) {
        if (!rooms[i].active) {
            if (free_slot < 0) free_slot = i;
        } else if (strcmp(rooms[i].name, name) == 0) {
            return ERR_ROOM_ALREADY_EXISTS;
        }
    }
    if (free_slot < 0) return ERR_ROOM_LIMIT;

    RoomEntry *room = &rooms[free_slot];
    memset(room, 0, sizeof(*room));
    room->id = next_room_id++;
    snprintf(room->name, sizeof(room->name), "%s", name);
    snprintf(room->owner, sizeof(room->owner), "%s", owner);
    room->active = true;
    *room_id = room->id;
    return STATUS_CREATED;
}

const RoomEntry *room_get(int room_id) {
    if (room_id <= 0) return NULL;
    for (int i = 0; i < ROOM_MAX_ROOMS; ++i)
        if (rooms[i].active && rooms[i].id == room_id) return &rooms[i];
    return NULL;
}

StatusCode room_join(ClientSession *session, int room_id) {
    if (session == NULL || !session->is_authenticated || session->username[0] == '\0')
        return ERR_UNAUTHORIZED;
    RoomEntry *room = NULL;
    for (int i = 0; i < ROOM_MAX_ROOMS; ++i)
        if (rooms[i].active && rooms[i].id == room_id) room = &rooms[i];
    if (room == NULL) return ERR_ROOM_NOT_FOUND;
    if (session->current_room_id > 0) return ERR_ALREADY_IN_ROOM;
    for (size_t i = 0; i < room->member_count; ++i)
        if (strcmp(room->members[i], session->username) == 0) return ERR_ALREADY_IN_ROOM;
    if (room->member_count >= MAX_CLIENTS) return ERR_INTERNAL_ERROR;
    snprintf(room->members[room->member_count], MAX_USERNAME_LEN, "%s", session->username);
    room->member_count++;
    session->current_room_id = room_id;
    return STATUS_SUCCESS;
}

StatusCode room_leave(ClientSession *session) {
    if (session == NULL || !session->is_authenticated) return ERR_UNAUTHORIZED;
    if (session->current_room_id <= 0) return ERR_NOT_IN_ROOM;
    RoomEntry *room = NULL;
    for (int i = 0; i < ROOM_MAX_ROOMS; ++i)
        if (rooms[i].active && rooms[i].id == session->current_room_id) room = &rooms[i];
    if (room != NULL) {
        for (size_t i = 0; i < room->member_count; ++i) {
            if (strcmp(room->members[i], session->username) == 0) {
                for (size_t j = i + 1; j < room->member_count; ++j)
                    memcpy(room->members[j - 1], room->members[j], MAX_USERNAME_LEN);
                room->member_count--;
                break;
            }
        }
    }
    session->current_room_id = -1;
    return STATUS_SUCCESS;
}

size_t room_member_count(int room_id) {
    const RoomEntry *room = room_get(room_id);
    return room == NULL ? 0 : room->member_count;
}
