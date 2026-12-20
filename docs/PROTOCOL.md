# Đặc tả Giao thức Tầng Ứng dụng — Online Auction System (IT4062)

## 1. Tổng quan & Thông số Kết nối

Hệ thống đấu giá trực tuyến sử dụng giao thức văn bản thuần (text-based) trên nền **TCP** với cơ chế ghép kênh I/O đơn luồng **`select()`** phía Server và Client CLI.

| Thông số | Giá trị | Ghi chú |
| :--- | :--- | :--- |
| Giao thức vận chuyển | TCP (IPv4, `SOCK_STREAM`) | Kết nối bền vững (persistent connection) |
| Cổng mặc định | `8080` | Có thể truyền qua tham số dòng lệnh (`./bin/server <port>`) |
| Bảng mã | UTF-8 / ASCII | Khuyến nghị không dấu cho tên tài khoản/mật khẩu |
| Ký tự kết thúc khung | `\r\n` (CRLF) | Xử lý dính gói & phân mảnh qua `stream_buffer` |
| Ký tự phân tách trường | `|` (pipe) | Phân tách lệnh, mã lỗi và tham số |
| Ký tự phân tách danh sách | `;` và `:` | `;` tách từng phần tử, `:` tách thuộc tính trong phần tử |
| Chiều dài tối đa 1 dòng | `4096` byte | Vượt quá sẽ trả về `ERR_LINE_TOO_LONG` và đóng kết nối |
| Bước giá tối thiểu (`MIN_BID_INCREMENT`) | `10000` (VND) | Giá tố mới phải `>= current_price + 10000` |
| Số phòng tối đa (`MAX_ROOMS`) | `32` | Quản lý trong `include/auction.h` |
| Số vật phẩm mỗi phòng (`MAX_ITEMS_PER_ROOM`) | `32` | Xếp theo hàng đợi FIFO |

> **Quy tắc ký tự cấm:** Tên đăng nhập và mật khẩu chỉ chấp nhận ký tự ASCII in được (`33..126`), không chứa khoảng trắng hay dấu `|`. Tên vật phẩm, mô tả và tên phòng không được chứa `|`, `;`, `\r`, `\n`.

---

## 2. Định dạng Gói tin

Mỗi gói tin trên đường truyền là một dòng duy nhất kết thúc bằng `\r\n`:

1. **Yêu cầu từ Client (Request):**
   ```text
   <COMMAND>[|<arg1>|<arg2>|...]\r\n
   ```

2. **Phản hồi thành công từ Server (Success Response):**
   ```text
   OK|<status_code>|<payload>[|<message>]\r\n
   ```

3. **Phản hồi lỗi từ Server (Error Response):**
   ```text
   ERR|<error_code>|<message>\r\n
   ```

4. **Thông báo đẩy thời gian thực từ Server (Push Notification):**
   ```text
   NOTIFY|<EVENT>[|<field1>|<field2>|...]\r\n
   ```

Khi Client mới thiết lập kết nối TCP thành công, Server tự động gửi gói chào mừng:
```text
OK|200|Connected to Online Auction Server\r\n
```

---

## 3. Danh sách Mã lệnh (Commands)

