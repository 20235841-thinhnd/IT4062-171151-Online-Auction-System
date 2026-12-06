#ifndef AUCTION_H
#define AUCTION_H

#include "protocol.h"
#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#define MAX_ROOMS           32
#define MAX_ITEMS_PER_ROOM  32

/**
 * Trạng thái vòng đời của một vật phẩm đấu giá
 */
typedef enum {
    ITEM_PENDING = 0,   // Đang nằm trong hàng đợi, chưa lên sàn (có thể xóa)
    ITEM_ACTIVE  = 1,   // Đang được đấu giá trực tiếp trên sàn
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
 *
 * @param out_started_item Con trỏ nhận bản sao vật phẩm vừa lên sàn (có thể truyền NULL)
 * @return STATUS_SUCCESS (200) nếu thành công,
 *         ERR_FORBIDDEN (4030) nếu không phải chủ phòng,
 *         ERR_ITEM_ALREADY_ACTIVE (4090) nếu phòng đang có vật phẩm đấu giá,
 *         ERR_NO_ACTIVE_ITEM (4091) nếu hàng đợi không còn vật phẩm PENDING.
 */
StatusCode auction_start(const ClientSession *session,
                         int room_id,
                         AuctionItem *out_started_item);

/**
 * Người tham gia đặt giá mới cho vật phẩm đang đấu giá (BID).
 * Quy tắc:
 * - Người tố phải đăng nhập, ở trong phòng và không phải chủ phòng.
 * - Không phải người đang giữ giá cao nhất hiện tại.
 * - Mức giá mới >= current_price + MIN_BID_INCREMENT (10.000đ).
 * - Cập nhật giá mới, người dẫn đầu mới và reset đồng hồ đếm ngược.
 *
 * @param out_updated_item Con trỏ nhận bản sao vật phẩm sau khi cập nhật giá (có thể truyền NULL)
 * @return STATUS_SUCCESS (200) nếu thành công, ngược lại trả về mã lỗi StatusCode.
 */
StatusCode auction_bid(const ClientSession *session,
                       int room_id,
                       int item_id,
                       long amount,
                       AuctionItem *out_updated_item);

/**
 * Người tham gia chốt mua ngay vật phẩm đang đấu giá theo giá buy_now_price (BUY_NOW).
 * Sau khi chốt bán (ITEM_SOLD), tự động đưa vật phẩm PENDING kế tiếp lên sàn (ITEM_ACTIVE).
 *
 * @param out_sold_item Con trỏ nhận thông tin vật phẩm vừa chốt bán (có thể truyền NULL)
 * @param out_next_item Con trỏ nhận thông tin vật phẩm kế tiếp được đưa lên sàn (có thể truyền NULL)
 * @param out_has_next  Con trỏ cho biết có vật phẩm kế tiếp lên sàn hay không (có thể truyền NULL)
 * @return STATUS_SUCCESS (200) nếu thành công, ngược lại trả về mã lỗi StatusCode.
 */
StatusCode auction_buy_now(const ClientSession *session,
                           int room_id,
                           int item_id,
                           AuctionItem *out_sold_item,
                           AuctionItem *out_next_item,
                           bool *out_has_next);

#endif /* AUCTION_H */