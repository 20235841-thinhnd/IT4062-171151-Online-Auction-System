# Bảo vệ IT4062 • Đấu giá trực tuyến

## Chuẩn bị

Chạy từ thư mục gốc trên Linux hoặc WSL. Dùng mạng tin cậy và mật khẩu giả. TCP và file tài khoản hiện dùng văn bản rõ. Server lắng nghe trên mọi giao diện IPv4. Phòng, vật phẩm và phiên ở RAM, mất khi dừng server. Tài khoản và log còn trên đĩa.

```bash
sudo apt update
sudo apt install -y build-essential lcov python3 python3-tk netcat-openbsd
make -B all
make coverage
make e2e
make load
python3 tests/load_test.py --clients 100 --rounds 30
make sanitize
make gui-test
```

- Mở `coverage/html/index.html` bằng trình duyệt. Trên WSL dùng `explorer.exe "$(wslpath -w coverage/html/index.html)"`. Bấm vào từng file để xem dòng chưa chạy. `make coverage` đã chạy `make test`.
- E2E chạy server với bộ đếm nhanh, kiểm tra client C, ba phiên TCP, tài khoản trùng, quyền, broadcast, ba cảnh báo, chuyển vật phẩm và mua ngay. Sau khi server dừng, xem `tail -40 build/e2e.log`. Mỗi lần E2E thành công ghi lại file này.
- `make sanitize` biên dịch server riêng với AddressSanitizer và UndefinedBehaviorSanitizer rồi chạy E2E và tải. Kiểm tra mã thoát và stderr. Kết quả chỉ áp dụng cho các nhánh đã chạy.
- Test Tk cần màn hình. Nếu không có WSLg, cài `xvfb xauth` và chạy `xvfb-run -a make gui-test`. Khi demo có thể chạy `python -m client_gui.app` trên Windows.

## Kịch bản 5 phút

Mở bốn terminal. Terminal 1 chạy `./bin/server 8080 --fast-timer`. Terminal 2 và 3 cùng chạy `./bin/client 127.0.0.1 8080`. Terminal 4 theo dõi log.

```bash
tail -F logs/server.log
```

Có thể dùng `python3 -m client_gui.app` thay một client. Nhấn **Kết nối**, nhập tài khoản rồi **Đăng ký**, **Đăng nhập**. Sau khi tạo phòng, nhấn **Làm mới**, chọn dòng tương ứng rồi nhấn **Vào phòng đã chọn**. Chỉ nhấn **Bắt đầu phiên đấu giá** khi người mua đã sẵn sàng.

Ví dụ dưới đây giả định server mới khởi động. Nếu tài khoản đã có, bỏ REGISTER và đăng nhập với mật khẩu cũ. Dùng ID server trả về nếu khác ví dụ.

**Phút 1 • Chủ phòng ở terminal 2**

```text
REGISTER|seller|demo123
LOGIN|seller|demo123
CREATE_ROOM|Hanoi
JOIN_ROOM|1
ADD_ITEM|1|Camera|100000|500000|May anh
ADD_ITEM|1|Watch|200000|600000|Dong ho
ADD_ITEM|1|Temporary|100000|300000
DEL_ITEM|1|3
LIST_ITEMS|1
```

**Phút 2 • Người mua ở terminal 3**

```text
LIST_ROOMS
LOGIN|seller|demo123
REGISTER|buyer|demo123
LOGIN|buyer|demo123
LIST_ROOMS
JOIN_ROOM|1
JOIN_ROOM|1
DEL_ITEM|1|1
```

Đối chiếu 4010 khi chưa đăng nhập, 4013 khi đăng nhập trùng, 4031 khi vào lần nữa và 4030 khi người mua xóa hàng. Chủ phòng nhận USER_JOINED.

**Phút 3 • Đấu giá trực tiếp**

Chủ phòng gửi liên tiếp ba lệnh sau. Hai lệnh cuối phải bị từ chối với 4090 và 4094.

