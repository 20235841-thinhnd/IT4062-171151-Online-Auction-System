#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "protocol.h"
#include "stream_buffer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

static volatile sig_atomic_t g_running = 1;

static void handle_signal(int sig) {
    (void)sig;
    g_running = 0;
}

/**
 * Gửi toàn bộ dữ liệu qua socket TCP (xử lý gửi nhiều lần nếu gói tin bị chia nhỏ)
 */
static bool send_all(int sockfd, const char *data, size_t len) {
    size_t total_sent = 0;
    while (total_sent < len) {
        ssize_t n = send(sockfd, data + total_sent, len - total_sent, 0);
        if (n <= 0) {
            return false;
        }
        total_sent += (size_t)n;
    }
    return true;
}

/**
 * Tách chuỗi theo ký tự '|' thành mảng con trỏ fields[]
 */
static int split_fields(char *str, char *fields[], int max_fields) {
    if (str == NULL || fields == NULL || max_fields <= 0) {
        return 0;
    }

    int count = 0;
    char *cursor = str;
    while (count < max_fields) {
        fields[count++] = cursor;
        char *sep = strchr(cursor, FIELD_SEPARATOR_CHAR);
        if (sep == NULL) {
            break;
        }
        *sep = '\0';
        cursor = sep + 1;
    }
    return count;
}

/**
 * In hướng dẫn danh sách lệnh hỗ trợ ngay tại Client CLI
 */
static void print_help_menu(void) {
    printf("\n==================== DANH SACH LENH HO TRO ====================\n");
    printf("  REGISTER|<user>|<pass>                  : Dang ky tai khoan moi\n");
    printf("  LOGIN|<user>|<pass>                     : Dang nhap he thong\n");
    printf("  LOGOUT                                  : Dang xuat\n");
    printf("  CREATE_ROOM|<ten_phong>                 : Tao phong dau gia\n");
    printf("  LIST_ROOMS                              : Xem danh sach phong\n");
    printf("  JOIN_ROOM|<room_id>                     : Tham gia phong\n");
    printf("  LEAVE_ROOM                              : Roi phong hien tai\n");
    printf("  ADD_ITEM|<room_id>|<ten>|<khoi_diem>|<mua_ngay>|<mo_ta>\n");
    printf("  DEL_ITEM|<room_id>|<item_id>            : Xoa vat pham cho\n");
    printf("  LIST_ITEMS|<room_id>                    : Xem vat pham trong phong\n");
    printf("  START_AUCTION|<room_id>                 : Bat dau phien dau gia\n");
    printf("  BID|<room_id>|<item_id>|<so_tien>       : To gia (+10.000 min)\n");
    printf("  BUY_NOW|<room_id>|<item_id>             : Mua ngay lap tuc\n");
    printf("  PING                                    : Kiem tra ket noi\n");
    printf("  QUIT                                    : Thoat chuong trinh\n");
    printf("===============================================================\n");
}

/**
 * In danh sách phân tách bởi dấu ';' thành từng dòng dễ đọc (cho LIST_ROOMS / LIST_ITEMS)
 */
