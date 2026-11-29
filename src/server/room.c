#include "room.h"

#include <string.h>

static AuctionRoom rooms[MAX_ROOMS];
static int next_room_id;
static int next_item_id;

void room_init(void) {
    memset(rooms, 0, sizeof(rooms));
    next_room_id = 1;
    next_item_id = 1;
}

AuctionRoom *room_find(int room_id) {
    for (int i = 0; i < MAX_ROOMS; ++i)
        if (rooms[i].active && rooms[i].id == room_id) return &rooms[i];
    return NULL;
}

AuctionRoom *room_at(int index) {
    if (index < 0 || index >= MAX_ROOMS || !rooms[index].active) return NULL;
    return &rooms[index];
}

AuctionRoom *room_create(const char *name, const char *owner) {
    if (!name || !*name || strlen(name) >= MAX_ROOM_NAME_LEN ||
        !owner || !*owner || strlen(owner) >= MAX_USERNAME_LEN) return NULL;
    for (int i = 0; i < MAX_ROOMS; ++i) {
        if (!rooms[i].active) {
            AuctionRoom *r = &rooms[i];
            memset(r, 0, sizeof(*r));
            r->active = true;
            r->id = next_room_id++;
            strncpy(r->name, name, sizeof(r->name) - 1);
            strncpy(r->owner, owner, sizeof(r->owner) - 1);
            return r;
        }
    }
    return NULL;
}

int room_add_item(AuctionRoom *room, const char *name, long start_price,
                  long buy_now_price, const char *description) {
    if (!room || !name || !*name || strlen(name) >= MAX_ITEM_NAME_LEN ||
        !description || strlen(description) >= MAX_ITEM_DESC_LEN ||
        start_price <= 0 || buy_now_price < start_price ||
        room->item_count >= MAX_ITEMS_PER_ROOM)
        return -1;
    AuctionItem *item = &room->items[room->item_count++];
    memset(item, 0, sizeof(*item));
    item->id = next_item_id++;
    strncpy(item->name, name, sizeof(item->name) - 1);
    strncpy(item->description, description, sizeof(item->description) - 1);
    item->start_price = start_price;
    item->buy_now_price = buy_now_price;
    return item->id;
}

StatusCode room_delete_item(AuctionRoom *room, int item_id) {
    if (!room) return ERR_ROOM_NOT_FOUND;
    for (int i = 0; i < room->item_count; ++i) {
        if (room->items[i].id == item_id) {
            if (room->items[i].has_been_auctioned) return ERR_ITEM_ALREADY_ACTIVE;
            memmove(&room->items[i], &room->items[i + 1],
                    (size_t)(room->item_count - i - 1) * sizeof(room->items[0]));
            --room->item_count;
            return STATUS_SUCCESS;
        }
    }
    return ERR_ITEM_NOT_FOUND;
}
