#ifndef AUTH_H
#define AUTH_H

#include "protocol.h"
#include <stdbool.h>

#define DEFAULT_USERS_FILE "data/users.txt"

/**
 * Thiết lập đường dẫn file lưu trữ tài khoản tùy chỉnh
 * (Hữu ích khi viết Unit Test để không ghi đè vào file data/users.txt thật).
 * Truyền NULL hoặc chuỗi rỗng để khôi phục về mặc định.
 */
void auth_set_users_file(const char *filepath);

/**
 * Kiểm tra xem một tài khoản có đang đăng nhập ở bất kỳ phiên kết nối nào hay không.
 */
bool auth_is_user_online(const ClientSession sessions[], int max_clients, const char *username);

/**
 * Đăng ký tài khoản mới và lưu xuống file theo định dạng "username|password".
 *
 * @return STATUS_CREATED (201) nếu đăng ký thành công,
 *         ERR_BAD_REQUEST (4000) nếu username/password rỗng, quá dài hoặc chứa ký tự cấm ('|', khoảng trắng),
 *         ERR_USER_ALREADY_EXISTS (4012) nếu tên tài khoản đã tồn tại,
 *         ERR_INTERNAL_ERROR (5001) nếu lỗi mở/ghi file.
 */
StatusCode auth_register(const char *username, const char *password);

/**
 * Xác thực đăng nhập và gắn thông tin tài khoản vào ClientSession.
 * Chặn trường hợp một tài khoản đăng nhập đồng thời trên 2 thiết bị/kết nối.
 *
 * @return STATUS_SUCCESS (200) nếu đăng nhập thành công,
 *         ERR_BAD_REQUEST (4000) nếu tham số NULL,
 *         ERR_INVALID_CREDENTIALS (4011) nếu sai tài khoản hoặc mật khẩu,
 *         ERR_ALREADY_LOGGED_IN (4013) nếu phiên hiện tại đã đăng nhập hoặc tài khoản đang online ở nơi khác.
 */
StatusCode auth_login(ClientSession *session,
                      const ClientSession sessions[],
                      int max_clients,
                      const char *username,
                      const char *password);

/**
 * Đăng xuất khỏi phiên làm việc hiện tại.
 *
 * @return STATUS_SUCCESS (200) nếu đăng xuất thành công,
 *         ERR_UNAUTHORIZED (4010) nếu phiên hiện tại chưa đăng nhập.
 */
StatusCode auth_logout(ClientSession *session);

#endif /* AUTH_H */
