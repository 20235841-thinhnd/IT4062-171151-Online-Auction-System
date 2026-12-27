#include "auth.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>

static char current_users_file[256] = DEFAULT_USERS_FILE;

void auth_set_users_file(const char *filepath) {
    if (filepath != NULL && filepath[0] != '\0') {
        strncpy(current_users_file, filepath, sizeof(current_users_file) - 1);
        current_users_file[sizeof(current_users_file) - 1] = '\0';
    } else {
        strncpy(current_users_file, DEFAULT_USERS_FILE, sizeof(current_users_file) - 1);
        current_users_file[sizeof(current_users_file) - 1] = '\0';
    }
}

/**
 * Kiểm tra chuỗi username/password hợp lệ:
 * - Không NULL, không rỗng, độ dài nhỏ hơn max_len
 * - Chỉ chứa ký tự in được (ASCII 33..126), không chứa khoảng trắng và dấu '|'
 */
static bool is_valid_credential(const char *str, size_t max_len) {
    if (str == NULL || str[0] == '\0') {
        return false;
    }

    size_t len = 0;
    while (str[len] != '\0') {
        unsigned char c = (unsigned char)str[len];
        if (c <= 32 || c >= 127 || c == FIELD_SEPARATOR_CHAR) {
            return false;
        }
        len++;
        if (len >= max_len) {
            return false;
        }
    }
    return true;
}

/**
 * Tìm kiếm tài khoản trong file users.txt.
 * Nếu tìm thấy username: trả về true và copy mật khẩu vào out_password (nếu != NULL).
 */
static bool find_user_in_file(const char *username, char *out_password, size_t pass_size) {
    FILE *fp = fopen(current_users_file, "r");
    if (fp == NULL) {
        return false;
    }

    char line[256];
    bool found = false;

    while (fgets(line, sizeof(line), fp) != NULL) {
        // Loại bỏ ký tự xuống dòng \r và \n ở cuối dòng
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }

        char *sep = strchr(line, FIELD_SEPARATOR_CHAR);
        if (sep == NULL) {
            continue;
        }

        *sep = '\0';
        const char *file_user = line;
        const char *file_pass = sep + 1;

        if (strcmp(file_user, username) == 0) {
            if (out_password != NULL && pass_size > 0) {
                strncpy(out_password, file_pass, pass_size - 1);
                out_password[pass_size - 1] = '\0';
            }
            found = true;
            break;
        }
    }

    fclose(fp);
    return found;
}

bool auth_is_user_online(const ClientSession sessions[], int max_clients, const char *username) {
    if (sessions == NULL || max_clients <= 0 || username == NULL || username[0] == '\0') {
        return false;
    }

    for (int i = 0; i < max_clients; i++) {
        if (sessions[i].socket_fd >= 0 &&
            sessions[i].is_authenticated &&
            strcmp(sessions[i].username, username) == 0) {
            return true;
        }
    }
    return false;
}

StatusCode auth_register(const char *username, const char *password) {
    if (username && strpbrk(username, ":;")) return ERR_BAD_REQUEST;
    if (!is_valid_credential(username, MAX_USERNAME_LEN) ||
        !is_valid_credential(password, MAX_PASSWORD_LEN)) {
        return ERR_BAD_REQUEST;
    }

    // Tự động tạo thư mục data/ nếu dùng đường dẫn mặc định
    if (strncmp(current_users_file, "data/", 5) == 0) {
        mkdir("data", 0755);
    }

    // Kiểm tra trùng tên đăng nhập
    if (find_user_in_file(username, NULL, 0)) {
        return ERR_USER_ALREADY_EXISTS;
    }

    FILE *fp = fopen(current_users_file, "a");
    if (fp == NULL) {
        perror("Failed to open users file for writing");
        return ERR_INTERNAL_ERROR;
    }

    int written = fprintf(fp, "%s|%s\n", username, password);
    if (fclose(fp) != 0 || written < 0) return ERR_INTERNAL_ERROR;

    return STATUS_CREATED;
}

StatusCode auth_login(ClientSession *session,
                      const ClientSession sessions[],
                      int max_clients,
                      const char *username,
                      const char *password) {
    if (session == NULL || username == NULL || password == NULL) {
        return ERR_BAD_REQUEST;
    }

    // Phiên kết nối hiện tại đã đăng nhập sẵn rồi
    if (session->is_authenticated) {
        return ERR_ALREADY_LOGGED_IN;
    }

    if (username && strpbrk(username, ":;")) return ERR_BAD_REQUEST;
    if (!is_valid_credential(username, MAX_USERNAME_LEN) ||
        !is_valid_credential(password, MAX_PASSWORD_LEN)) {
        return ERR_INVALID_CREDENTIALS;
    }

    // Kiểm tra tài khoản và mật khẩu trong file
    char stored_password[MAX_PASSWORD_LEN];
    if (!find_user_in_file(username, stored_password, sizeof(stored_password))) {
        return ERR_INVALID_CREDENTIALS;
    }

    if (strcmp(stored_password, password) != 0) {
        return ERR_INVALID_CREDENTIALS;
    }

    // Chặn đăng nhập trùng lặp trên 2 thiết bị/kết nối cùng lúc
    if (auth_is_user_online(sessions, max_clients, username)) {
        return ERR_ALREADY_LOGGED_IN;
    }

    // Cập nhật trạng thái phiên đăng nhập
    session->is_authenticated = true;
    strncpy(session->username, username, sizeof(session->username) - 1);
    session->username[sizeof(session->username) - 1] = '\0';
    session->current_room_id = -1;

    return STATUS_SUCCESS;
}

StatusCode auth_logout(ClientSession *session) {
    if (session == NULL || !session->is_authenticated) {
        return ERR_UNAUTHORIZED;
    }

    session->is_authenticated = false;
    session->username[0] = '\0';
    session->current_room_id = -1;

    return STATUS_SUCCESS;
}
