#ifndef LOGGER_H
#define LOGGER_H

#define DEFAULT_LOG_FILE "logs/server.log"

/**
 * Thiết lập đường dẫn file log tùy chỉnh (hữu ích khi viết Unit Test
 * để không ghi đè dữ liệu thử nghiệm vào file logs/server.log thật).
 * Truyền NULL hoặc chuỗi rỗng để khôi phục về mặc định.
 */
void logger_set_file(const char *filepath);

/**
 * Ghi một dòng nhật ký hoạt động ra file log kèm thời gian thực [YYYY-MM-DD HH:MM:SS].
 *
 * @param ip       Địa chỉ IP của client (truyền NULL nếu là sự kiện nội bộ server)
 * @param username Tên tài khoản thực hiện (truyền NULL hoặc "" nếu chưa đăng nhập)
 * @param action   Tên hành động / mã lệnh (VD: "CONNECT", "LOGIN", "BID", "BUY_NOW")
 * @param status   Kết quả thực hiện (VD: "SUCCESS", "ERR_BID_TOO_LOW")
 */
void log_activity(const char *ip, const char *username, const char *action, const char *status);

#endif /* LOGGER_H */