static void print_semicolon_list(const char *payload) {
    char copy[MAX_LINE_LENGTH];
    strncpy(copy, payload, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';

    char *token = strtok(copy, ";");
    int idx = 1;
    while (token != NULL) {
        printf("   %d. %s\n", idx++, token);
        token = strtok(NULL, ";");
    }
}

/**
 * Định dạng và hiển thị thông báo/phản hồi từ Server theo thời gian thực
 */
static void format_and_print_server_line(const char *raw_line, bool show_prompt) {
    if (raw_line == NULL || raw_line[0] == '\0') {
        return;
    }

    char line_copy[MAX_LINE_LENGTH];
    strncpy(line_copy, raw_line, sizeof(line_copy) - 1);
    line_copy[sizeof(line_copy) - 1] = '\0';

    char *fields[MAX_ARGS] = {0};
    int argc = split_fields(line_copy, fields, MAX_ARGS);

    // Xóa dòng prompt "> " hiện tại trước khi in thông báo mới từ Server
    printf("\r\033[K");

    if (argc >= 2 && strcmp(fields[0], RESP_NOTIFY) == 0) {
        const char *event = fields[1];

        if (strcmp(event, EVENT_NEW_BID) == 0 && argc >= 5) {
            printf("[THONG BAO] Co gia moi! Vat pham #%s: %s tra %s VND\n",
                   fields[2], fields[3], fields[4]);
        } else if (strcmp(event, EVENT_COUNTDOWN) == 0 && argc >= 6) {
            printf("[CANH BAO LAN %s/3] Vat pham #%s (gia %s VND - dan dau: %s) sap chot don!\n",
                   fields[2], fields[3], fields[4], fields[5]);
        } else if (strcmp(event, EVENT_ITEM_SOLD) == 0 && argc >= 6) {
            printf("[CHOT DON] Vat pham #%s da thuoc ve %s voi gia %s VND (%s)!\n",
                   fields[2], fields[3], fields[4], fields[5]);
        } else if (strcmp(event, EVENT_NEW_ITEM) == 0 && argc >= 6) {
            const char *desc = (argc >= 7 && fields[6][0] != '\0') ? fields[6] : "Khong co";
            printf("[SAN DAU GIA] Vat pham #%s: %s | Khoi diem: %s | Mua ngay: %s | Mo ta: %s\n",
                   fields[2], fields[3], fields[4], fields[5], desc);
        } else if (strcmp(event, EVENT_USER_JOINED) == 0 && argc >= 3) {
            printf("[PHONG] Nguoi dung '%s' da tham gia phong.\n", fields[2]);
        } else if (strcmp(event, EVENT_USER_LEFT) == 0 && argc >= 3) {
            printf("[PHONG] Nguoi dung '%s' da roi phong.\n", fields[2]);
        } else {
            printf("[THONG BAO] %s\n", raw_line);
        }
    } else if (argc >= 3 && strcmp(fields[0], RESP_OK) == 0) {
        if (argc == 3 && strchr(fields[2], ';') != NULL) {
            printf("[OK - %s] Danh sach:\n", fields[1]);
            print_semicolon_list(fields[2]);
        } else if (argc == 4) {
            printf("[OK - %s] ID=%s | %s\n", fields[1], fields[2], fields[3]);
        } else {
            printf("[OK - %s] %s\n", fields[1], fields[2]);
        }
    } else if (argc >= 3 && strcmp(fields[0], RESP_ERR) == 0) {
        printf("[LOI - %s] %s\n", fields[1], fields[2]);
    } else {
        printf("[SERVER] %s\n", raw_line);
    }

    if (show_prompt) {
        printf("> ");
    }
    fflush(stdout);
}

/**
 * Kết nối TCP tới Server theo hostname/IP và cổng
 */
static int connect_to_server(const char *host, int port) {
    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);

    struct addrinfo hints;
    struct addrinfo *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int err = getaddrinfo(host, port_str, &hints, &res);
    if (err != 0 || res == NULL) {
        fprintf(stderr, "Khong phan giai duoc dia chi '%s': %s\n", host, gai_strerror(err));
        return -1;
    }

    int sockfd = -1;
    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
        sockfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sockfd < 0) {
            continue;
        }
        if (connect(sockfd, p->ai_addr, p->ai_addrlen) == 0) {
            break;
        }
        close(sockfd);
        sockfd = -1;
    }

    freeaddrinfo(res);
    return sockfd;
}