| Mã lệnh | Cú pháp | Quyền hạn | Phản hồi thành công (`OK`) | Broadcast kèm theo |
| :--- | :--- | :--- | :--- | :--- |
| `PING` | `PING` | Mọi kết nối | `OK\|200\|PONG` | Không |
| `QUIT` | `QUIT` | Mọi kết nối | `OK\|200\|Goodbye` (đóng socket) | `USER_LEFT` (nếu đang ở trong phòng) |
| `REGISTER` | `REGISTER\|<user>\|<pass>` | Mọi kết nối | `OK\|201\|Registered user <user>` | Không |
| `LOGIN` | `LOGIN\|<user>\|<pass>` | Chưa đăng nhập | `OK\|200\|Welcome <user>` | Không |
| `LOGOUT` | `LOGOUT` | Đã đăng nhập | `OK\|200\|Logged out` | `USER_LEFT` (nếu đang ở trong phòng) |
| `CREATE_ROOM` | `CREATE_ROOM\|<room_name>` | Đã đăng nhập | `OK\|201\|<room_id>\|Room created: <room_name>` | Không |
| `LIST_ROOMS` | `LIST_ROOMS` | Đã đăng nhập | `OK\|200\|EMPTY` hoặc `<id>:<name>:<owner>:<members>;...` | Không |
| `JOIN_ROOM` | `JOIN_ROOM\|<room_id>` | Đã đăng nhập, chưa ở phòng khác | `OK\|200\|Joined room <room_id>` | `USER_JOINED` (trừ người vào) |
| `LEAVE_ROOM` | `LEAVE_ROOM` | Đang ở trong phòng | `OK\|200\|Left room <room_id>` | `USER_LEFT` (trừ người rời) |
| `ADD_ITEM` | `ADD_ITEM\|<room_id>\|<name>\|<start>\|<buy_now>[\|<desc>]` | Chủ phòng, đang ở trong phòng | `OK\|201\|<item_id>\|Item added: <name>` | `NEW_ITEM` (trừ chủ phòng) |
| `DEL_ITEM` | `DEL_ITEM\|<room_id>\|<item_id>` | Chủ phòng, vật phẩm `PENDING` | `OK\|200\|Item <item_id> deleted` | Không |
| `LIST_ITEMS` | `LIST_ITEMS\|<room_id>` | Đang ở trong phòng | `OK\|200\|EMPTY` hoặc `<id>:<name>:<start>:<curr>:<buy_now>:<status>:<leader>;...` | Không |
| `START_AUCTION` | `START_AUCTION\|<room_id>` | Chủ phòng, chưa có vật phẩm `ACTIVE` | `OK\|200\|<item_id>\|Auction started: <name>` | `NEW_ITEM` (cả phòng) |
| `BID` | `BID\|<room_id>\|<item_id>\|<amount>` | Thành viên khác chủ phòng & không dẫn đầu | `OK\|200\|<item_id>\|<current_price>\|Bid accepted` | `NEW_BID` (cả phòng) |
| `BUY_NOW` | `BUY_NOW\|<room_id>\|<item_id>` | Thành viên khác chủ phòng | `OK\|200\|<item_id>\|<buy_now_price>\|Bought now successfully` | `ITEM_SOLD` + `NEW_ITEM` nếu còn hàng đợi (cả phòng) |

> **Ghi chú Client CLI (`src/client_cli/client.c`):** Lệnh `HELP` (hoặc `/help`) được xử lý cục bộ tại client để in bảng hướng dẫn, không gửi lên Server.
>
> **Trạng thái vật phẩm (`ItemStatus`):** `PENDING` (chờ lên sàn, được phép xóa), `ACTIVE` (đang đấu giá, không được xóa), `SOLD` (đã chốt bán). Nếu chưa có lượt tố nào, trường `<leader>` trong `LIST_ITEMS` trả về `NONE`.

---

## 4. Bảng Mã Trạng thái & Mã Lỗi (`200` – `5001`)

Các mã dưới đây được định nghĩa trong enum `StatusCode` (`include/protocol.h`).

| Mã số | Hằng số | Nhóm | Ý nghĩa |
| :---: | :--- | :--- | :--- |
| `200` | `STATUS_SUCCESS` | Thành công | Yêu cầu được xử lý thành công |
| `201` | `STATUS_CREATED` | Thành công | Tạo mới tài nguyên thành công (`REGISTER`, `CREATE_ROOM`, `ADD_ITEM`) |
| `4000` | `ERR_BAD_REQUEST` | Định dạng / Tham số | Sai cú pháp lệnh, thiếu/thừa tham số, hoặc chứa ký tự cấm |
| `4002` | `ERR_BID_TOO_LOW` | Đấu giá | Giá đặt thấp hơn `current_price + 10000` |
| `4010` | `ERR_UNAUTHORIZED` | Xác thực | Chưa đăng nhập khi gọi lệnh yêu cầu phiên làm việc |
| `4011` | `ERR_INVALID_CREDENTIALS` | Xác thực | Sai tên đăng nhập hoặc mật khẩu |
| `4012` | `ERR_USER_ALREADY_EXISTS` | Xác thực | Tên đăng nhập đã tồn tại khi gọi `REGISTER` |
| `4013` | `ERR_ALREADY_LOGGED_IN` | Xác thực | Phiên hiện tại đã đăng nhập hoặc tài khoản đang online trên thiết bị khác |
| `4030` | `ERR_FORBIDDEN` | Phân quyền | Không phải chủ phòng khi gọi `ADD_ITEM`, `DEL_ITEM`, `START_AUCTION` |
| `4031` | `ERR_OWNER_CANNOT_BID` | Phân quyền | Chủ phòng không được tự `BID` hoặc `BUY_NOW` vật phẩm của mình |
| `4090` | `ERR_ITEM_ALREADY_ACTIVE` | Trạng thái | Không thể xóa vật phẩm không ở trạng thái `PENDING`, hoặc phòng đã có vật phẩm `ACTIVE` |
| `4091` | `ERR_NO_ACTIVE_ITEM` | Trạng thái | Không có vật phẩm `ACTIVE` khi đấu giá/mua ngay, hoặc hết vật phẩm `PENDING` khi `START_AUCTION` |
| `5001` | `ERR_INTERNAL_ERROR` | Hệ thống | Lỗi I/O file (`users.txt`), vượt giới hạn `MAX_ROOMS`/`MAX_ITEMS_PER_ROOM`, hoặc buffer đầu ra không đủ |

