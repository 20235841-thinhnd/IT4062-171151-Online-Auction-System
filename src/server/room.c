#include "room.h"

#include <limits.h>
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

AuctionItem *room_find_item(AuctionRoom *room, int item_id) {
    if (!room) return NULL;
    for (int i = 0; i < room->item_count; ++i)
        if (room->items[i].id == item_id) return &room->items[i];
    return NULL;
}

StatusCode room_start_auction(AuctionRoom *room, int item_id) {
    if (!room) return ERR_ROOM_NOT_FOUND;
    if (room->active_item_id != 0) return ERR_ITEM_ALREADY_ACTIVE;
    AuctionItem *item = room_find_item(room, item_id);
    if (!item) return ERR_ITEM_NOT_FOUND;
    if (item->has_been_auctioned || item->is_sold) return ERR_ITEM_ALREADY_ACTIVE;
    item->has_been_auctioned = true;
    item->is_active = true;
    item->current_price = item->start_price;
    item->highest_bidder[0] = '\0';
    room->active_item_id = item->id;
    return STATUS_SUCCESS;
}

StatusCode room_start_next_auction(AuctionRoom *room, AuctionItem **started_item) {
    if (started_item) *started_item = NULL;
    if (!room) return ERR_ROOM_NOT_FOUND;
    if (room->active_item_id != 0) return ERR_ITEM_ALREADY_ACTIVE;
    for (int i = 0; i < room->item_count; ++i) {
        AuctionItem *item = &room->items[i];
        if (!item->has_been_auctioned && !item->is_sold) {
            StatusCode status = room_start_auction(room, item->id);
            if (status == STATUS_SUCCESS && started_item) *started_item = item;
            return status;
        }
    }
    return ERR_NO_ACTIVE_ITEM;
}

StatusCode room_place_bid(AuctionRoom *room, AuctionItem *item,
                          const char *username, long amount) {
    if (!room || !item || room->active_item_id != item->id || !item->is_active)
        return ERR_NO_ACTIVE_ITEM;
    if (!username || !*username) return ERR_BAD_REQUEST;
    if (strcmp(room->owner, username) == 0) return ERR_OWNER_CANNOT_BID;
    if (item->highest_bidder[0] && strcmp(item->highest_bidder, username) == 0)
        return ERR_BID_SELF_LEADING;
    if (item->current_price > LONG_MAX - MIN_BID_INCREMENT ||
        amount < item->current_price + MIN_BID_INCREMENT || amount >= item->buy_now_price)
        return amount >= item->buy_now_price ? ERR_INVALID_PRICE : ERR_BID_TOO_LOW;
    item->current_price = amount;
    strncpy(item->highest_bidder, username, sizeof(item->highest_bidder) - 1);
    item->highest_bidder[sizeof(item->highest_bidder) - 1] = '\0';
    return STATUS_SUCCESS;
}

StatusCode room_buy_now(AuctionRoom *room, AuctionItem *item,
                        const char *username) {
    if (!room || !item || room->active_item_id != item->id || !item->is_active)
        return ERR_NO_ACTIVE_ITEM;
    if (!username || !*username) return ERR_BAD_REQUEST;
    if (strcmp(room->owner, username) == 0) return ERR_OWNER_CANNOT_BID;
    item->current_price = item->buy_now_price;
    strncpy(item->highest_bidder, username, sizeof(item->highest_bidder) - 1);
    item->highest_bidder[sizeof(item->highest_bidder) - 1] = '\0';
    item->is_active = false;
    item->is_sold = true;
    room->active_item_id = 0;
    return STATUS_SUCCESS;
}
