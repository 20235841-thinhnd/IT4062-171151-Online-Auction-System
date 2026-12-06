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

    // Các trường phục vụ đếm ngược chốt đơn (sẽ dùng ở Commit 2 & 3)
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
 * (Dùng khi tạo phòng mới hoặc thiết lập môi trường Unit Test).
 */
StatusCode auction_register_room(int room_id, const char *room_name, const char *owner);

/**
 * Tìm kiếm phòng đấu giá theo room_id. Trả về NULL nếu không tồn tại.
 */
AuctionRoom *auction_get_room(int room_id);

/**
 * Chuyển đổi mã trạng thái ItemStatus sang chuỗi dễ đọc ("PENDING", "ACTIVE", "SOLD")
 */
const char *auction_item_status_str(ItemStatus status);

/**
 * Đăng vật phẩm mới vào hàng đợi của phòng đấu giá (ADD_ITEM).
 * Quy tắc:
 * - Người dùng phải đã đăng nhập và đang ở đúng phòng room_id.
 * - Chỉ chủ phòng mới có quyền đăng vật phẩm.
 * - Giá khởi điểm > 0 và giá mua ngay > giá khởi điểm.
 *
 * @param out_item_id Con trỏ nhận lại item_id vừa được cấp phát (có thể truyền NULL)
 * @return STATUS_CREATED (201) nếu thành công, ngược lại trả về mã lỗi StatusCode.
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
 * Quy tắc:
 * - Chỉ chủ phòng mới có quyền xóa.
 * - Chỉ được phép xóa khi vật phẩm đang ở trạng thái ITEM_PENDING (chưa lên sàn).
 *
 * @return STATUS_SUCCESS (200) nếu xóa thành công, ngược lại trả về mã lỗi StatusCode.
 */
StatusCode auction_del_item(const ClientSession *session, int room_id, int item_id);

/**
 * Lấy danh sách toàn bộ vật phẩm trong phòng dưới dạng chuỗi định dạng gọn:
 * - Nếu phòng chưa có vật phẩm nào: ghi "EMPTY" vào out_buf.
 * - Nếu có vật phẩm: mỗi vật phẩm cách nhau bởi dấu ';', các trường cách nhau bởi ':':
 *   "item_id:name:start_price:current_price:buy_now_price:status:highest_bidder"
 *
 * @return STATUS_SUCCESS (200) nếu thành công, ngược lại trả về mã lỗi StatusCode.
 */
StatusCode auction_list_items(const ClientSession *session,
                              int room_id,
                              char *out_buf,
                              size_t buf_size);

#endif /* AUCTION_H */