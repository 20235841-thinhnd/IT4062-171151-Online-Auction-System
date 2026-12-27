#include "auction.h"
#include <stdio.h>
#include <string.h>

static AuctionRoom g_rooms[MAX_ROOMS];

void auction_init(void) {
    memset(g_rooms, 0, sizeof(g_rooms));
    for (int i = 0; i < MAX_ROOMS; i++) {
        g_rooms[i].room_id = -1;
        g_rooms[i].is_used = false;
        g_rooms[i].item_count = 0;
        g_rooms[i].next_item_id = 1;
    }
}

StatusCode auction_register_room(int room_id, const char *room_name, const char *owner) {
    if (room_id <= 0 || room_name == NULL || room_name[0] == '\0' ||
        owner == NULL || owner[0] == '\0') {
        return ERR_BAD_REQUEST;
    }

    if (strlen(room_name) >= MAX_ROOM_NAME_LEN || strpbrk(room_name, ":;|\r\n") || auction_get_room(room_id) != NULL) {
        return ERR_BAD_REQUEST;
    }

    int free_idx = -1;
    for (int i = 0; i < MAX_ROOMS; i++) {
        if (!g_rooms[i].is_used) {
            free_idx = i;
            break;
        }
        if (strcmp(g_rooms[i].name, room_name) == 0) return ERR_ROOM_ALREADY_EXISTS;
    }

    if (free_idx == -1) {
        return ERR_ROOM_LIMIT;
    }

    AuctionRoom *room = &g_rooms[free_idx];
    memset(room, 0, sizeof(AuctionRoom));
    room->room_id = room_id;
    room->is_used = true;
    strncpy(room->name, room_name, sizeof(room->name) - 1);
    room->name[sizeof(room->name) - 1] = '\0';
    strncpy(room->owner, owner, sizeof(room->owner) - 1);
    room->owner[sizeof(room->owner) - 1] = '\0';
    room->item_count = 0;
    room->next_item_id = 1;

    return STATUS_CREATED;
}

AuctionRoom *auction_get_room(int room_id) {
    if (room_id <= 0) {
        return NULL;
    }

    for (int i = 0; i < MAX_ROOMS; i++) {
        if (g_rooms[i].is_used && g_rooms[i].room_id == room_id) {
            return &g_rooms[i];
        }
    }
    return NULL;
}

AuctionItem *auction_get_active_item(AuctionRoom *room) {
    if (room == NULL) {
        return NULL;
    }

    for (int i = 0; i < room->item_count; i++) {
        if (room->items[i].status == ITEM_ACTIVE) {
            return &room->items[i];
        }
    }
    return NULL;
}

const char *auction_item_status_str(ItemStatus status) {
    switch (status) {
        case ITEM_PENDING:
            return "PENDING";
        case ITEM_ACTIVE:
            return "ACTIVE";
        case ITEM_UNSOLD:
            return "UNSOLD";
        case ITEM_SOLD:
            return "SOLD";
        default:
            return "UNKNOWN";
    }
}

/**
 * Kiểm tra chuỗi văn bản đầu vào không chứa ký tự phá vỡ cấu trúc giao thức ('|', ';', '\r', '\n')
 */
static bool is_safe_protocol_text(const char *str, size_t max_len, bool allow_empty) {
    if (str == NULL) {
        return allow_empty;
    }

    size_t len = strlen(str);
    if (!allow_empty && len == 0) {
        return false;
    }
    if (len >= max_len) {
        return false;
    }

    for (size_t i = 0; i < len; i++) {
        char c = str[i];
        if (c == FIELD_SEPARATOR_CHAR || c == ';' || c == '\r' || c == '\n') {
            return false;
        }
    }
    return true;
}

/**
 * Đưa vật phẩm ITEM_PENDING đầu tiên trong hàng đợi của phòng lên sàn (ITEM_ACTIVE)
 * và khởi tạo bộ đếm thời gian đấu giá cho vật phẩm đó.
 */
static AuctionItem *promote_next_pending_item(AuctionRoom *room, time_t now) {
    if (room == NULL) {
        return NULL;
    }

    for (int i = 0; i < room->item_count; i++) {
        if (room->items[i].status == ITEM_PENDING) {
            AuctionItem *next = &room->items[i];
            next->status = ITEM_ACTIVE;
            next->last_bid_time = now;
            next->warning_count = 0;
            next->last_warning_time = 0;
            return next;
        }
    }
    return NULL;
}

