#ifndef AUCTION_H
#define AUCTION_H

#include "protocol.h"
#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#define MAX_ROOMS               32
#define MAX_ITEMS_PER_ROOM      32

/* Các mốc thời gian cho chế độ --fast-timer khi demo/kiểm thử */
#define FAST_BID_TIMEOUT_SEC    10
#define FAST_WARN_INTERVAL      3

/**
 * Trạng thái vòng đời của một vật phẩm đấu giá
 */
typedef enum {
    ITEM_PENDING = 0,   // Đang nằm trong hàng đợi, chưa lên sàn (có thể xóa)
    ITEM_ACTIVE  = 1,   // Đang được đấu giá trực tiếp trên sàn
    ITEM_UNSOLD  = 3,   // Hết giờ nhưng không có lượt trả giá
    ITEM_SOLD    = 2    // Đã chốt bán thành công (không thể xóa hay trả giá)
} ItemStatus;

/**
 * Cấu trúc dữ liệu của một vật phẩm đấu giá
 */
typedef struct {
    int item_id;                            // Mã định danh vật phẩm trong phòng (tăng dần từ 1)
    char name[MAX_ITEM_NAME_LEN];           // Tên vật phẩm
    char description[MAX_ITEM_DESC_LEN];    // Mô tả chi tiết vật phẩm
    long start_price;                       // Giá khởi điểm (> 0)
    long buy_now_price;                     // Giá mua ngay (> start_price)
    long current_price;                     // Giá cao nhất hiện tại
    char highest_bidder[MAX_USERNAME_LEN];  // Người đang giữ giá cao nhất (rỗng nếu chưa ai trả giá)
    ItemStatus status;                      // Trạng thái hiện tại (PENDING / ACTIVE / SOLD)

    // Các trường phục vụ đếm ngược chốt đơn (Timer)
    time_t last_bid_time;                   // Mốc thời gian bắt đầu hoặc có lượt tố giá gần nhất
    int warning_count;                      // Số lần đã phát cảnh báo (0..3)
    time_t last_warning_time;               // Mốc thời gian phát cảnh báo gần nhất
} AuctionItem;

/**
 * Cấu trúc phòng đấu giá kèm hàng đợi vật phẩm
 */
typedef struct {
    int room_id;                            // Mã định danh phòng
    bool is_used;                           // true nếu slot phòng đang hoạt động
    char name[MAX_ROOM_NAME_LEN];           // Tên phòng đấu giá
    char owner[MAX_USERNAME_LEN];           // Tên tài khoản chủ phòng
    AuctionItem items[MAX_ITEMS_PER_ROOM];  // Hàng đợi vật phẩm trong phòng
    int item_count;                         // Tổng số vật phẩm hiện có trong phòng
    int next_item_id;                       // Bộ đếm cấp phát item_id tự động
} AuctionRoom;

/**
 * Loại sự kiện sinh ra từ bộ đếm thời gian đấu giá
 */
typedef enum {
    TIMER_EVENT_COUNTDOWN = 1,  // Phát cảnh báo đếm ngược lần 1, 2 hoặc 3 (EVENT_COUNTDOWN)
    TIMER_EVENT_ITEM_UNSOLD = 3,
    TIMER_EVENT_ITEM_SOLD = 2   // Hết lần cảnh báo 3 -> Tự động chốt đơn (EVENT_ITEM_SOLD)
} AuctionTimerEventType;

/**
 * Cấu trúc mô tả một sự kiện Timer để Server broadcast tới các thành viên trong phòng
 */
typedef struct {
    AuctionTimerEventType type; // Loại sự kiện (COUNTDOWN, ITEM_SOLD hoặc ITEM_UNSOLD)
    int room_id;                // ID phòng phát sinh sự kiện
    int warning_attempt;        // Lần cảnh báo thứ mấy (1..3)
    AuctionItem item;           // Bản sao thông tin vật phẩm tại thời điểm phát sinh sự kiện
    bool has_next_item;         // true nếu vừa chốt đơn và có vật phẩm kế tiếp được đưa lên sàn
    AuctionItem next_item;      // Bản sao vật phẩm kế tiếp (hợp lệ khi has_next_item == true)
} AuctionTimerEvent;

