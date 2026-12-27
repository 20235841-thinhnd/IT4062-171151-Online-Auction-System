#include "unity.h"
#include "auth.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#define TEST_USERS_FILE       "data/test_users.txt"
#define CUSTOM_TMP_USERS_FILE "it4062_test_users.txt"

static ClientSession sessions[MAX_CLIENTS];

static void reset_sessions(void) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        sessions[i].socket_fd = -1;
        sessions[i].ip_addr[0] = '\0';
        sessions[i].port = 0;
        sessions[i].recv_len = 0;
        sessions[i].is_authenticated = false;
        sessions[i].username[0] = '\0';
        sessions[i].current_room_id = -1;
    }
}

void setUp(void) {
    remove(TEST_USERS_FILE);
    remove(CUSTOM_TMP_USERS_FILE);
    auth_set_users_file(TEST_USERS_FILE);
    reset_sessions();
}

void tearDown(void) {
    remove(TEST_USERS_FILE);
    remove(CUSTOM_TMP_USERS_FILE);
    auth_set_users_file(NULL);
}

/* 1. Test đăng ký tài khoản hợp lệ và kiểm tra dữ liệu lưu xuống file */
void test_register_success_and_persists_to_file(void) {
    StatusCode st1 = auth_register("thinh2023", "pass123");
    StatusCode st2 = auth_register("alice_vn", "secret@99");

    TEST_ASSERT_EQUAL(STATUS_CREATED, st1);
    TEST_ASSERT_EQUAL(STATUS_CREATED, st2);

    FILE *fp = fopen(TEST_USERS_FILE, "r");
    TEST_ASSERT_NOT_NULL(fp);

    char line1[128] = {0};
    char line2[128] = {0};
    TEST_ASSERT_NOT_NULL(fgets(line1, sizeof(line1), fp));
    TEST_ASSERT_NOT_NULL(fgets(line2, sizeof(line2), fp));
    fclose(fp);

    TEST_ASSERT_EQUAL_STRING("thinh2023|pass123\n", line1);
    TEST_ASSERT_EQUAL_STRING("alice_vn|secret@99\n", line2);
}

/* 2. Test chặn đăng ký trùng tên tài khoản (Duplicate Username) */
void test_register_duplicate_username_rejected(void) {
    TEST_ASSERT_EQUAL(STATUS_CREATED, auth_register("bidder01", "123456"));
    TEST_ASSERT_EQUAL(ERR_USER_ALREADY_EXISTS, auth_register("bidder01", "another_pass"));
}

/* 3. Test từ chối đăng ký chứa ký tự cấm ('|', khoảng trắng, tab, rỗng, NULL, quá dài) */
void test_register_invalid_characters_and_lengths(void) {
    // Tham số NULL hoặc rỗng
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register(NULL, "123456"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("user1", NULL));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("", "123456"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("user1", ""));

    // Chứa ký tự phân tách giao thức '|'
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("user|hack", "123456"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("user1", "pass|word"));

    // Chứa khoảng trắng hoặc ký tự điều khiển
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("user name", "123456"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("user1", "pass word"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("user\t1", "123456"));

    // Vượt quá độ dài MAX_USERNAME_LEN / MAX_PASSWORD_LEN
    char long_user[MAX_USERNAME_LEN + 4];
    memset(long_user, 'a', sizeof(long_user) - 1);
    long_user[sizeof(long_user) - 1] = '\0';
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register(long_user, "123456"));

    char long_pass[MAX_PASSWORD_LEN + 4];
    memset(long_pass, 'b', sizeof(long_pass) - 1);
    long_pass[sizeof(long_pass) - 1] = '\0';
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_register("validuser", long_pass));
}

/* 4. Test đăng nhập thành công và cập nhật đúng thông tin ClientSession */
void test_login_success(void) {
    TEST_ASSERT_EQUAL(STATUS_CREATED, auth_register("auction_master", "vip2026"));

    sessions[0].socket_fd = 5;
    StatusCode st = auth_login(&sessions[0], sessions, MAX_CLIENTS, "auction_master", "vip2026");

    TEST_ASSERT_EQUAL(STATUS_SUCCESS, st);
    TEST_ASSERT_TRUE(sessions[0].is_authenticated);
    TEST_ASSERT_EQUAL_STRING("auction_master", sessions[0].username);
    TEST_ASSERT_EQUAL(-1, sessions[0].current_room_id);
    TEST_ASSERT_TRUE(auth_is_user_online(sessions, MAX_CLIENTS, "auction_master"));
}