StatusCode auction_add_item(const ClientSession *session,
                            int room_id,
                            const char *name,
                            long start_price,
                            long buy_now_price,
                            const char *description,
                            int *out_item_id) {
    if (session == NULL || !session->is_authenticated) {
        return ERR_UNAUTHORIZED;
    }

    AuctionRoom *room = auction_get_room(room_id);
    if (room == NULL) {
        return ERR_ROOM_NOT_FOUND;
    }

    if (session->current_room_id != room_id) {
        return ERR_NOT_IN_ROOM;
    }

    if (strcmp(room->owner, session->username) != 0) {
        return ERR_FORBIDDEN;
    }

    if (!is_safe_protocol_text(name, MAX_ITEM_NAME_LEN, false) || strchr(name, ':') ||
        !is_safe_protocol_text(description, MAX_ITEM_DESC_LEN, true)) {
        return ERR_BAD_REQUEST;
    }

    if (start_price <= 0 || buy_now_price <= start_price) {
        return ERR_INVALID_PRICE;
    }

    if (room->item_count >= MAX_ITEMS_PER_ROOM) {
        return ERR_INTERNAL_ERROR;
    }

    AuctionItem *item = &room->items[room->item_count];
    memset(item, 0, sizeof(AuctionItem));

    item->item_id = room->next_item_id++;
    strncpy(item->name, name, sizeof(item->name) - 1);
    item->name[sizeof(item->name) - 1] = '\0';

    if (description != NULL) {
        strncpy(item->description, description, sizeof(item->description) - 1);
        item->description[sizeof(item->description) - 1] = '\0';
    } else {
        item->description[0] = '\0';
    }

    item->start_price = start_price;
    item->buy_now_price = buy_now_price;
    item->current_price = start_price;
    item->highest_bidder[0] = '\0';
    item->status = ITEM_PENDING;
    item->last_bid_time = 0;
    item->warning_count = 0;
    item->last_warning_time = 0;

    room->item_count++;

    if (out_item_id != NULL) {
        *out_item_id = item->item_id;
    }

    return STATUS_CREATED;
}

StatusCode auction_del_item(const ClientSession *session, int room_id, int item_id) {
    if (session == NULL || !session->is_authenticated) {
        return ERR_UNAUTHORIZED;
    }

    AuctionRoom *room = auction_get_room(room_id);
    if (room == NULL) {
        return ERR_ROOM_NOT_FOUND;
    }

    if (session->current_room_id != room_id) {
        return ERR_NOT_IN_ROOM;
    }

    if (strcmp(room->owner, session->username) != 0) {
        return ERR_FORBIDDEN;
    }

    int target_idx = -1;
    for (int i = 0; i < room->item_count; i++) {
        if (room->items[i].item_id == item_id) {
            target_idx = i;
            break;
        }
    }

    if (target_idx == -1) {
        return ERR_ITEM_NOT_FOUND;
    }

    if (room->items[target_idx].status != ITEM_PENDING) {
        return ERR_ITEM_ALREADY_ACTIVE;
    }

    int remaining = room->item_count - target_idx - 1;
    if (remaining > 0) {
        memmove(&room->items[target_idx],
                &room->items[target_idx + 1],
                (size_t)remaining * sizeof(AuctionItem));
    }
    room->item_count--;
    memset(&room->items[room->item_count], 0, sizeof(AuctionItem));

    return STATUS_SUCCESS;
}

StatusCode auction_get_item(const ClientSession *session, int room_id, int item_id,
                            AuctionItem *out) {
    if (!session || !session->is_authenticated) return ERR_UNAUTHORIZED;
    if (!out) return ERR_BAD_REQUEST;
    const AuctionRoom *room = auction_get_room(room_id);
    if (!room) return ERR_ROOM_NOT_FOUND;
    if (session->current_room_id != room_id) return ERR_NOT_IN_ROOM;
    for (int i = 0; i < room->item_count; ++i) {
        if (room->items[i].item_id == item_id) {
            *out = room->items[i];
            return STATUS_SUCCESS;
        }
    }
    return ERR_ITEM_NOT_FOUND;
}

