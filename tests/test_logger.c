#include <stdbool.h>
#include "unity.h"
#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#define TEST_LOG_PATH       "logs/test_server.log"
#define CUSTOM_TMP_LOG_PATH "/tmp/it4062_test_custom.log"

/**
 * Hàm phụ trợ đọc dòng cuối cùng từ file log để kiểm tra nội dung
 */
static bool read_last_log_line(const char *filepath, char *out_buf, size_t buf_size) {
    FILE *fp = fopen(filepath, "r");
    if (fp == NULL) {
        return false;
    }

    char line[512];
    bool has_line = false;
    while (fgets(line, sizeof(line), fp) != NULL) {
        strncpy(out_buf, line, buf_size - 1);
        out_buf[buf_size - 1] = '\0';
        has_line = true;
    }

    fclose(fp);
    return has_line;
}

void setUp(void) {
    remove(TEST_LOG_PATH);
    remove(CUSTOM_TMP_LOG_PATH);
    logger_set_file(TEST_LOG_PATH);
}

void tearDown(void) {
    remove(TEST_LOG_PATH);
    remove(CUSTOM_TMP_LOG_PATH);
    logger_set_file(NULL);
}

/* 1. Test ghi log với đầy đủ các tham số hợp lệ và kiểm tra định dạng dấu thời gian */
void test_log_activity_full_parameters(void) {
    log_activity("192.168.1.10", "thinh2023", "LOGIN", "SUCCESS");

    char line[512] = {0};
    TEST_ASSERT_TRUE(read_last_log_line(TEST_LOG_PATH, line, sizeof(line)));

    // Kiểm tra định dạng dấu thời gian mở đầu dạng [YYYY-MM-DD HH:MM:SS]
    TEST_ASSERT_EQUAL_CHAR('[', line[0]);
    TEST_ASSERT_EQUAL_CHAR('-', line[5]);
    TEST_ASSERT_EQUAL_CHAR('-', line[8]);
    TEST_ASSERT_EQUAL_CHAR(' ', line[11]);
    TEST_ASSERT_EQUAL_CHAR(':', line[14]);
    TEST_ASSERT_EQUAL_CHAR(':', line[17]);
    TEST_ASSERT_EQUAL_CHAR(']', line[20]);

    // Kiểm tra đầy đủ các trường thông tin được ghi đúng chuẩn
    TEST_ASSERT_NOT_NULL(strstr(line, "[IP: 192.168.1.10]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[USER: thinh2023]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[ACTION: LOGIN]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[STATUS: SUCCESS]"));
}

/* 2. Test truyền toàn bộ tham số NULL -> Tự động điền giá trị mặc định SYSTEM, GUEST, UNKNOWN, N/A */
void test_log_activity_null_parameters(void) {
    log_activity(NULL, NULL, NULL, NULL);

    char line[512] = {0};
    TEST_ASSERT_TRUE(read_last_log_line(TEST_LOG_PATH, line, sizeof(line)));

    TEST_ASSERT_NOT_NULL(strstr(line, "[IP: SYSTEM]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[USER: GUEST]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[ACTION: UNKNOWN]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[STATUS: N/A]"));
}

/* 3. Test truyền toàn bộ tham số chuỗi rỗng "" -> Tự động điền giá trị mặc định */
void test_log_activity_empty_parameters(void) {
    log_activity("", "", "", "");

    char line[512] = {0};
    TEST_ASSERT_TRUE(read_last_log_line(TEST_LOG_PATH, line, sizeof(line)));

    TEST_ASSERT_NOT_NULL(strstr(line, "[IP: SYSTEM]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[USER: GUEST]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[ACTION: UNKNOWN]"));
    TEST_ASSERT_NOT_NULL(strstr(line, "[STATUS: N/A]"));
}

/* 4. Test ghi nối tiếp nhiều dòng log liên tiếp (append mode) */
void test_log_activity_multiple_entries_append(void) {
    log_activity("10.0.0.1", "alice", "CREATE_ROOM", "SUCCESS");
    log_activity("10.0.0.2", "bob", "BID", "ERR_BID_TOO_LOW");

    FILE *fp = fopen(TEST_LOG_PATH, "r");
    TEST_ASSERT_NOT_NULL(fp);

    char line1[512] = {0};
    char line2[512] = {0};
    TEST_ASSERT_NOT_NULL(fgets(line1, sizeof(line1), fp));
    TEST_ASSERT_NOT_NULL(fgets(line2, sizeof(line2), fp));
    fclose(fp);

    TEST_ASSERT_NOT_NULL(strstr(line1, "[USER: alice] [ACTION: CREATE_ROOM] [STATUS: SUCCESS]"));
    TEST_ASSERT_NOT_NULL(strstr(line2, "[USER: bob] [ACTION: BID] [STATUS: ERR_BID_TOO_LOW]"));
}

/* 5. Test tự động tạo thư mục logs/ khi thư mục chưa tồn tại */
void test_log_activity_auto_creates_logs_directory(void) {
    // Xóa file cũ và thử xóa thư mục logs (nếu đang rỗng) để kiểm tra nhánh mkdir("logs", 0755)
    remove(TEST_LOG_PATH);
    rmdir("logs");

    log_activity("127.0.0.1", "SYSTEM", "START", "SUCCESS");

    struct stat st;
    TEST_ASSERT_EQUAL_INT(0, stat("logs", &st));
    TEST_ASSERT_TRUE(S_ISDIR(st.st_mode));

    char line[512] = {0};
    TEST_ASSERT_TRUE(read_last_log_line(TEST_LOG_PATH, line, sizeof(line)));
    TEST_ASSERT_NOT_NULL(strstr(line, "[ACTION: START]"));
}

/* 6. Test đặt đường dẫn file ngoài thư mục logs/ và đặt lại về mặc định */
void test_logger_set_file_custom_and_reset(void) {
    // Đường dẫn tùy chỉnh ngoài thư mục logs/
    logger_set_file(CUSTOM_TMP_LOG_PATH);
    log_activity("127.0.0.1", "tester", "PING", "PONG");

    char line[512] = {0};
    TEST_ASSERT_TRUE(read_last_log_line(CUSTOM_TMP_LOG_PATH, line, sizeof(line)));
    TEST_ASSERT_NOT_NULL(strstr(line, "[ACTION: PING]"));

    // Truyền chuỗi rỗng hoặc NULL để khôi phục về mặc định
    logger_set_file("");
    logger_set_file(NULL);
}

/* 7. Test trường hợp đường dẫn không hợp lệ (không thể mở file) không gây crash server */
void test_log_activity_invalid_file_path_graceful_fail(void) {
    logger_set_file("/nonexistent_dir_it4062_test/server.log");
    log_activity("127.0.0.1", "tester", "TEST_FAIL", "ERR");
    // Hàm xử lý an toàn và thoát bình thường
    TEST_PASS();
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_log_activity_full_parameters);
    RUN_TEST(test_log_activity_null_parameters);
    RUN_TEST(test_log_activity_empty_parameters);
    RUN_TEST(test_log_activity_multiple_entries_append);
    RUN_TEST(test_log_activity_auto_creates_logs_directory);
    RUN_TEST(test_logger_set_file_custom_and_reset);
    RUN_TEST(test_log_activity_invalid_file_path_graceful_fail);
    return UNITY_END();
}