/* 5. Test đăng nhập thất bại: sai mật khẩu, tài khoản không tồn tại, tham số không hợp lệ */
void test_login_invalid_credentials_and_bad_args(void) {
    sessions[0].socket_fd = 5;

    // Tham số NULL
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_login(NULL, sessions, MAX_CLIENTS, "u", "p"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_login(&sessions[0], sessions, MAX_CLIENTS, NULL, "p"));
    TEST_ASSERT_EQUAL(ERR_BAD_REQUEST, auth_login(&sessions[0], sessions, MAX_CLIENTS, "u", NULL));

    // Chưa có file users.txt -> tài khoản không tồn tại
    TEST_ASSERT_EQUAL(ERR_INVALID_CREDENTIALS,
                      auth_login(&sessions[0], sessions, MAX_CLIENTS, "ghost", "123456"));

    // Đăng ký tài khoản thật rồi thử sai mật khẩu, sai username, hoặc chứa ký tự cấm
    TEST_ASSERT_EQUAL(STATUS_CREATED, auth_register("thinh", "correct_pass"));
    TEST_ASSERT_EQUAL(ERR_INVALID_CREDENTIALS,
                      auth_login(&sessions[0], sessions, MAX_CLIENTS, "thinh", "wrong_pass"));
    TEST_ASSERT_EQUAL(ERR_INVALID_CREDENTIALS,
                      auth_login(&sessions[0], sessions, MAX_CLIENTS, "unknown_user", "correct_pass"));
    TEST_ASSERT_EQUAL(ERR_INVALID_CREDENTIALS,
                      auth_login(&sessions[0], sessions, MAX_CLIENTS, "thinh|1", "correct_pass"));
    TEST_ASSERT_FALSE(sessions[0].is_authenticated);
}

/* 6. Test chặn đăng nhập trùng lặp trên 2 thiết bị cùng lúc và trên cùng 1 phiên */
void test_login_duplicate_session_blocked(void) {
    TEST_ASSERT_EQUAL(STATUS_CREATED, auth_register("player1", "secret"));

    // Thiết bị 1 (slot 0, fd = 4) đăng nhập thành công
    sessions[0].socket_fd = 4;
    TEST_ASSERT_EQUAL(STATUS_SUCCESS,
                      auth_login(&sessions[0], sessions, MAX_CLIENTS, "player1", "secret"));

    // Thiết bị 1 cố tình gửi lệnh LOGIN lần nữa trên cùng kết nối -> Bị chặn
    TEST_ASSERT_EQUAL(ERR_ALREADY_LOGGED_IN,
                      auth_login(&sessions[0], sessions, MAX_CLIENTS, "player1", "secret"));

    // Thiết bị 2 (slot 1, fd = 7) đăng nhập cùng tài khoản player1 -> Bị chặn
    sessions[1].socket_fd = 7;
    TEST_ASSERT_EQUAL(ERR_ALREADY_LOGGED_IN,
                      auth_login(&sessions[1], sessions, MAX_CLIENTS, "player1", "secret"));
    TEST_ASSERT_FALSE(sessions[1].is_authenticated);
}

