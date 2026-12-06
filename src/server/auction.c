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

    // Kiểm tra trùng room_id
    if (auction_get_room(room_id) != NULL) {
        return ERR_BAD_REQUEST;
    }

    int free_idx = -1;
    for (int i = 0; i < MAX_ROOMS; i++) {
        if (!g_rooms[i].is_used) {
            free_idx = i;
            break;
        }
    }

    if (free_idx == -1) {
        return ERR_INTERNAL_ERROR;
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

const char *auction_item_status_str(ItemStatus status) {
    switch (status) {
        case ITEM_PENDING:
            return "PENDING";
        case ITEM_ACTIVE:
            return "ACTIVE";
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

    // Chỉ chủ phòng mới có quyền đăng vật phẩm lên sàn
    if (strcmp(room->owner, session->username) != 0) {
        return ERR_FORBIDDEN;
    }

    // Kiểm tra tính hợp lệ của tên và mô tả vật phẩm
    if (!is_safe_protocol_text(name, MAX_ITEM_NAME_LEN, false) ||
        !is_safe_protocol_text(description, MAX_ITEM_DESC_LEN, true)) {
        return ERR_BAD_REQUEST;
    }

    // Kiểm tra quy tắc giá: giá khởi điểm > 0 và giá mua ngay > giá khởi điểm
    if (start_price <= 0 || buy_now_price <= start_price) {
        return ERR_INVALID_PRICE;
    }

    if (room->item_count >= MAX_ITEMS_PER_ROOM) {
        return ERR_INTERNAL_ERROR;
    }

    // Khởi tạo vật phẩm mới ở cuối hàng đợi với trạng thái ITEM_PENDING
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

    // Chỉ chủ phòng mới có quyền xóa vật phẩm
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

    // Chỉ cho phép xóa khi vật phẩm chưa lên sàn (ITEM_PENDING)
    if (room->items[target_idx].status != ITEM_PENDING) {
        return ERR_ITEM_ALREADY_ACTIVE;
    }

    // Dồn các vật phẩm phía sau lên để giữ nguyên thứ tự hàng đợi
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