/**
 * Khởi tạo / đặt lại toàn bộ bảng quản lý phòng và vật phẩm đấu giá
 */
void auction_init(void);

/**
 * Đăng ký một phòng đấu giá vào module quản lý vật phẩm
 */
StatusCode auction_register_room(int room_id, const char *room_name, const char *owner);

/**
 * Tìm kiếm phòng đấu giá theo room_id. Trả về NULL nếu không tồn tại.
 */
AuctionRoom *auction_get_room(int room_id);

/**
 * Lấy vật phẩm đang ở trạng thái ITEM_ACTIVE trong phòng (trả về NULL nếu chưa có).
 */
AuctionItem *auction_get_active_item(AuctionRoom *room);

/**
 * Chuyển đổi mã trạng thái ItemStatus sang chuỗi dễ đọc ("PENDING", "ACTIVE", "SOLD")
 */
const char *auction_item_status_str(ItemStatus status);

StatusCode auction_get_item(const ClientSession *session, int room_id, int item_id,
                            AuctionItem *out);

/**
 * Đăng vật phẩm mới vào hàng đợi của phòng đấu giá (ADD_ITEM).
 */
StatusCode auction_add_item(const ClientSession *session,
                            int room_id,
                            const char *name,
                            long start_price,
                            long buy_now_price,
                            const char *description,
                            int *out_item_id);

/**
 * Xóa vật phẩm khỏi hàng đợi của phòng đấu giá (DEL_ITEM).
 */
StatusCode auction_del_item(const ClientSession *session, int room_id, int item_id);

/**
 * Lấy danh sách toàn bộ vật phẩm trong phòng dưới dạng chuỗi định dạng gọn (LIST_ITEMS).
 */
StatusCode auction_list_items(const ClientSession *session,
                              int room_id,
                              char *out_buf,
                              size_t buf_size);

/**
 * Chủ phòng kích hoạt vật phẩm PENDING đầu tiên trong hàng đợi lên sàn (START_AUCTION).
 */
StatusCode auction_start(const ClientSession *session,
                         int room_id,
                         AuctionItem *out_started_item);

/**
 * Người tham gia đặt giá mới cho vật phẩm đang đấu giá (BID).
 */
StatusCode auction_bid(const ClientSession *session,
                       int room_id,
                       int item_id,
                       long amount,
                       AuctionItem *out_updated_item);

/**
 * Người tham gia chốt mua ngay vật phẩm đang đấu giá theo giá buy_now_price (BUY_NOW).
 */
StatusCode auction_buy_now(const ClientSession *session,
                           int room_id,
                           int item_id,
                           AuctionItem *out_sold_item,
                           AuctionItem *out_next_item,
                           bool *out_has_next);

/**
 * Kiểm tra bộ đếm thời gian của tất cả các phòng tại mốc thời gian `now` chỉ định
 * (Hỗ trợ truyền mốc thời gian giả lập khi chạy Unit Test).
 *
 * Quy tắc:
 * - Chế độ thường: chờ 180s (DEFAULT_BID_TIMEOUT_SEC), cảnh báo 3 lần cách nhau 15s (DEFAULT_WARN_INTERVAL).
 * - Chế độ fast_timer: chờ 10s (FAST_BID_TIMEOUT_SEC), cảnh báo 3 lần cách nhau 3s (FAST_WARN_INTERVAL).
 * - Sau lần cảnh báo thứ 3 + 1 khoảng interval mà không có lượt tố mới:
 *   kết thúc phiên (ITEM_SOLD hoặc ITEM_UNSOLD) và đưa vật phẩm PENDING kế tiếp lên sàn.
 *
 * @return Số lượng sự kiện AuctionTimerEvent được ghi vào mảng out_events.
 */
int auction_check_timers_at(time_t now,
                            bool fast_timer,
                            AuctionTimerEvent out_events[],
                            int max_events);

/**
 * Kiểm tra bộ đếm thời gian tại thời điểm hiện tại của hệ thống `time(NULL)`
 * (Được gọi mỗi 1 giây trong vòng lặp select() của Server).
 */
int auction_check_timers(bool fast_timer,
                         AuctionTimerEvent out_events[],
                         int max_events);

#endif /* AUCTION_H */