#ifndef ROOM_H
#define ROOM_H

#include "protocol.h"

#define MAX_ROOMS 100
#define MAX_ITEMS_PER_ROOM 100

typedef struct {
    int id;
    char name[MAX_ITEM_NAME_LEN];
    char description[MAX_ITEM_DESC_LEN];
    long start_price;
    long buy_now_price;
    long current_price;
    char highest_bidder[MAX_USERNAME_LEN];
    bool has_been_auctioned;
    bool is_active;
    bool is_sold;
} AuctionItem;

typedef struct {
    int id;
    char name[MAX_ROOM_NAME_LEN];
    char owner[MAX_USERNAME_LEN];
    bool active;
    AuctionItem items[MAX_ITEMS_PER_ROOM];
    int item_count;
    int active_item_id;
} AuctionRoom;

void room_init(void);
AuctionRoom *room_find(int room_id);
AuctionRoom *room_at(int index);
AuctionRoom *room_create(const char *name, const char *owner);
int room_add_item(AuctionRoom *room, const char *name, long start_price,
                  long buy_now_price, const char *description);
StatusCode room_delete_item(AuctionRoom *room, int item_id);
AuctionItem *room_find_item(AuctionRoom *room, int item_id);
StatusCode room_start_auction(AuctionRoom *room, int item_id);
StatusCode room_start_next_auction(AuctionRoom *room, AuctionItem **started_item);
StatusCode room_place_bid(AuctionRoom *room, AuctionItem *item,
                          const char *username, long amount);
StatusCode room_buy_now(AuctionRoom *room, AuctionItem *item,
                        const char *username);

#endif