Ngoài ra, mã nguồn sử dụng thêm các hằng số `StatusCode` sau trong `include/protocol.h` (hãy đối chiếu giá trị số trực tiếp bằng `grep -nE "ERR_" include/protocol.h` nếu cập nhật thêm vào bảng):

- `ERR_LINE_TOO_LONG`: Dòng lệnh vượt quá `MAX_LINE_LENGTH` hoặc tràn bộ đệm nhận (`stream_buffer`).
- `ERR_UNKNOWN_COMMAND`: Lệnh không nằm trong danh sách hỗ trợ của Server.
- `ERR_INVALID_PRICE`: `start_price <= 0` hoặc `buy_now_price <= start_price`.
- `ERR_BID_SELF_LEADING`: Người đang giữ giá cao nhất cố tình tự nâng giá của chính mình.
- `ERR_ROOM_NOT_FOUND`: Mã phòng `room_id` không tồn tại.
- `ERR_ALREADY_IN_ROOM`: Người dùng đã ở trong một phòng khác (ràng buộc mỗi người tối đa 1 phòng tại 1 thời điểm).
- `ERR_NOT_IN_ROOM`: Người dùng chưa tham gia đúng phòng `room_id`.
- `ERR_ITEM_NOT_FOUND`: Mã vật phẩm `item_id` không tồn tại hoặc không phải vật phẩm đang `ACTIVE`.
- `ERR_SERVER_FULL`: Số lượng kết nối đồng thời đã đạt ngưỡng `MAX_CLIENTS`.

---

## 5. Luồng Sự kiện Đẩy (`NOTIFY`)

Server đẩy gói `NOTIFY|...` bất đồng bộ tới các thành viên trong cùng phòng ngay khi phát sinh sự kiện:

| Sự kiện | Định dạng gói tin | Thời điểm phát sinh | Phạm vi nhận |
| :--- | :--- | :--- | :--- |
| `USER_JOINED` | `NOTIFY\|USER_JOINED\|<username>` | Có người gọi `JOIN_ROOM` thành công | Cả phòng (trừ người vừa vào) |
| `USER_LEFT` | `NOTIFY\|USER_LEFT\|<username>` | Có người `LEAVE_ROOM`, `LOGOUT`, `QUIT` hoặc rớt mạng | Cả phòng (trừ người rời) |
| `NEW_ITEM` | `NOTIFY\|NEW_ITEM\|<item_id>\|<name>\|<start_price>\|<buy_now_price>\|<desc>` | Khi `ADD_ITEM`, `START_AUCTION`, hoặc tự động đưa vật phẩm kế tiếp lên sàn sau `BUY_NOW`/`TIMEOUT` | Trừ chủ phòng khi `ADD_ITEM`; toàn bộ phòng với các trường hợp lên sàn |
| `NEW_BID` | `NOTIFY\|NEW_BID\|<item_id>\|<username>\|<current_price>` | Có lượt `BID` hợp lệ | Toàn bộ thành viên trong phòng |
| `COUNTDOWN` | `NOTIFY\|COUNTDOWN\|<attempt>\|<item_id>\|<current_price>\|<leader\|NONE>` | Hết thời gian chờ không có lượt tố mới (`attempt` = `1`, `2`, `3`) | Toàn bộ thành viên trong phòng |
| `ITEM_SOLD` | `NOTIFY\|ITEM_SOLD\|<item_id>\|<winner\|NONE>\|<price>\|<BUY_NOW\|TIMEOUT>` | Chốt mua ngay hoặc hết thời gian sau cảnh báo lần 3 | Toàn bộ thành viên trong phòng |

---

## 6. Cơ chế Đếm ngược & Cảnh báo 3 lần (Timer)