/* 7. Test đăng xuất (LOGOUT) và cho phép thiết bị khác đăng nhập lại sau khi đăng xuất */
void test_logout_and_relogin_on_another_device(void) {
    TEST_ASSERT_EQUAL(STATUS_CREATED, auth_register("seller01", "pass123"));

    // Chưa đăng nhập mà gọi LOGOUT -> ERR_UNAUTHORIZED
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, auth_logout(NULL));
    TEST_ASSERT_EQUAL(ERR_UNAUTHORIZED, auth_logout(&sessions[0]));

    // Thiết bị 1 đăng nhập
    sessions[0].socket_fd = 4;
    TEST_ASSERT_EQUAL(STATUS_SUCCESS,
                      auth_login(&sessions[0], sessions, MAX_CLIENTS, "seller01", "pass123"));
    sessions[0].current_room_id = 3;

    // Thiết bị 1 đăng xuất -> Xóa sạch trạng thái phiên
    TEST_ASSERT_EQUAL(STATUS_SUCCESS, auth_logout(&sessions[0]));
    TEST_ASSERT_FALSE(sessions[0].is_authenticated);
    TEST_ASSERT_EQUAL_STRING("", sessions[0].username);
    TEST_ASSERT_EQUAL(-1, sessions[0].current_room_id);
    TEST_ASSERT_FALSE(auth_is_user_online(sessions, MAX_CLIENTS, "seller01"));

    // Thiết bị 2 đăng nhập lại bằng tài khoản seller01 -> Thành công
    sessions[1].socket_fd = 8;
    TEST_ASSERT_EQUAL(STATUS_SUCCESS,
                      auth_login(&sessions[1], sessions, MAX_CLIENTS, "seller01", "pass123"));
    TEST_ASSERT_TRUE(sessions[1].is_authenticated);
}

/* 8. Test đọc file có dòng lỗi định dạng và định dạng xuống dòng Windows (\r\n) */
void test_find_user_handles_malformed_lines_and_crlf(void) {
    mkdir("data", 0755);
    FILE *fp = fopen(TEST_USERS_FILE, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "corrupted_line_without_pipe\n");
    fprintf(fp, "win_user|win_pass\r\n");
    fclose(fp);

    sessions[0].socket_fd = 6;
    TEST_ASSERT_EQUAL(STATUS_SUCCESS,
                      auth_login(&sessions[0], sessions, MAX_CLIENTS, "win_user", "win_pass"));
    TEST_ASSERT_EQUAL_STRING("win_user", sessions[0].username);
}

/* 9. Test hàm auth_is_user_online với các tham số biên */
void test_is_user_online_edge_cases(void) {
    TEST_ASSERT_FALSE(auth_is_user_online(NULL, MAX_CLIENTS, "user1"));
    TEST_ASSERT_FALSE(auth_is_user_online(sessions, 0, "user1"));
    TEST_ASSERT_FALSE(auth_is_user_online(sessions, MAX_CLIENTS, NULL));
    TEST_ASSERT_FALSE(auth_is_user_online(sessions, MAX_CLIENTS, ""));
    TEST_ASSERT_FALSE(auth_is_user_online(sessions, MAX_CLIENTS, "nonexistent"));
}

/* 10. Test chuyển đổi đường dẫn file lưu trữ và xử lý lỗi mở file không hợp lệ */
void test_custom_users_file_and_io_error(void) {
    // Đường dẫn tùy chỉnh ngoài thư mục data/
    auth_set_users_file(CUSTOM_TMP_USERS_FILE);
    TEST_ASSERT_EQUAL(STATUS_CREATED, auth_register("tmp_user", "tmp_pass"));

    // Đường dẫn thư mục không tồn tại -> Trả về ERR_INTERNAL_ERROR
    auth_set_users_file("/nonexistent_dir_it4062_auth/users.txt");
    TEST_ASSERT_EQUAL(ERR_INTERNAL_ERROR, auth_register("fail_user", "fail_pass"));

    // Đặt lại mặc định với chuỗi rỗng và NULL
    auth_set_users_file("");
    auth_set_users_file(NULL);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_register_success_and_persists_to_file);
    RUN_TEST(test_register_duplicate_username_rejected);
    RUN_TEST(test_register_invalid_characters_and_lengths);
    RUN_TEST(test_login_success);
    RUN_TEST(test_login_invalid_credentials_and_bad_args);
    RUN_TEST(test_login_duplicate_session_blocked);
    RUN_TEST(test_logout_and_relogin_on_another_device);
    RUN_TEST(test_find_user_handles_malformed_lines_and_crlf);
    RUN_TEST(test_is_user_online_edge_cases);
    RUN_TEST(test_custom_users_file_and_io_error);
    return UNITY_END();
}