```text
START_AUCTION|1
DEL_ITEM|1|1
BID|1|1|120000
```

Người mua gửi ngay ba lệnh sau.

```text
BID|1|1|109999
BID|1|1|110000
BID|1|1|120000
```

Lệnh đầu thiếu 1 đồng, nhận 4092. Lệnh thứ hai tạo NEW_BID trên cả hai màn hình. Lệnh cuối nhận 4093 vì buyer đang dẫn đầu. Cảnh báo xuất hiện sau khoảng 10, 13 và 16 giây tính từ BID hợp lệ. Giây 19 nhận ITEM_SOLD rồi NEW_ITEM. Người mua gửi `BUY_NOW|1|2` và `LIST_ITEMS|1`. Kiểm tra giá chốt 600000. Để thử trường hợp không ai mua, chủ phòng đăng thêm một vật phẩm và chạy `START_AUCTION|1`. Đừng đặt giá. Server phát `ITEM_UNSOLD` sau ba cảnh báo và `LIST_ITEMS|1` trả trạng thái `UNSOLD`.

**Kiểm tra người vào muộn.** Khi vật phẩm đầu đang đấu giá, người mua có thể rời phòng bằng `LEAVE_ROOM` rồi vào lại bằng `JOIN_ROOM|1`. Dùng `GET_ITEM|1|1` để xem mô tả hoặc `GET_ITEM|1|1|TIME` để xem thêm số giây dự kiến còn lại và số cảnh báo đã phát. Đồng hồ GUI chỉ ước tính. Server quyết định thời điểm chốt.

**Phút 4 • Luồng TCP, ngắt kết nối và log**

```bash
printf 'PING\r\nQUIT\r\n' | nc 127.0.0.1 8080
grep -E 'BID|COUNTDOWN|ITEM_SOLD|BUY_NOW|DISCONNECT' logs/server.log | tail -20
```

Đóng terminal người mua giữa phiên, kiểm tra USER_LEFT ở chủ phòng và đăng nhập lại bằng tài khoản cũ. Trong log BID, kiểm tra `code`, `room`, `item` và `price`. Mã 4092 là từ chối do bước giá thấp, 200 là chấp nhận. Ctrl+C tại server để ghi STOP. Chạy `./bin/server 8080` để dùng mốc thật 180, 195, 210, 225 giây. Unit test truyền thời gian giả lập vào `auction_check_timers_at` để kiểm tra các mốc này.

**Phút 5 • Giải thích số đo**

| Client gồm chủ phòng | Lệnh BID | Thành công | BID/s | p50 | p95 | Max |
|---:|---:|---:|---:|---:|---:|---:|
| 30 | 290 | 10 | 573,3 | 10,01 ms | 47,03 ms | 53,27 ms |
| 100 | 2970 | 30 | 1349,9 | 30,09 ms | 51,26 ms | 70,09 ms |

Đo trên loopback với bản ghép `c04c5ce` và `e007ca4`, không bật sanitizer. Bài 30 client chạy 10 vòng, bài 100 client chạy 30 vòng. Mỗi vòng mọi người mua cùng gửi một giá bằng giá hiện tại cộng 10.000. Phải có đúng một lệnh thành công và mọi client phải nhận đúng người dẫn đầu. Các từ chối còn lại là kết quả nghiệp vụ dự kiến. Bài test gửi lệnh theo từng mẩu, gửi nhiều lệnh trong một lần ghi, thử dòng quá dài, đóng kết nối không QUIT rồi đăng nhập lại. TCP có thể tự gộp mẩu, unit test kiểm tra ranh giới byte một cách xác định.

