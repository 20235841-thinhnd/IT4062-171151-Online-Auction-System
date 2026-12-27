#include "unity.h"
#include "auction.h"
#include <string.h>
#include <time.h>

static ClientSession owner;
static ClientSession bidder1;
static ClientSession bidder2;
static ClientSession outsider;
static ClientSession guest;

static void init_session(ClientSession *s, int fd, const char *username, int room_id, bool auth) {
    memset(s, 0, sizeof(ClientSession));
    s->socket_fd = fd;
    s->is_authenticated = auth;
    s->current_room_id = room_id;
    if (username != NULL) {
        strncpy(s->username, username, sizeof(s->username) - 1);
        s->username[sizeof(s->username) - 1] = '\0';
    }
}

void setUp(void) {
    auction_init();
    TEST_ASSERT_EQUAL(STATUS_CREATED, auction_register_room(1, "Phong_VIP", "owner1"));

    init_session(&owner,    10, "owner1",   1,  true);
    init_session(&bidder1,  11, "bidder1",  1,  true);
    init_session(&bidder2,  12, "bidder2",  1,  true);
    init_session(&outsider, 13, "outsider", -1, true);
    init_session(&guest,    14, "",         -1, false);
}

void tearDown(void) {
    auction_init();
}

/* 1. Kiểm tra đăng ký phòng và các hàm tra cứu cơ bản */
void test_room_registration_and_lookup_helpers(void) {
    // Đăng ký phòng hợp lệ và kiểm tra trùng ID / tham số không hợp lệ
    TEST_ASSERT_EQUAL(STATUS_CREATED, auction_register_room(2, "Phong_2", "owner2"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_register_room(1, "Trung_ID", "owner1"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_register_room(0, "Invalid_ID", "owner1"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_register_room(3, NULL, "owner1"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_register_room(3, "", "owner1"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_register_room(3, "Room3", NULL));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_register_room(3, "Room3", ""));

    // Tra cứu phòng và trạng thái chuỗi
    TEST_ASSERT_NOT_NULL(auction_get_room(1));
    TEST_ASSERT_NULL(auction_get_room(-5));
    TEST_ASSERT_NULL(auction_get_room(999));
    TEST_ASSERT_NULL(auction_get_active_item(NULL));

    TEST_ASSERT_EQUAL_STRING("PENDING", auction_item_status_str(ITEM_PENDING));
    TEST_ASSERT_EQUAL_STRING("ACTIVE",  auction_item_status_str(ITEM_ACTIVE));
    TEST_ASSERT_EQUAL_STRING("SOLD",    auction_item_status_str(ITEM_SOLD));
    TEST_ASSERT_EQUAL_STRING("UNKNOWN", auction_item_status_str((ItemStatus)99));
}

/* 2. Kiểm tra ADD_ITEM thành công và phân quyền chủ phòng */
void test_add_item_success_and_authorization(void) {
    int id1 = 0, id2 = 0;

    // Chủ phòng đăng 2 vật phẩm hợp lệ (có mô tả và mô tả NULL)
    TEST_ASSERT_EQUAL(STATUS_CREATED,
                      auction_add_item(&owner, 1, "Laptop_M4", 20000000, 35000000, "Ban_16GB", &id1));
    TEST_ASSERT_EQUAL(1, id1);

    TEST_ASSERT_EQUAL(STATUS_CREATED,
                      auction_add_item(&owner, 1, "Ban_Phim_Co", 1000000, 2500000, NULL, &id2));
    TEST_ASSERT_EQUAL(2, id2);

    // Các trường hợp từ chối quyền truy cập
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED,
                      auction_add_item(NULL, 1, "Item", 10000, 20000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED,
                      auction_add_item(&guest, 1, "Item", 10000, 20000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_ROOM_NOT_FOUND,
                      auction_add_item(&owner, 99, "Item", 10000, 20000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_NOT_IN_ROOM,
                      auction_add_item(&outsider, 1, "Item", 10000, 20000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_FORBIDDEN,
                      auction_add_item(&bidder1, 1, "Item", 10000, 20000, "", NULL));
}

/* 3. Kiểm tra validate dữ liệu đầu vào của ADD_ITEM (giá và ký tự cấm) */
void test_add_item_validation_rules(void) {
    // Giá khởi điểm <= 0 hoặc giá mua ngay <= giá khởi điểm -> ERR_INVALID_PRICE
    TEST_ASSERT_EQUAL(ERR_INVALID_PRICE,
                      auction_add_item(&owner, 1, "ItemA", 0, 50000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_INVALID_PRICE,
                      auction_add_item(&owner, 1, "ItemA", -10000, 50000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_INVALID_PRICE,
                      auction_add_item(&owner, 1, "ItemA", 50000, 50000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_INVALID_PRICE,
                      auction_add_item(&owner, 1, "ItemA", 50000, 40000, "", NULL));

    // Tên rỗng, NULL, quá dài hoặc chứa ký tự phân tách '|', ';', '\n' -> ERR_BAD_REQUEST
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST,
                      auction_add_item(&owner, 1, NULL, 10000, 20000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST,
                      auction_add_item(&owner, 1, "", 10000, 20000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST,
                      auction_add_item(&owner, 1, "Item|Hack", 10000, 20000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST,
                      auction_add_item(&owner, 1, "Item;Hack", 10000, 20000, "", NULL));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST,
                      auction_add_item(&owner, 1, "ValidName", 10000, 20000, "Bad\nDesc", NULL));

    char too_long_name[MAX_ITEM_NAME_LEN + 4];
    memset(too_long_name, 'X', sizeof(too_long_name) - 1);
    too_long_name[sizeof(too_long_name) - 1] = '\0';
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST,
                      auction_add_item(&owner, 1, too_long_name, 10000, 20000, "", NULL));
}

/* 4. Kiểm tra DEL_ITEM: xóa hợp lệ khi PENDING và chặn xóa khi đang đấu giá/đã bán */
void test_del_item_pending_vs_active_and_sold(void) {
    int id1 = 0, id2 = 0, id3 = 0;
    auction_add_item(&owner, 1, "Item1", 100000, 300000, "", &id1);
    auction_add_item(&owner, 1, "Item2", 200000, 500000, "", &id2);
    auction_add_item(&owner, 1, "Item3", 300000, 700000, "", &id3);

    // Kiểm tra phân quyền và lỗi không tìm thấy
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, auction_del_item(&guest, 1, id2));
    TEST_ASSERT_EQUAL(ERR_ROOM_NOT_FOUND, auction_del_item(&owner, 99, id2));
    TEST_ASSERT_EQUAL(ERR_NOT_IN_ROOM, auction_del_item(&outsider, 1, id2));
    TEST_ASSERT_EQUAL(ERR_FORBIDDEN, auction_del_item(&bidder1, 1, id2));
    TEST_ASSERT_EQUAL(ERR_ITEM_NOT_FOUND, auction_del_item(&owner, 1, 999));

    // Xóa Item2 (ở giữa hàng đợi, trạng thái PENDING) -> Thành công và dồn mảng
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_del_item(&owner, 1, id2));
    TEST_ASSERT_EQUAL(2, auction_get_room(1)->item_count);

    // Bắt đầu đấu giá Item1 -> Item1 chuyển sang ITEM_ACTIVE -> Không được xóa nữa
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_start(&owner, 1, NULL));
    TEST_ASSERT_EQUAL(ERR_ITEM_ALREADY_ACTIVE, auction_del_item(&owner, 1, id1));

    // Xóa Item3 (ở cuối hàng đợi, vẫn đang PENDING) -> Thành công
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_del_item(&owner, 1, id3));
    TEST_ASSERT_EQUAL(1, auction_get_room(1)->item_count);
}

/* 5. Kiểm tra LIST_ITEMS khi phòng trống, có vật phẩm và tràn buffer đầu ra */
void test_list_items_formatting_and_errors(void) {
    char buf[512];

    // Kiểm tra lỗi đầu vào
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, auction_list_items(&guest, 1, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_list_items(&owner, 1, NULL, sizeof(buf)));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_list_items(&owner, 1, buf, 0));
    TEST_ASSERT_EQUAL(ERR_ROOM_NOT_FOUND, auction_list_items(&owner, 99, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(ERR_NOT_IN_ROOM, auction_list_items(&outsider, 1, buf, sizeof(buf)));

    // Phòng chưa có vật phẩm -> "EMPTY"
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_list_items(&bidder1, 1, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("EMPTY", buf);

    // Thêm 2 vật phẩm và bắt đầu phiên + tố giá để kiểm tra định dạng đầy đủ
    auction_add_item(&owner, 1, "DongHo", 500000, 1500000, "", NULL);
    auction_add_item(&owner, 1, "TaiNghe", 200000, 600000, "", NULL);
    auction_start(&owner, 1, NULL);
    auction_bid(&bidder1, 1, 1, 520000, NULL);

    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_list_items(&bidder2, 1, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("1:DongHo:500000:520000:1500000:ACTIVE:bidder1;2:TaiNghe:200000:200000:600000:PENDING:NONE", buf);

    // Buffer quá nhỏ -> ERR_INTERNAL_ERROR
    char tiny_buf[10];
    TEST_ASSERT_EQUAL(ERR_INTERNAL_ERROR, auction_list_items(&bidder2, 1, tiny_buf, sizeof(tiny_buf)));
}

/* 6. Kiểm tra START_AUCTION và các ràng buộc trạng thái */
void test_start_auction_lifecycle(void) {
    AuctionItem started;

    // Lỗi phân quyền và hàng đợi rỗng
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, auction_start(&guest, 1, &started));
    TEST_ASSERT_EQUAL(ERR_ROOM_NOT_FOUND, auction_start(&owner, 99, &started));
    TEST_ASSERT_EQUAL(ERR_NOT_IN_ROOM, auction_start(&outsider, 1, &started));
    TEST_ASSERT_EQUAL(ERR_FORBIDDEN, auction_start(&bidder1, 1, &started));
    TEST_ASSERT_EQUAL(ERR_NO_ACTIVE_ITEM, auction_start(&owner, 1, &started));

    // Đăng 2 vật phẩm -> Start lần 1 đưa vật phẩm 1 lên sàn
    auction_add_item(&owner, 1, "TranhSonDau", 1000000, 5000000, "Tranh_Co", &started.item_id);
    auction_add_item(&owner, 1, "BinhGom", 500000, 2000000, "Gom_Chu_Dau", NULL);

    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_start(&owner, 1, &started));
    TEST_ASSERT_EQUAL(1, started.item_id);
    TEST_ASSERT_EQUAL(ITEM_ACTIVE, started.status);

    // Đang có vật phẩm ACTIVE -> Gọi START_AUCTION lần nữa bị chặn
    TEST_ASSERT_EQUAL(ERR_ITEM_ALREADY_ACTIVE, auction_start(&owner, 1, &started));
}

/* 7. Kiểm tra BID: bước giá tối thiểu +10.000đ, chặn chủ phòng và người dẫn đầu tự tố */
void test_bid_rules_and_min_increment(void) {
    AuctionItem updated;

    // Chưa có vật phẩm đang đấu giá
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, auction_bid(&guest, 1, 1, 100000, &updated));
    TEST_ASSERT_EQUAL(ERR_ROOM_NOT_FOUND, auction_bid(&bidder1, 99, 1, 100000, &updated));
    TEST_ASSERT_EQUAL(ERR_NOT_IN_ROOM, auction_bid(&outsider, 1, 1, 100000, &updated));
    TEST_ASSERT_EQUAL(ERR_OWNER_CANNOT_BID, auction_bid(&owner, 1, 1, 100000, &updated));
    TEST_ASSERT_EQUAL(ERR_NO_ACTIVE_ITEM, auction_bid(&bidder1, 1, 1, 100000, &updated));

    // Đăng và kích hoạt vật phẩm giá khởi điểm 100.000đ
    auction_add_item(&owner, 1, "MayAnh", 100000, 500000, "", NULL);
    auction_start(&owner, 1, NULL);

    // Sai item_id
    TEST_ASSERT_EQUAL(ERR_ITEM_NOT_FOUND, auction_bid(&bidder1, 1, 99, 120000, &updated));

    // Tố thấp hơn current_price + 10.000đ -> ERR_BID_TOO_LOW
    TEST_ASSERT_EQUAL(ERR_BID_TOO_LOW, auction_bid(&bidder1, 1, 1, 100000, &updated));
    TEST_ASSERT_EQUAL(ERR_BID_TOO_LOW, auction_bid(&bidder1, 1, 1, 109999, &updated));

    TEST_ASSERT_EQUAL(ERR_INVALID_PRICE, auction_bid(&bidder1, 1, 1, 500000, &updated));

    // Tố đúng bằng current_price + 10.000đ (110.000đ) -> Thành công
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_bid(&bidder1, 1, 1, 110000, &updated));
    TEST_ASSERT_EQUAL(110000, updated.current_price);
    TEST_ASSERT_EQUAL_STRING("bidder1", updated.highest_bidder);

    // bidder1 đang dẫn đầu mà cố tình tự nâng giá -> ERR_BID_SELF_LEADING
    TEST_ASSERT_EQUAL(ERR_BID_SELF_LEADING, auction_bid(&bidder1, 1, 1, 130000, &updated));

    // bidder2 vào trả giá 125.000đ -> Thành công và đổi người dẫn đầu
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_bid(&bidder2, 1, 1, 125000, &updated));
    TEST_ASSERT_EQUAL(125000, updated.current_price);
    TEST_ASSERT_EQUAL_STRING("bidder2", updated.highest_bidder);
}

/* 8. Kiểm tra BUY_NOW: chốt đơn ngay và tự động chuyển vật phẩm tiếp theo lên sàn */
void test_buy_now_and_auto_advance_next_item(void) {
    AuctionItem sold, next;
    bool has_next = false;

    // Kiểm tra các trường hợp lỗi
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, auction_buy_now(&guest, 1, 1, &sold, &next, &has_next));
    TEST_ASSERT_EQUAL(ERR_ROOM_NOT_FOUND, auction_buy_now(&bidder1, 99, 1, &sold, &next, &has_next));
    TEST_ASSERT_EQUAL(ERR_NOT_IN_ROOM, auction_buy_now(&outsider, 1, 1, &sold, &next, &has_next));
    TEST_ASSERT_EQUAL(ERR_OWNER_CANNOT_BID, auction_buy_now(&owner, 1, 1, &sold, &next, &has_next));
    TEST_ASSERT_EQUAL(ERR_NO_ACTIVE_ITEM, auction_buy_now(&bidder1, 1, 1, &sold, &next, &has_next));

    // Đăng 2 vật phẩm và bắt đầu phiên
    auction_add_item(&owner, 1, "Item_1", 100000, 300000, "", NULL);
    auction_add_item(&owner, 1, "Item_2", 200000, 600000, "", NULL);
    auction_start(&owner, 1, NULL);

    // Sai item_id
    TEST_ASSERT_EQUAL(ERR_ITEM_NOT_FOUND, auction_buy_now(&bidder1, 1, 2, &sold, &next, &has_next));

    // bidder1 mua ngay Item_1 -> Item_1 thành SOLD, Item_2 tự động lên ACTIVE
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_buy_now(&bidder1, 1, 1, &sold, &next, &has_next));
    TEST_ASSERT_EQUAL(1, sold.item_id);
    TEST_ASSERT_EQUAL(300000, sold.current_price);
    TEST_ASSERT_EQUAL_STRING("bidder1", sold.highest_bidder);
    TEST_ASSERT_EQUAL(ITEM_SOLD, sold.status);

    TEST_ASSERT_TRUE(has_next);
    TEST_ASSERT_EQUAL(2, next.item_id);
    TEST_ASSERT_EQUAL(ITEM_ACTIVE, next.status);

    // bidder2 mua ngay nốt Item_2 -> Không còn vật phẩm kế tiếp (has_next == false)
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_buy_now(&bidder2, 1, 2, &sold, &next, &has_next));
    TEST_ASSERT_FALSE(has_next);
    TEST_ASSERT_NULL(auction_get_active_item(auction_get_room(1)));
}

/* 9. Giả lập đồng hồ đếm ngược 3 phút + 3 lần cảnh báo chốt đơn (chế độ thường & fast-timer) */
void test_countdown_timer_three_warnings_and_auto_close(void) {
    AuctionTimerEvent events[MAX_ROOMS];

    auction_add_item(&owner, 1, "VatPham1", 100000, 500000, "", NULL);
    auction_add_item(&owner, 1, "VatPham2", 200000, 800000, "", NULL);
    auction_start(&owner, 1, NULL);
    auction_bid(&bidder1, 1, 1, 120000, NULL);

    AuctionRoom *room = auction_get_room(1);
    AuctionItem *active1 = auction_get_active_item(room);
    TEST_ASSERT_NOT_NULL(active1);
    time_t t0 = active1->last_bid_time;

    // --- CHẾ ĐỘ THƯỜNG (180s chờ + 3 lần cảnh báo cách nhau 15s) ---
    // Tại t0 + 179s: Chưa đến hạn cảnh báo 1
    TEST_ASSERT_EQUAL(0, auction_check_timers_at(t0 + 179, false, events, MAX_ROOMS));

    // Tại t0 + 180s: Phát cảnh báo lần 1
    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t0 + 180, false, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(TIMER_EVENT_COUNTDOWN, events[0].type);
    TEST_ASSERT_EQUAL(1, events[0].warning_attempt);
    TEST_ASSERT_EQUAL_STRING("bidder1", events[0].item.highest_bidder);

    // Tại t0 + 194s: Chưa đủ 15s kể từ cảnh báo 1
    TEST_ASSERT_EQUAL(0, auction_check_timers_at(t0 + 194, false, events, MAX_ROOMS));

    // Tại t0 + 195s: Phát cảnh báo lần 2
    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t0 + 195, false, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(TIMER_EVENT_COUNTDOWN, events[0].type);
    TEST_ASSERT_EQUAL(2, events[0].warning_attempt);

    // Tại t0 + 210s: Phát cảnh báo lần 3
    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t0 + 210, false, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(TIMER_EVENT_COUNTDOWN, events[0].type);
    TEST_ASSERT_EQUAL(3, events[0].warning_attempt);

    // Tại t0 + 224s: Chưa chốt đơn
    TEST_ASSERT_EQUAL(0, auction_check_timers_at(t0 + 224, false, events, MAX_ROOMS));

    // Tại t0 + 225s: Hết 15s sau cảnh báo 3 -> Tự động chốt đơn VatPham1 và đưa VatPham2 lên sàn
    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t0 + 225, false, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(TIMER_EVENT_ITEM_SOLD, events[0].type);
    TEST_ASSERT_EQUAL(1, events[0].item.item_id);
    TEST_ASSERT_EQUAL(ITEM_SOLD, events[0].item.status);
    TEST_ASSERT_TRUE(events[0].has_next_item);
    TEST_ASSERT_EQUAL(2, events[0].next_item.item_id);

    // --- CHẾ ĐỘ FAST-TIMER (10s chờ + 3 lần cảnh báo cách nhau 3s) trên VatPham2 ---
    AuctionItem *active2 = auction_get_active_item(room);
    TEST_ASSERT_NOT_NULL(active2);
    time_t t1 = active2->last_bid_time;

    TEST_ASSERT_EQUAL(0, auction_check_timers_at(t1 + 9, true, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t1 + 10, true, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(1, events[0].warning_attempt);

    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t1 + 13, true, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(2, events[0].warning_attempt);

    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t1 + 16, true, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(3, events[0].warning_attempt);

    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t1 + 19, true, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(TIMER_EVENT_ITEM_UNSOLD, events[0].type);
    TEST_ASSERT_EQUAL(ITEM_UNSOLD, events[0].item.status);
    TEST_ASSERT_EQUAL_STRING("UNSOLD", auction_item_status_str(events[0].item.status));
    TEST_ASSERT_FALSE(events[0].has_next_item);
}

/* 10. Kiểm tra lượt tố giá mới reset toàn bộ bộ đếm cảnh báo về 0 */
void test_new_bid_resets_countdown_warnings(void) {
    AuctionTimerEvent events[MAX_ROOMS];

    auction_add_item(&owner, 1, "DongHoCo", 100000, 500000, "", NULL);
    auction_start(&owner, 1, NULL);

    AuctionItem *active = auction_get_active_item(auction_get_room(1));
    time_t t0 = active->last_bid_time;

    // Kích hoạt cảnh báo lần 1 và lần 2
    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t0 + 180, false, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(1, auction_check_timers_at(t0 + 195, false, events, MAX_ROOMS));
    TEST_ASSERT_EQUAL(2, active->warning_count);

    // bidder1 đặt giá mới -> Reset warning_count về 0
    AuctionItem updated;
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_bid(&bidder1, 1, 1, 115000, &updated));
    TEST_ASSERT_EQUAL(0, updated.warning_count);
    TEST_ASSERT_EQUAL(0, updated.last_warning_time);
}

/* 11. Kiểm tra giới hạn sức chứa MAX_ROOMS, MAX_ITEMS_PER_ROOM và tham số biên Timer */
void test_capacity_limits_and_timer_boundaries(void) {
    AuctionTimerEvent events[MAX_ROOMS];

    // Tham số NULL hoặc max_events <= 0 của Timer
    TEST_ASSERT_EQUAL(0, auction_check_timers_at(time(NULL), false, NULL, MAX_ROOMS));
    TEST_ASSERT_EQUAL(0, auction_check_timers_at(time(NULL), false, events, 0));
    TEST_ASSERT_EQUAL(0, auction_check_timers(false, events, MAX_ROOMS));

    // Lấp đầy MAX_ITEMS_PER_ROOM (32 vật phẩm) trong phòng 1 -> Vật phẩm thứ 33 báo ERR_INTERNAL_ERROR
    for (int i = 0; i < MAX_ITEMS_PER_ROOM; i++) {
        TEST_ASSERT_EQUAL(STATUS_CREATED,
                          auction_add_item(&owner, 1, "BulkItem", 10000, 50000, "", NULL));
    }
    TEST_ASSERT_EQUAL(ERR_INTERNAL_ERROR,
                      auction_add_item(&owner, 1, "OverflowItem", 10000, 50000, "", NULL));

    // Lấp đầy MAX_ROOMS (32 phòng, phòng 1 đã đăng ký sẵn) -> Phòng thứ 33 báo ERR_ROOM_LIMIT
    for (int r = 2; r <= MAX_ROOMS; r++) {
        char room_name[32];
        snprintf(room_name, sizeof(room_name), "Room%d", r);
        TEST_ASSERT_EQUAL(STATUS_CREATED, auction_register_room(r, room_name, "owner_x"));
    }
    TEST_ASSERT_EQUAL(ERR_ROOM_LIMIT,
                      auction_register_room(MAX_ROOMS + 1, "OverflowRoom", "owner_x"));

    // Kiểm tra giới hạn max_events = 1 khi nhiều phòng cùng hết hạn một lúc
    ClientSession owner2;
    init_session(&owner2, 20, "owner_x", 2, true);
    auction_add_item(&owner2, 2, "Room2Item", 10000, 50000, "", NULL);
    auction_start(&owner, 1, NULL);
    auction_start(&owner2, 2, NULL);

    time_t future = time(NULL) + 500;
    TEST_ASSERT_EQUAL(1, auction_check_timers_at(future, false, events, 1));
}

void test_item_details_require_membership(void) {
    AuctionItem item;
    TEST_ASSERT_EQUAL(STATUS_CREATED, auction_add_item(&owner, 1, "Book", 10000, 90000, "Edition 2", NULL));
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, auction_get_item(&guest, 1, 1, &item));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auction_get_item(&owner, 1, 1, NULL));
    TEST_ASSERT_EQUAL(ERR_ROOM_NOT_FOUND, auction_get_item(&owner, 99, 1, &item));
    TEST_ASSERT_EQUAL(ERR_NOT_IN_ROOM, auction_get_item(&outsider, 1, 1, &item));
    TEST_ASSERT_EQUAL(ERR_ITEM_NOT_FOUND, auction_get_item(&owner, 1, 2, &item));
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auction_get_item(&bidder1, 1, 1, &item));
    TEST_ASSERT_EQUAL_STRING("Edition 2", item.description);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_item_details_require_membership);
    RUN_TEST(test_room_registration_and_lookup_helpers);
    RUN_TEST(test_add_item_success_and_authorization);
    RUN_TEST(test_add_item_validation_rules);
    RUN_TEST(test_del_item_pending_vs_active_and_sold);
    RUN_TEST(test_list_items_formatting_and_errors);
    RUN_TEST(test_start_auction_lifecycle);
    RUN_TEST(test_bid_rules_and_min_increment);
    RUN_TEST(test_buy_now_and_auto_advance_next_item);
    RUN_TEST(test_countdown_timer_three_warnings_and_auto_close);
    RUN_TEST(test_new_bid_resets_countdown_warnings);
    RUN_TEST(test_capacity_limits_and_timer_boundaries);
    return UNITY_END();
}