StatusCode auction_list_items(const ClientSession *session,
                              int room_id,
                              char *out_buf,
                              size_t buf_size) {
    if (session == NULL || !session->is_authenticated) {
        return ERR_UNAUTHORIZED;
    }

    if (out_buf == NULL || buf_size == 0) {
        return ERR_BAD_REQUEST;
    }

    AuctionRoom *room = auction_get_room(room_id);
    if (room == NULL) {
        return ERR_ROOM_NOT_FOUND;
    }

    if (session->current_room_id != room_id) {
        return ERR_NOT_IN_ROOM;
    }

    if (room->item_count == 0) {
        snprintf(out_buf, buf_size, "EMPTY");
        return STATUS_SUCCESS;
    }

    size_t offset = 0;
    out_buf[0] = '\0';

    for (int i = 0; i < room->item_count; i++) {
        const AuctionItem *it = &room->items[i];
        const char *leader = (it->highest_bidder[0] != '\0') ? it->highest_bidder : "NONE";

        int written = snprintf(out_buf + offset,
                               buf_size - offset,
                               "%s%d:%s:%ld:%ld:%ld:%s:%s",
                               (i > 0) ? ";" : "",
                               it->item_id,
                               it->name,
                               it->start_price,
                               it->current_price,
                               it->buy_now_price,
                               auction_item_status_str(it->status),
                               leader);

        if (written < 0 || (size_t)written >= buf_size - offset) {
            return ERR_INTERNAL_ERROR;
        }
        offset += (size_t)written;
    }

    return STATUS_SUCCESS;
}

StatusCode auction_start(const ClientSession *session,
                         int room_id,
                         AuctionItem *out_started_item) {
    if (session == NULL || !session->is_authenticated) {
        return ERR_UNAUTHORIZED;
    }

    AuctionRoom *room = auction_get_room(room_id);
    if (room == NULL) {
        return ERR_ROOM_NOT_FOUND;
    }

    if (session->current_room_id != room_id) {
        return ERR_NOT_IN_ROOM;
    }

    if (strcmp(room->owner, session->username) != 0) {
        return ERR_FORBIDDEN;
    }

    if (auction_get_active_item(room) != NULL) {
        return ERR_ITEM_ALREADY_ACTIVE;
    }

    AuctionItem *started = promote_next_pending_item(room, time(NULL));
    if (started == NULL) {
        return ERR_NO_ACTIVE_ITEM;
    }

    if (out_started_item != NULL) {
        *out_started_item = *started;
    }

    return STATUS_SUCCESS;
}

StatusCode auction_bid(const ClientSession *session,
                       int room_id,
                       int item_id,
                       long amount,
                       AuctionItem *out_updated_item) {
    if (session == NULL || !session->is_authenticated) {
        return ERR_UNAUTHORIZED;
    }

    AuctionRoom *room = auction_get_room(room_id);
    if (room == NULL) {
        return ERR_ROOM_NOT_FOUND;
    }

    if (session->current_room_id != room_id) {
        return ERR_NOT_IN_ROOM;
    }

    if (strcmp(room->owner, session->username) == 0) {
        return ERR_OWNER_CANNOT_BID;
    }

    AuctionItem *active = auction_get_active_item(room);
    if (active == NULL) {
        return ERR_NO_ACTIVE_ITEM;
    }

    if (active->item_id != item_id) {
        return ERR_ITEM_NOT_FOUND;
    }

    if (active->highest_bidder[0] != '\0' &&
        strcmp(active->highest_bidder, session->username) == 0) {
        return ERR_BID_SELF_LEADING;
    }

    if (amount <= active->current_price || amount - active->current_price < MIN_BID_INCREMENT) {
        return ERR_BID_TOO_LOW;
    }

    if (amount >= active->buy_now_price) return ERR_INVALID_PRICE;

    // Cập nhật giá mới, người dẫn đầu và reset đồng hồ đếm ngược
    active->current_price = amount;
    strncpy(active->highest_bidder, session->username, sizeof(active->highest_bidder) - 1);
    active->highest_bidder[sizeof(active->highest_bidder) - 1] = '\0';
    active->last_bid_time = time(NULL);
    active->warning_count = 0;
    active->last_warning_time = 0;

    if (out_updated_item != NULL) {
        *out_updated_item = *active;
    }

    return STATUS_SUCCESS;
}