Độ trễ tính từ lúc client gửi BID đến khi đọc phản hồi trực tiếp. p95 là mốc mà ít nhất 95% mẫu không vượt quá. BID/s tính cả lệnh bị từ chối và thời gian đồng bộ vòng, loại thời gian đăng ký và vào phòng. Số liệu phụ thuộc máy và tải nền. 100 là giới hạn cấu hình MAX_CLIENTS, kết nối thứ 101 nhận 5000. Muốn kiểm tra độ ổn định, lặp lại ba lần với `--rounds 100` và báo cáo từng lần.

## Đối chiếu tiêu chí khi bảo vệ

| Nhóm tiêu chí | Điểm theo đề đã cung cấp | Cách trình bày |
|---|---:|---|
| Truyền dòng và I/O socket | 1 + 2 | Mở `stream_buffer.c`, giải thích CRLF bị cắt và minh họa hai lệnh trên một kết nối. Chạy bài tải 100 client. |
| Đăng ký, đăng nhập và phiên | 2 + 2 | Đăng ký trùng nhận 4012, đăng nhập trùng nhận 4013. Đóng client rồi đăng nhập lại. |
| Quyền, tạo, liệt kê và vào phòng | 1 + 1 + 1 + 2 | Dùng LIST_ROOMS, JOIN_ROOM. E2E thử mua từ phòng khác và kiểm tra 4032. |
| Đăng và rút vật phẩm | 3 + 1 | GET_ITEM trả mô tả. Xóa thành công khi PENDING, nhận 4090 khi ACTIVE. |
| Tố giá và mua trực tiếp | 2 + 1 | So sánh mức tăng 9.999 và 10.000 đồng, kiểm tra NEW_BID trên cả hai client rồi BUY_NOW ở vật phẩm thứ hai. |
| Nhật ký | 1 | Đối chiếu thời gian, người dùng, giá và mã kết quả với thông báo trên màn hình. |

## Câu hỏi thường gặp

- **Vì sao select?** Một vòng lặp xử lý tuần tự thay đổi giá nên hai lệnh cùng giá không thể cùng thắng. Với 100 kết nối, quét mảng đơn giản. Chi phí quét và giới hạn FD_SETSIZE gây khó khăn khi tăng quy mô. Ghi log và đọc tệp vẫn đồng bộ.
- **Gói tin bị cắt hoặc dính thì sao?** Mỗi phiên có buffer riêng. Tách mọi dòng CRLF hoàn chỉnh và giữ đuôi cho lần đọc tiếp. Parser kiểm tra tên lệnh, số trường và trường rỗng trước khi xử lý nghiệp vụ.
- **Client chậm hoặc mất mạng?** Server gửi lặp nếu chỉ ghi được một phần, ngắt peer khi bộ đệm gửi bị nghẽn, bỏ qua SIGPIPE. recv trả 0 khi peer đóng chiều gửi. Server giải phóng phiên và thông báo rời phòng. Mất mạng im lặng có thể cần thời gian để TCP phát hiện.
- **Vì sao vẫn cần kiểm thử TCP khi coverage cao?** Coverage dòng không chứng minh thứ tự thông báo, tính đúng ở nhiều socket hoặc sai lệch thời gian thực. Đối chiếu thêm E2E, GUI và tải.
- **Khi nào đồng hồ chạy lại?** Mỗi BID hợp lệ cập nhật thời gian và xóa cả số lần cảnh báo lẫn thời điểm cảnh báo trước. BID bị từ chối không kéo dài phiên. Khi giá chạm giá mua ngay, dùng BUY_NOW để chốt rõ ràng.

## Trước khi nộp

Kiểm tra `git status --short`, đặc biệt các file mới trong tests và client_gui. Không đưa dữ liệu người dùng, log, binary hoặc báo cáo sinh tự động vào commit mã nguồn. Kiểm tra lịch sử thật bằng `git log --all --format="%h %an %ai %s"`. Đối chiếu yêu cầu nhóm về commit, báo cáo, slide và hạn nộp với thông báo gốc của giảng viên. Sau khi đẩy mã, xem kết quả GitHub Actions và tải artifact coverage.