int main(int argc, char *argv[]) {
    const char *host = "127.0.0.1";
    int port = DEFAULT_PORT;

    if (argc >= 2) {
        host = argv[1];
    }
    if (argc >= 3) {
        int parsed = atoi(argv[2]);
        if (parsed > 0 && parsed <= 65535) {
            port = parsed;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    int server_fd = connect_to_server(host, port);
    if (server_fd < 0) {
        perror("Ket noi toi Server that bai");
        return EXIT_FAILURE;
    }

    ClientSession net_state;
    memset(&net_state, 0, sizeof(net_state));
    net_state.socket_fd = server_fd;
    stream_buffer_init(&net_state);

    printf("=== Da ket noi toi Online Auction Server (%s:%d) ===\n", host, port);
    printf("Go 'HELP' de xem huong dan lenh, hoac 'QUIT' de thoat.\n> ");
    fflush(stdout);

    bool stdin_closed = false;
    fd_set readfds;

    while (g_running) {
        FD_ZERO(&readfds);
        FD_SET(server_fd, &readfds);
        int max_fd = server_fd;

        if (!stdin_closed) {
            FD_SET(STDIN_FILENO, &readfds);
            if (STDIN_FILENO > max_fd) {
                max_fd = STDIN_FILENO;
            }
        }

        int activity = select(max_fd + 1, &readfds, NULL, NULL, NULL);
        if (activity < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("select() loi");
            break;
        }

        /* 1. Nhận dữ liệu từ Server (xử lý dính gói & phân mảnh qua stream_buffer) */
        if (FD_ISSET(server_fd, &readfds)) {
            char recv_tmp[1024];
            ssize_t n = recv(server_fd, recv_tmp, sizeof(recv_tmp), 0);
            if (n == 0) {
                printf("\r\033[K[HE THONG] Server da dong ket noi.\n");
                break;
            }
            if (n < 0) {
                if (errno != EINTR) {
                    perror("\r\033[Krecv() loi");
                    break;
                }
            } else {
                if (stream_push(&net_state, recv_tmp, (size_t)n) == STREAM_BUFFER_OVERFLOW) {
                    fprintf(stderr, "\r\033[K[LOI] Tran bo dem nhan du lieu tu Server.\n");
                    break;
                }

                char line[MAX_LINE_LENGTH];
                while (stream_pop_line(&net_state, line, sizeof(line)) == STREAM_OK) {
                    format_and_print_server_line(line, !stdin_closed);
                }
            }
        }

        /* 2. Đọc lệnh từ bàn phím (STDIN_FILENO) và tự động nối \r\n */
        if (!stdin_closed && FD_ISSET(STDIN_FILENO, &readfds)) {
            char input_buf[MAX_LINE_LENGTH - 4];
            if (fgets(input_buf, sizeof(input_buf), stdin) == NULL) {
                // Người dùng nhấn Ctrl+D hoặc kết thúc luồng pipe
                stdin_closed = true;
                const char *quit_cmd = "QUIT" PROTOCOL_DELIMITER;
                send_all(server_fd, quit_cmd, strlen(quit_cmd));
                continue;
            }

            // Loại bỏ ký tự xuống dòng '\r' và '\n' ở cuối chuỗi nhập
            size_t len = strlen(input_buf);
            while (len > 0 && (input_buf[len - 1] == '\n' || input_buf[len - 1] == '\r')) {
                input_buf[--len] = '\0';
            }

            if (len == 0) {
                printf("> ");
                fflush(stdout);
                continue;
            }

            if (strcmp(input_buf, "HELP") == 0 || strcmp(input_buf, "/help") == 0) {
                print_help_menu();
                printf("> ");
                fflush(stdout);
                continue;
            }

            // Tự động gắn ký tự kết thúc giao thức \r\n trước khi gửi
            char packet[MAX_LINE_LENGTH];
            int pkt_len = snprintf(packet, sizeof(packet), "%s%s", input_buf, PROTOCOL_DELIMITER);
            if (pkt_len < 0 || (size_t)pkt_len >= sizeof(packet)) {
                printf("[LOI] Cau lenh qua dai!\n> ");
                fflush(stdout);
                continue;
            }

            if (!send_all(server_fd, packet, (size_t)pkt_len)) {
                printf("[LOI] Khong the gui lenh toi Server.\n");
                break;
            }

            printf("> ");
            fflush(stdout);
        }
    }

    close(server_fd);
    printf("Da thoat Client CLI.\n");
    return EXIT_SUCCESS;
}