StatusCode auction_buy_now(const ClientSession *session,
                           int room_id,
                           int item_id,
                           AuctionItem *out_sold_item,
                           AuctionItem *out_next_item,
                           bool *out_has_next) {
    if (session == NULL || !session->is_authenticated) {
        return ERR_UNAUTHORIZED;
    }

    AuctionRoom *room = auction_get_room(room_id);
    if (room == NULL) {
        return ERR_ROOM_NOT_FOUND;
    }

    if (session->current_room_id != room_id) {
        return ERR_NOT_IN_ROOM;
    }

    if (strcmp(room->owner, session->username) == 0) {
        return ERR_OWNER_CANNOT_BID;
    }

    AuctionItem *active = auction_get_active_item(room);
    if (active == NULL) {
        return ERR_NO_ACTIVE_ITEM;
    }

    if (active->item_id != item_id) {
        return ERR_ITEM_NOT_FOUND;
    }

    // Chốt đơn ngay lập tức theo giá buy_now_price
    active->current_price = active->buy_now_price;
    strncpy(active->highest_bidder, session->username, sizeof(active->highest_bidder) - 1);
    active->highest_bidder[sizeof(active->highest_bidder) - 1] = '\0';
    active->status = ITEM_SOLD;
    active->warning_count = 0;
    active->last_warning_time = 0;

    if (out_sold_item != NULL) {
        *out_sold_item = *active;
    }

    // Tự động đẩy vật phẩm PENDING kế tiếp lên sàn
    AuctionItem *next = promote_next_pending_item(room, time(NULL));
    if (out_has_next != NULL) {
        *out_has_next = (next != NULL);
    }
    if (out_next_item != NULL && next != NULL) {
        *out_next_item = *next;
    }

    return STATUS_SUCCESS;
}

int auction_check_timers_at(time_t now,
                            bool fast_timer,
                            AuctionTimerEvent out_events[],
                            int max_events) {
    if (out_events == NULL || max_events <= 0) {
        return 0;
    }

    const time_t bid_timeout = fast_timer ? FAST_BID_TIMEOUT_SEC : DEFAULT_BID_TIMEOUT_SEC;
    const time_t warn_interval = fast_timer ? FAST_WARN_INTERVAL : DEFAULT_WARN_INTERVAL;
    int event_count = 0;

    for (int i = 0; i < MAX_ROOMS; i++) {
        if (!g_rooms[i].is_used) {
            continue;
        }

        AuctionItem *active = auction_get_active_item(&g_rooms[i]);
        if (active == NULL) {
            continue;
        }

        if (event_count >= max_events) {
            break;
        }

        if (active->warning_count == 0) {
            // Chưa có cảnh báo nào -> Kiểm tra hết thời gian chờ 180s (hoặc 10s fast-timer)
            if ((now - active->last_bid_time) >= bid_timeout) {
                active->warning_count = 1;
                active->last_warning_time = now;

                AuctionTimerEvent *ev = &out_events[event_count++];
                memset(ev, 0, sizeof(AuctionTimerEvent));
                ev->type = TIMER_EVENT_COUNTDOWN;
                ev->room_id = g_rooms[i].room_id;
                ev->warning_attempt = 1;
                ev->item = *active;
                ev->has_next_item = false;
            }
        } else if (active->warning_count < MAX_WARNING_COUNT) {
            // Đang ở cảnh báo lần 1 hoặc 2 -> Phát tiếp lần 2 hoặc 3 sau mỗi warn_interval (15s hoặc 3s)
            if ((now - active->last_warning_time) >= warn_interval) {
                active->warning_count++;
                active->last_warning_time = now;

                AuctionTimerEvent *ev = &out_events[event_count++];
                memset(ev, 0, sizeof(AuctionTimerEvent));
                ev->type = TIMER_EVENT_COUNTDOWN;
                ev->room_id = g_rooms[i].room_id;
                ev->warning_attempt = active->warning_count;
                ev->item = *active;
                ev->has_next_item = false;
            }
        } else {
            // Đã phát đủ 3 lần cảnh báo -> Sau thêm 1 khoảng warn_interval thì tự động chốt đơn
            if ((now - active->last_warning_time) >= warn_interval) {
                bool sold = active->highest_bidder[0] != '\0';
                active->status = sold ? ITEM_SOLD : ITEM_UNSOLD;

                AuctionTimerEvent *ev = &out_events[event_count++];
                memset(ev, 0, sizeof(AuctionTimerEvent));
                ev->type = sold ? TIMER_EVENT_ITEM_SOLD : TIMER_EVENT_ITEM_UNSOLD;
                ev->room_id = g_rooms[i].room_id;
                ev->warning_attempt = active->warning_count;
                ev->item = *active;

                // Tự động chuyển sang vật phẩm PENDING kế tiếp trong hàng đợi
                AuctionItem *next = promote_next_pending_item(&g_rooms[i], now);
                if (next != NULL) {
                    ev->has_next_item = true;
                    ev->next_item = *next;
                } else {
                    ev->has_next_item = false;
                }
            }
        }
    }

    return event_count;
}

int auction_check_timers(bool fast_timer,
                         AuctionTimerEvent out_events[],
                         int max_events) {
    return auction_check_timers_at(time(NULL), fast_timer, out_events, max_events);
}