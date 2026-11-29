#include "logger.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

static char current_log_path[256] = DEFAULT_LOG_FILE;

void logger_set_file(const char *filepath) {
    if (filepath != NULL && filepath[0] != '\0') {
        strncpy(current_log_path, filepath, sizeof(current_log_path) - 1);
        current_log_path[sizeof(current_log_path) - 1] = '\0';
    } else {
        strncpy(current_log_path, DEFAULT_LOG_FILE, sizeof(current_log_path) - 1);
        current_log_path[sizeof(current_log_path) - 1] = '\0';
    }
}

void log_activity(const char *ip, const char *username, const char *action, const char *status) {
    // Tự động tạo thư mục logs/ nếu sử dụng đường dẫn mặc định và thư mục chưa tồn tại
    if (strncmp(current_log_path, "logs/", 5) == 0) {
        mkdir("logs", 0755);
    }

    FILE *fp = fopen(current_log_path, "a");
    if (fp == NULL) {
        perror("Failed to open log file");
        return;
    }

    // Lấy thời gian thực của hệ thống và định dạng [YYYY-MM-DD HH:MM:SS]
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    char time_buf[32] = "0000-00-00 00:00:00";
    if (tm_info != NULL) {
        strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", tm_info);
    }

    // Chuẩn hóa các trường đầu vào nếu NULL hoặc rỗng
    const char *safe_ip = (ip != NULL && ip[0] != '\0') ? ip : "SYSTEM";
    const char *safe_user = (username != NULL && username[0] != '\0') ? username : "GUEST";
    const char *safe_action = (action != NULL && action[0] != '\0') ? action : "UNKNOWN";
    const char *safe_status = (status != NULL && status[0] != '\0') ? status : "N/A";

    fprintf(fp, "[%s] [IP: %s] [USER: %s] [ACTION: %s] [STATUS: %s]\n",
            time_buf, safe_ip, safe_user, safe_action, safe_status);

    // Đẩy dữ liệu từ buffer xuống đĩa ngay lập tức để tránh mất log khi dừng server
    fflush(fp);
    fclose(fp);
}