Vòng lặp `select()` của Server đặt `timeout = 1s` và gọi `auction_check_timers()` sau mỗi chu kỳ.

| Giai đoạn | Chế độ thường (mặc định) | Chế độ Demo (`--fast-timer`) | Sự kiện phát ra |
| :--- | :---: | :---: | :--- |
| Thời gian chờ không có `BID` mới | `180s` | `10s` | `COUNTDOWN\|1\|...` |
| Cảnh báo lần 2 | `195s` (+`15s`) | `13s` (+`3s`) | `COUNTDOWN\|2\|...` |
| Cảnh báo lần 3 | `210s` (+`15s`) | `16s` (+`3s`) | `COUNTDOWN\|3\|...` |
| Tự động chốt đơn | `225s` (+`15s`) | `19s` (+`3s`) | `ITEM_SOLD\|...\|TIMEOUT` |

- Bất kỳ lượt `BID` hợp lệ nào cũng cập nhật `last_bid_time = now` và **reset `warning_count = 0`, `last_warning_time = 0`**.
- Sau khi vật phẩm chuyển sang `ITEM_SOLD` (do `TIMEOUT` hoặc `BUY_NOW`), Server tự động tìm vật phẩm `ITEM_PENDING` đầu tiên trong hàng đợi của phòng để chuyển sang `ITEM_ACTIVE` và phát `NOTIFY|NEW_ITEM|...`.

---

## 7. Ví dụ Luồng Giao tiếp Thực tế

```text
# 1. Kết nối & Đăng nhập (Client A - Chủ phòng)
S -> A: OK|200|Connected to Online Auction Server
A -> S: REGISTER|owner1|123456
S -> A: OK|201|Registered user owner1
A -> S: LOGIN|owner1|123456
S -> A: OK|200|Welcome owner1

# 2. Tạo phòng, vào phòng, đăng vật phẩm và bắt đầu phiên
A -> S: CREATE_ROOM|Phong_Dau_Gia_VIP
S -> A: OK|201|1|Room created: Phong_Dau_Gia_VIP
A -> S: JOIN_ROOM|1
S -> A: OK|200|Joined room 1
A -> S: ADD_ITEM|1|MacBook_Pro_M4|20000000|35000000|Ban_16GB_512GB
S -> A: OK|201|1|Item added: MacBook_Pro_M4
A -> S: START_AUCTION|1
S -> A: OK|200|1|Auction started: MacBook_Pro_M4
S -> A: NOTIFY|NEW_ITEM|1|MacBook_Pro_M4|20000000|35000000|Ban_16GB_512GB

# 3. Client B vào phòng và trả giá hợp lệ
B -> S: LOGIN|bidder1|123456
S -> B: OK|200|Welcome bidder1
B -> S: JOIN_ROOM|1
S -> B: OK|200|Joined room 1
S -> A: NOTIFY|USER_JOINED|bidder1
B -> S: BID|1|1|20005000
S -> B: ERR|4002|Bid rejected
B -> S: BID|1|1|20500000
S -> B: OK|200|1|20500000|Bid accepted
S -> A: NOTIFY|NEW_BID|1|bidder1|20500000
S -> B: NOTIFY|NEW_BID|1|bidder1|20500000

# 4. Hết giờ (ví dụ --fast-timer: 10s, 13s, 16s, 19s)
S -> A,B: NOTIFY|COUNTDOWN|1|1|20500000|bidder1
S -> A,B: NOTIFY|COUNTDOWN|2|1|20500000|bidder1
S -> A,B: NOTIFY|COUNTDOWN|3|1|20500000|bidder1
S -> A,B: NOTIFY|ITEM_SOLD|1|bidder1|20500000|TIMEOUT
```

---

## 8. Định dạng File Dữ liệu & Nhật ký Hoạt động

- **`data/users.txt`** (tự tạo thư mục `data/` khi có lượt `REGISTER` đầu tiên):
  ```text
  owner1|123456
  bidder1|123456
  ```
- **`logs/server.log`** (tự tạo thư mục `logs/`, gọi `fflush()` ngay sau mỗi dòng ghi):
  ```text
  [2026-12-20 15:00:01] [IP: SYSTEM] [USER: SERVER] [ACTION: START] [STATUS: SUCCESS]
  [2026-12-20 15:00:05] [IP: 127.0.0.1] [USER: bidder1] [ACTION: BID] [STATUS: SUCCESS]
  ```