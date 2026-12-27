#include "protocol_parser.h"
#include "protocol.h"
#include "stream_buffer.h"
#include "logger.h"
#include "auth.h"
#include "auction.h"
#include "room.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <limits.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>

/* Biến cờ toàn cục điều khiển vòng lặp chính khi nhận tín hiệu dừng (Ctrl+C) */
static volatile sig_atomic_t g_running = 1;

/* Mảng quản lý toàn bộ phiên kết nối của các Client */
static ClientSession g_sessions[MAX_CLIENTS];

_Static_assert(ROOM_MAX_ROOMS == MAX_ROOMS, "Room capacities must match");

static void handle_signal(int sig) {
    (void)sig;
    g_running = 0;
}

/**
 * Khởi tạo mảng quản lý ClientSession về trạng thái rỗng ban đầu
 */
static void init_sessions(void) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        g_sessions[i].socket_fd = -1;
        g_sessions[i].ip_addr[0] = '\0';
        g_sessions[i].port = 0;
        g_sessions[i].is_authenticated = false;
        g_sessions[i].username[0] = '\0';
        g_sessions[i].current_room_id = -1;
        g_sessions[i].connected_at = 0;
        g_sessions[i].last_active_at = 0;
        stream_buffer_init(&g_sessions[i]);
    }
}

/**
 * Gửi chuỗi phản hồi hoàn chỉnh (đã kèm \r\n) xuống một socket client
 */
static void send_raw(int socket_fd, const char *msg) {
    if (socket_fd < 0 || msg == NULL) {
        return;
    }
    size_t total_len = strlen(msg);
    size_t sent = 0;
    while (sent < total_len) {
        ssize_t n = send(socket_fd, msg + sent, total_len - sent, MSG_DONTWAIT);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            // A stalled peer must not block the auction clock or receive a broken frame.
            shutdown(socket_fd, SHUT_RDWR);
            break;
        }
        sent += (size_t)n;
    }
}

/**
 * Gửi thông báo đẩy (NOTIFY|...) tới tất cả thành viên đang ở trong phòng `room_id`.
 * @param exclude_index Truyền chỉ số slot client cần bỏ qua (hoặc -1 để gửi cho tất cả).
 */
static void broadcast_to_room(int room_id, const char *msg, int exclude_index) {
    if (room_id <= 0 || msg == NULL) {
        return;
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (i == exclude_index) {
            continue;
        }
        if (g_sessions[i].socket_fd >= 0 &&
            g_sessions[i].is_authenticated &&
            g_sessions[i].current_room_id == room_id) {
            send_raw(g_sessions[i].socket_fd, msg);
        }
    }
}

/**
 * Gửi phản hồi lỗi chuẩn hóa ERR|code|message\r\n cho một client
 */
static void send_error(int socket_fd, StatusCode code, const char *message) {
    char response[MAX_LINE_LENGTH];
    snprintf(response, sizeof(response), "%s|%d|%s%s",
             RESP_ERR, code, message, PROTOCOL_DELIMITER);
    send_raw(socket_fd, response);
}

/**
 * Đọc số nguyên và kiểm tra giới hạn kiểu int.
 */
static bool parse_int(const char *str, int *out_val) {
    if (str == NULL || str[0] == '\0' || out_val == NULL) {
        return false;
    }
    char *endptr = NULL;
    errno = 0;
    long val = strtol(str, &endptr, 10);
    if (errno != 0 || *endptr != '\0' || val < INT_MIN || val > INT_MAX) {
        return false;
    }
    *out_val = (int)val;
    return true;
}

/**
 * Chuyển đổi chuỗi sang số nguyên dài long an toàn
 */
static bool parse_long(const char *str, long *out_val) {
    if (str == NULL || str[0] == '\0' || out_val == NULL) {
        return false;
    }
    char *endptr = NULL;
    errno = 0;
    long val = strtol(str, &endptr, 10);
    if (errno != 0 || *endptr != '\0') {
        return false;
    }
    *out_val = val;
    return true;
}

/**
 * Ngắt kết nối, thông báo rời phòng (nếu đang trong phòng), ghi log và giải phóng slot
 */
static void disconnect_client(int index, const char *reason) {
    if (index < 0 || index >= MAX_CLIENTS || g_sessions[index].socket_fd < 0) {
        return;
    }

    ClientSession *session = &g_sessions[index];

    if (session->is_authenticated && session->current_room_id > 0) {
        int old_room = session->current_room_id;
        room_leave(session);

        char notify_msg[256];
        snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%s%s",
                 RESP_NOTIFY, EVENT_USER_LEFT, session->username, PROTOCOL_DELIMITER);
        broadcast_to_room(old_room, notify_msg, index);
    }

    printf("[Server] Client %s:%d (fd=%d, user=%s) disconnected: %s\n",
           session->ip_addr,
           session->port,
           session->socket_fd,
           session->is_authenticated ? session->username : "GUEST",
           reason);

    log_activity(session->ip_addr,
                 session->is_authenticated ? session->username : "GUEST",
                 "DISCONNECT",
                 reason);

    close(session->socket_fd);

    session->socket_fd = -1;
    session->ip_addr[0] = '\0';
    session->port = 0;
    session->is_authenticated = false;
    session->username[0] = '\0';
    session->current_room_id = -1;
    stream_buffer_init(session);
}

/**
 * Chấp nhận kết nối mới từ listener_fd và gán vào một slot ClientSession trống
 */
static void accept_new_client(int listener_fd) {
    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);
    int new_fd = accept(listener_fd, (struct sockaddr *)&client_addr, &addr_len);
    if (new_fd < 0) {
        if (errno != EINTR) {
            perror("accept() failed");
        }
        return;
    }

    char ip_str[MAX_IP_LEN] = "UNKNOWN";
    inet_ntop(AF_INET, &client_addr.sin_addr, ip_str, sizeof(ip_str));
    int client_port = ntohs(client_addr.sin_port);

    int free_idx = -1;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_sessions[i].socket_fd == -1) {
            free_idx = i;
            break;
        }
    }

    if (free_idx == -1 || new_fd >= FD_SETSIZE) {
        send_error(new_fd, ERR_SERVER_FULL, "Server is full");
        log_activity(ip_str, "GUEST", "CONNECT", "ERR_SERVER_FULL");
        close(new_fd);
        return;
    }

    ClientSession *session = &g_sessions[free_idx];
    session->socket_fd = new_fd;
    strncpy(session->ip_addr, ip_str, sizeof(session->ip_addr) - 1);
    session->ip_addr[sizeof(session->ip_addr) - 1] = '\0';
    session->port = client_port;
    session->is_authenticated = false;
    session->username[0] = '\0';
    session->current_room_id = -1;
    session->connected_at = time(NULL);
    session->last_active_at = session->connected_at;
    stream_buffer_init(session);

    printf("[Server] New connection from %s:%d (fd=%d, slot=%d)\n",
           session->ip_addr, session->port, new_fd, free_idx);
    log_activity(session->ip_addr, "GUEST", "CONNECT", "SUCCESS");

    char welcome[128];
    snprintf(welcome, sizeof(welcome), "%s|%d|Connected to Online Auction Server%s",
             RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
    send_raw(new_fd, welcome);
}

/**
 * Bộ điều phối (Router) xử lý từng câu lệnh hoàn chỉnh đã tách bỏ \r\n
 */
static void dispatch_command(int index, const char *line, bool fast_timer) {
    ClientSession *session = &g_sessions[index];
    char response[8192];
    char notify_msg[MAX_LINE_LENGTH];

    char line_copy[MAX_LINE_LENGTH];
    strcpy(line_copy, line);  // bounded by stream_pop_line
    ProtocolMessage parsed;
    ProtocolParseStatus result = protocol_parse(line_copy, &parsed);
    if (result != PROTOCOL_PARSE_OK) {
        bool unknown = result == PROTOCOL_PARSE_UNKNOWN_COMMAND;
        log_activity(session->ip_addr, session->username, "PARSE", unknown ? "UNKNOWN" : "INVALID");
        send_error(session->socket_fd, unknown ? ERR_UNKNOWN_COMMAND : ERR_BAD_REQUEST,
                   unknown ? "Unknown command" : "Invalid command syntax");
        return;
    }
    const char *cmd = parsed.command;
    int argc = (int)parsed.arg_count + 1;
    char *fields[MAX_ARGS + 1] = {parsed.command};
    for (int i = 1; i < argc; i++) fields[i] = parsed.args[i - 1];

    /* ---------------------------------------------------------------------
     * 1. TIỆN ÍCH KẾT NỐI: PING / QUIT
     * --------------------------------------------------------------------- */
    if (strcmp(cmd, CMD_PING) == 0) {
        snprintf(response, sizeof(response), "%s|%d|PONG%s",
                 RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        return;
    }

    if (strcmp(cmd, "QUIT") == 0) {
        snprintf(response, sizeof(response), "%s|%d|Goodbye%s",
                 RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        disconnect_client(index, "CLIENT_QUIT");
        return;
    }

    /* ---------------------------------------------------------------------
     * 2. QUẢN LÝ TÀI KHOẢN & PHIÊN: REGISTER / LOGIN / LOGOUT
     * --------------------------------------------------------------------- */
    if (strcmp(cmd, CMD_REGISTER) == 0) {
        if (argc != 3 || strchr(fields[2], FIELD_SEPARATOR_CHAR) != NULL) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: REGISTER|username|password");
            return;
        }

        StatusCode st = auth_register(fields[1], fields[2]);
        if (st == STATUS_CREATED) {
            log_activity(session->ip_addr, fields[1], "REGISTER", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|Registered user %s%s",
                     RESP_OK, STATUS_CREATED, fields[1], PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
        } else if (st == ERR_USER_ALREADY_EXISTS) {
            log_activity(session->ip_addr, fields[1], "REGISTER", "ERR_USER_ALREADY_EXISTS");
            send_error(session->socket_fd, st, "Username already exists");
        } else {
            log_activity(session->ip_addr, fields[1], "REGISTER", "ERR_BAD_REQUEST");
            send_error(session->socket_fd, st, "Invalid registration data");
        }
        return;
    }

    if (strcmp(cmd, CMD_LOGIN) == 0) {
        if (argc != 3 || strchr(fields[2], FIELD_SEPARATOR_CHAR) != NULL) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: LOGIN|username|password");
            return;
        }

        StatusCode st = auth_login(session, g_sessions, MAX_CLIENTS, fields[1], fields[2]);
        if (st == STATUS_SUCCESS) {
            log_activity(session->ip_addr, session->username, "LOGIN", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|Welcome %s%s",
                     RESP_OK, STATUS_SUCCESS, session->username, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
        } else if (st == ERR_ALREADY_LOGGED_IN) {
            log_activity(session->ip_addr, fields[1], "LOGIN", "ERR_ALREADY_LOGGED_IN");
            send_error(session->socket_fd, st, "Account already logged in");
        } else {
            log_activity(session->ip_addr, fields[1], "LOGIN", "ERR_INVALID_CREDENTIALS");
            send_error(session->socket_fd, st, "Invalid username or password");
        }
        return;
    }

    if (strcmp(cmd, CMD_LOGOUT) == 0) {
        char prev_user[MAX_USERNAME_LEN];
        strncpy(prev_user, session->username, sizeof(prev_user));
        int prev_room = session->current_room_id;

        if (prev_room > 0) room_leave(session);
        StatusCode st = auth_logout(session);
        if (st == STATUS_SUCCESS) {
            if (prev_room > 0) {
                snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%s%s",
                         RESP_NOTIFY, EVENT_USER_LEFT, prev_user, PROTOCOL_DELIMITER);
                broadcast_to_room(prev_room, notify_msg, index);
            }
            log_activity(session->ip_addr, prev_user, "LOGOUT", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|Logged out%s",
                     RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
        } else {
            log_activity(session->ip_addr, "GUEST", "LOGOUT", "ERR_UNAUTHORIZED");
            send_error(session->socket_fd, ERR_UNAUTHORIZED, "Not logged in");
        }
        return;
    }

    /* ---------------------------------------------------------------------
     * 3. QUẢN LÝ PHÒNG ĐẤU GIÁ: CREATE_ROOM / LIST_ROOMS / JOIN_ROOM / LEAVE_ROOM
     * --------------------------------------------------------------------- */
    if (strcmp(cmd, CMD_CREATE_ROOM) == 0) {
        if (!session->is_authenticated) {
            send_error(session->socket_fd, ERR_UNAUTHORIZED, "Please login first");
            return;
        }
        if (argc != 2 || fields[1][0] == '\0' || strchr(fields[1], ';') != NULL) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: CREATE_ROOM|room_name");
            return;
        }

        int new_id = 0;
        StatusCode st = room_create(session->username, fields[1], &new_id);
        if (st == STATUS_CREATED) st = auction_register_room(new_id, fields[1], session->username);
        if (st == STATUS_CREATED) {
            log_activity(session->ip_addr, session->username, "CREATE_ROOM", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|%d|Room created: %s%s",
                     RESP_OK, STATUS_CREATED, new_id, fields[1], PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
        } else {
            log_activity(session->ip_addr, session->username, "CREATE_ROOM", "ERR");
            send_error(session->socket_fd, st, "Failed to create room");
        }
        return;
    }

    if (strcmp(cmd, CMD_LIST_ROOMS) == 0) {
        if (argc != 1) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: LIST_ROOMS");
            return;
        }
        if (!session->is_authenticated) {
            log_activity(session->ip_addr, "GUEST", "LIST_ROOMS", "ERR_UNAUTHORIZED");
            send_error(session->socket_fd, ERR_UNAUTHORIZED, "Please login first");
            return;
        }

        char rooms_buf[sizeof(response) - 32] = {0};
        size_t offset = 0;
        int found_rooms = 0;
        bool response_too_large = false;

        for (int r_id = 1; r_id <= ROOM_MAX_ROOMS; r_id++) {
            const RoomEntry *room = room_get(r_id);
            if (room == NULL) {
                continue;
            }

            int w = snprintf(rooms_buf + offset, sizeof(rooms_buf) - offset,
                             "%s%d:%s:%s:%zu",
                             (found_rooms > 0) ? ";" : "",
                             room->id, room->name, room->owner, room_member_count(r_id));
            if (w < 0 || (size_t)w >= sizeof(rooms_buf) - offset) {
                response_too_large = true;
                break;
            }
            offset += (size_t)w;
            found_rooms++;
        }

        if (response_too_large) {
            log_activity(session->ip_addr, session->username, "LIST_ROOMS", "ERR_RESPONSE_TOO_LARGE");
            send_error(session->socket_fd, ERR_INTERNAL_ERROR,
                       "Room list exceeds the maximum response size");
            return;
        }

        if (found_rooms == 0) {
            snprintf(response, sizeof(response), "%s|%d|EMPTY%s",
                     RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
        } else {
            snprintf(response, sizeof(response), "%s|%d|%s%s",
                     RESP_OK, STATUS_SUCCESS, rooms_buf, PROTOCOL_DELIMITER);
        }
        log_activity(session->ip_addr, session->username, "LIST_ROOMS", "SUCCESS");
        send_raw(session->socket_fd, response);
        return;
    }

    if (strcmp(cmd, CMD_JOIN_ROOM) == 0) {
        if (!session->is_authenticated) {
            send_error(session->socket_fd, ERR_UNAUTHORIZED, "Please login first");
            return;
        }
        int room_id = 0;
        if (argc != 2 || !parse_int(fields[1], &room_id)) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: JOIN_ROOM|room_id");
            return;
        }
        StatusCode st = room_join(session, room_id);
        if (st != STATUS_SUCCESS) {
            send_error(session->socket_fd, st, "Unable to join room");
            return;
        }
        log_activity(session->ip_addr, session->username, "JOIN_ROOM", "SUCCESS");

        snprintf(response, sizeof(response), "%s|%d|Joined room %d%s",
                 RESP_OK, STATUS_SUCCESS, room_id, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);

        snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%s%s",
                 RESP_NOTIFY, EVENT_USER_JOINED, session->username, PROTOCOL_DELIMITER);
        broadcast_to_room(room_id, notify_msg, index);
        return;
    }

    if (strcmp(cmd, CMD_LEAVE_ROOM) == 0) {
        if (!session->is_authenticated) {
            send_error(session->socket_fd, ERR_UNAUTHORIZED, "Please login first");
            return;
        }
        if (session->current_room_id <= 0) {
            send_error(session->socket_fd, ERR_NOT_IN_ROOM, "Not in any room");
            return;
        }

        int old_room = session->current_room_id;
        room_leave(session);
        log_activity(session->ip_addr, session->username, "LEAVE_ROOM", "SUCCESS");

        snprintf(response, sizeof(response), "%s|%d|Left room %d%s",
                 RESP_OK, STATUS_SUCCESS, old_room, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);

        snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%s%s",
                 RESP_NOTIFY, EVENT_USER_LEFT, session->username, PROTOCOL_DELIMITER);
        broadcast_to_room(old_room, notify_msg, index);
        return;
    }

    /* ---------------------------------------------------------------------
     * 4. QUẢN LÝ VẬT PHẨM: ADD_ITEM / DEL_ITEM / LIST_ITEMS
     * --------------------------------------------------------------------- */
    if (strcmp(cmd, CMD_ADD_ITEM) == 0) {
        int room_id = 0;
        long start_price = 0;
        long buy_now_price = 0;

        if ((argc != 5 && argc != 6) ||
            !parse_int(fields[1], &room_id) ||
            !parse_long(fields[3], &start_price) ||
            !parse_long(fields[4], &buy_now_price)) {
            send_error(session->socket_fd, ERR_BAD_REQUEST,
                       "Usage: ADD_ITEM|room_id|name|start_price|buy_now_price|desc");
            return;
        }

        const char *desc = (argc == 6) ? fields[5] : "";
        int new_item_id = 0;
        StatusCode st = auction_add_item(session, room_id, fields[2],
                                         start_price, buy_now_price, desc, &new_item_id);

        if (st == STATUS_CREATED) {
            log_activity(session->ip_addr, session->username, "ADD_ITEM", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|%d|Item added: %s%s",
                     RESP_OK, STATUS_CREATED, new_item_id, fields[2], PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);

            snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%d|%s|%ld|%ld|%s%s",
                     RESP_NOTIFY, EVENT_NEW_ITEM, new_item_id, fields[2],
                     start_price, buy_now_price, desc, PROTOCOL_DELIMITER);
            broadcast_to_room(room_id, notify_msg, index);
        } else {
            log_activity(session->ip_addr,
                         session->is_authenticated ? session->username : "GUEST",
                         "ADD_ITEM", "ERR");
            send_error(session->socket_fd, st, "Failed to add item");
        }
        return;
    }

    if (strcmp(cmd, CMD_DEL_ITEM) == 0) {
        int room_id = 0;
        int item_id = 0;
        if (argc != 3 || !parse_int(fields[1], &room_id) || !parse_int(fields[2], &item_id)) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: DEL_ITEM|room_id|item_id");
            return;
        }

        StatusCode st = auction_del_item(session, room_id, item_id);
        if (st == STATUS_SUCCESS) {
            log_activity(session->ip_addr, session->username, "DEL_ITEM", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|Item %d deleted%s",
                     RESP_OK, STATUS_SUCCESS, item_id, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
        } else {
            log_activity(session->ip_addr,
                         session->is_authenticated ? session->username : "GUEST",
                         "DEL_ITEM", "ERR");
            send_error(session->socket_fd, st, "Failed to delete item");
        }
        return;
    }

    if (strcmp(cmd, CMD_GET_ITEM) == 0) {
        int room_id, item_id;
        if (!parse_int(fields[1], &room_id) || !parse_int(fields[2], &item_id) ||
            (argc == 4 && strcmp(fields[3], "TIME") != 0)) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: GET_ITEM|room_id|item_id[|TIME]");
            return;
        }
        AuctionItem item;
        StatusCode st = auction_get_item(session, room_id, item_id, &item);
        log_activity(session->ip_addr, session->username, cmd, st == STATUS_SUCCESS ? "SUCCESS" : "ERR");
        if (st != STATUS_SUCCESS) {
            send_error(session->socket_fd, st, "Failed to get item");
            return;
        }
        // Optional snapshot: seconds until close and number of warnings already sent.
        char timing[64] = "";
        if (argc == 4) {
            int interval = fast_timer ? FAST_WARN_INTERVAL : DEFAULT_WARN_INTERVAL;
            int wait = fast_timer ? FAST_BID_TIMEOUT_SEC : DEFAULT_BID_TIMEOUT_SEC;
            time_t base = item.warning_count ? item.last_warning_time : item.last_bid_time + wait;
            time_t end = base + (MAX_WARNING_COUNT - item.warning_count) * interval
                              + (item.warning_count ? interval : 0);
            time_t now = time(NULL);
            long remaining = item.status == ITEM_ACTIVE && end > now ? (long)(end - now) : 0;
            snprintf(timing, sizeof(timing), "|%ld|%d", remaining, item.warning_count);
        }
        snprintf(response, sizeof(response), "%s|%d|%d|%s|%ld|%ld|%ld|%s|%s|%s%s%s",
                 RESP_OK, st, item.item_id, item.name, item.start_price, item.current_price,
                 item.buy_now_price, auction_item_status_str(item.status),
                 item.highest_bidder[0] ? item.highest_bidder : "NONE",
                 item.description, timing, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        return;
    }

    if (strcmp(cmd, CMD_LIST_ITEMS) == 0) {
        int room_id = 0;
        if (argc != 2 || !parse_int(fields[1], &room_id)) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: LIST_ITEMS|room_id");
            return;
        }

        char items_buf[sizeof(response) - 32];
        StatusCode st = auction_list_items(session, room_id, items_buf, sizeof(items_buf));
        log_activity(session->ip_addr, session->username, cmd, st == STATUS_SUCCESS ? "SUCCESS" : "ERR");
        if (st == STATUS_SUCCESS) {
            snprintf(response, sizeof(response), "%s|%d|%s%s",
                     RESP_OK, STATUS_SUCCESS, items_buf, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
        } else {
            send_error(session->socket_fd, st, "Failed to list items");
        }
        return;
    }

    /* ---------------------------------------------------------------------
     * 5. ĐẤU GIÁ & MUA NGAY: START_AUCTION / BID / BUY_NOW
     * --------------------------------------------------------------------- */
    if (strcmp(cmd, CMD_START_AUCTION) == 0) {
        int room_id = 0;
        if (argc != 2 || !parse_int(fields[1], &room_id)) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: START_AUCTION|room_id");
            return;
        }

        AuctionItem started;
        StatusCode st = auction_start(session, room_id, &started);
        if (st == STATUS_SUCCESS) {
            log_activity(session->ip_addr, session->username, "START_AUCTION", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|%d|Auction started: %s%s",
                     RESP_OK, STATUS_SUCCESS, started.item_id, started.name, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);

            snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%d|%s|%ld|%ld|%s%s",
                     RESP_NOTIFY, EVENT_NEW_ITEM, started.item_id, started.name,
                     started.start_price, started.buy_now_price, started.description,
                     PROTOCOL_DELIMITER);
            broadcast_to_room(room_id, notify_msg, -1);
        } else {
            log_activity(session->ip_addr,
                         session->is_authenticated ? session->username : "GUEST",
                         "START_AUCTION", "ERR");
            send_error(session->socket_fd, st, "Failed to start auction");
        }
        return;
    }

    if (strcmp(cmd, CMD_BID) == 0) {
        int room_id = 0;
        int item_id = 0;
        long amount = 0;

        if (argc != 4 ||
            !parse_int(fields[1], &room_id) ||
            !parse_int(fields[2], &item_id) ||
            !parse_long(fields[3], &amount)) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: BID|room_id|item_id|amount");
            return;
        }

        AuctionItem updated;
        StatusCode st = auction_bid(session, room_id, item_id, amount, &updated);
        char details[128];
        snprintf(details, sizeof(details), "%s code=%d room=%d item=%d price=%ld",
                 st == STATUS_SUCCESS ? "SUCCESS" : "ERR", st, room_id, item_id,
                 amount);
        log_activity(session->ip_addr, session->username, cmd, details);
        if (st == STATUS_SUCCESS) {
            snprintf(response, sizeof(response), "%s|%d|%d|%ld|Bid accepted%s",
                     RESP_OK, STATUS_SUCCESS, updated.item_id, updated.current_price,
                     PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);

            snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%d|%s|%ld%s",
                     RESP_NOTIFY, EVENT_NEW_BID, updated.item_id,
                     session->username, updated.current_price, PROTOCOL_DELIMITER);
            broadcast_to_room(room_id, notify_msg, -1);
        } else {
            send_error(session->socket_fd, st, "Bid rejected");
        }
        return;
    }

    if (strcmp(cmd, CMD_BUY_NOW) == 0) {
        int room_id = 0;
        int item_id = 0;
        if (argc != 3 || !parse_int(fields[1], &room_id) || !parse_int(fields[2], &item_id)) {
            send_error(session->socket_fd, ERR_BAD_REQUEST, "Usage: BUY_NOW|room_id|item_id");
            return;
        }

        AuctionItem sold;
        AuctionItem next_item;
        bool has_next = false;
        StatusCode st = auction_buy_now(session, room_id, item_id, &sold, &next_item, &has_next);

        char details[128];
        snprintf(details, sizeof(details), "%s code=%d room=%d item=%d price=%ld",
                 st == STATUS_SUCCESS ? "SUCCESS" : "ERR", st, room_id, item_id,
                 st == STATUS_SUCCESS ? sold.current_price : 0L);
        log_activity(session->ip_addr, session->username, cmd, details);
        if (st == STATUS_SUCCESS) {
            snprintf(response, sizeof(response), "%s|%d|%d|%ld|Bought now successfully%s",
                     RESP_OK, STATUS_SUCCESS, sold.item_id, sold.current_price, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);

            snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%d|%s|%ld|BUY_NOW%s",
                     RESP_NOTIFY, EVENT_ITEM_SOLD, sold.item_id,
                     sold.highest_bidder, sold.current_price, PROTOCOL_DELIMITER);
            broadcast_to_room(room_id, notify_msg, -1);

            if (has_next) {
                snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%d|%s|%ld|%ld|%s%s",
                         RESP_NOTIFY, EVENT_NEW_ITEM, next_item.item_id, next_item.name,
                         next_item.start_price, next_item.buy_now_price, next_item.description,
                         PROTOCOL_DELIMITER);
                broadcast_to_room(room_id, notify_msg, -1);
            }
        } else {
            send_error(session->socket_fd, st, "Buy now rejected");
        }
        return;
    }

}

static void handle_client_io(int index, bool fast_timer) {
    ClientSession *session = &g_sessions[index];
    char recv_tmp[1024];

    ssize_t bytes_read = recv(session->socket_fd, recv_tmp, sizeof(recv_tmp), 0);
    if (bytes_read == 0) {
        disconnect_client(index, "EOF_CLOSED_BY_PEER");
        return;
    }
    if (bytes_read < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            return;
        }
        disconnect_client(index, "RECV_ERROR");
        return;
    }

    if (memchr(recv_tmp, 0, (size_t)bytes_read)) {
        send_error(session->socket_fd, ERR_BAD_REQUEST, "Binary input");
        disconnect_client(index, "INVALID_INPUT");
        return;
    }
    StreamStatus push_st = stream_push(session, recv_tmp, (size_t)bytes_read);
    if (push_st == STREAM_BUFFER_OVERFLOW) {
        send_error(session->socket_fd, ERR_LINE_TOO_LONG, "Receive buffer overflow");
        disconnect_client(index, "BUFFER_OVERFLOW");
        return;
    }

    char line[MAX_LINE_LENGTH];
    while (session->socket_fd >= 0) {
        StreamStatus pop_st = stream_pop_line(session, line, sizeof(line));
        if (pop_st == STREAM_OK) {
            session->last_active_at = time(NULL);
            dispatch_command(index, line, fast_timer);
        } else if (pop_st == STREAM_NEED_MORE_DATA) {
            break;
        } else if (pop_st == STREAM_LINE_TOO_LONG) {
            send_error(session->socket_fd, ERR_LINE_TOO_LONG, "Command line exceeds max length");
            disconnect_client(index, "LINE_TOO_LONG");
            break;
        } else {
            break;
        }
    }
}

/**
 * Kiểm tra bộ đếm thời gian đấu giá (3 phút + cảnh báo 3 lần) mỗi chu kỳ select()
 * và broadcast NOTIFY|COUNTDOWN hoặc NOTIFY|ITEM_SOLD tới toàn bộ phòng.
 */
static void on_timer_tick(bool fast_timer) {
    AuctionTimerEvent events[MAX_ROOMS];
    int count = auction_check_timers(fast_timer, events, MAX_ROOMS);

    char notify_msg[MAX_LINE_LENGTH];
    for (int i = 0; i < count; i++) {
        AuctionTimerEvent *ev = &events[i];
        const char *leader = (ev->item.highest_bidder[0] != '\0')
                             ? ev->item.highest_bidder
                             : "NONE";

        if (ev->type == TIMER_EVENT_COUNTDOWN) {
            snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%d|%d|%ld|%s%s",
                     RESP_NOTIFY, EVENT_COUNTDOWN, ev->warning_attempt,
                     ev->item.item_id, ev->item.current_price, leader,
                     PROTOCOL_DELIMITER);
            broadcast_to_room(ev->room_id, notify_msg, -1);

            log_activity("SYSTEM", leader, "COUNTDOWN", "NOTIFY_SENT");
        } else if (ev->type == TIMER_EVENT_ITEM_SOLD || ev->type == TIMER_EVENT_ITEM_UNSOLD) {
            const char *event = ev->type == TIMER_EVENT_ITEM_SOLD ? EVENT_ITEM_SOLD : EVENT_ITEM_UNSOLD;
            snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%d|%s|%ld|TIMEOUT%s",
                     RESP_NOTIFY, event, ev->item.item_id,
                     leader, ev->item.current_price, PROTOCOL_DELIMITER);
            broadcast_to_room(ev->room_id, notify_msg, -1);

            char details[128];
            snprintf(details, sizeof(details), "TIMEOUT room=%d item=%d price=%ld",
                     ev->room_id, ev->item.item_id, ev->item.current_price);
            log_activity("SYSTEM", leader, event, details);

            if (ev->has_next_item) {
                snprintf(notify_msg, sizeof(notify_msg), "%s|%s|%d|%s|%ld|%ld|%s%s",
                         RESP_NOTIFY, EVENT_NEW_ITEM, ev->next_item.item_id,
                         ev->next_item.name, ev->next_item.start_price,
                         ev->next_item.buy_now_price, ev->next_item.description,
                         PROTOCOL_DELIMITER);
                broadcast_to_room(ev->room_id, notify_msg, -1);
            }
        }
    }
}

int main(int argc, char *argv[]) {
    int port = DEFAULT_PORT;
    bool fast_timer = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--fast-timer") == 0) {
            fast_timer = true;
        } else {
            int parsed_port = atoi(argv[i]);
            if (parsed_port > 0 && parsed_port <= 65535) {
                port = parsed_port;
            }
        }
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    int listener_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listener_fd >= FD_SETSIZE) {
        close(listener_fd);
        return EXIT_FAILURE;
    }
    if (listener_fd < 0) {
        perror("socket() failed");
        return EXIT_FAILURE;
    }

    int opt = 1;
    setsockopt(listener_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons((uint16_t)port);

    if (bind(listener_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("bind() failed");
        close(listener_fd);
        return EXIT_FAILURE;
    }

    if (listen(listener_fd, SOMAXCONN) < 0) {
        perror("listen() failed");
        close(listener_fd);
        return EXIT_FAILURE;
    }

    init_sessions();
    room_manager_init();
    auction_init();

    printf("=== Online Auction Server listening on port %d (fast_timer=%s) ===\n",
           port, fast_timer ? "ON" : "OFF");
    log_activity("SYSTEM", "SERVER", "START", "SUCCESS");

    fd_set readfds;
    while (g_running) {
        FD_ZERO(&readfds);
        FD_SET(listener_fd, &readfds);
        int max_fd = listener_fd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            int fd = g_sessions[i].socket_fd;
            if (fd >= 0) {
                FD_SET(fd, &readfds);
                if (fd > max_fd) {
                    max_fd = fd;
                }
            }
        }

        struct timeval timeout;
        timeout.tv_sec = 1;
        timeout.tv_usec = 0;

        int activity = select(max_fd + 1, &readfds, NULL, NULL, &timeout);
        if (activity < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("select() error");
            break;
        }

        if (activity > 0 && FD_ISSET(listener_fd, &readfds)) {
            accept_new_client(listener_fd);
        }

        if (activity > 0) {
            for (int i = 0; i < MAX_CLIENTS; i++) {
                int fd = g_sessions[i].socket_fd;
                if (fd >= 0 && FD_ISSET(fd, &readfds)) {
                    handle_client_io(i, fast_timer);
                }
            }
        }

        on_timer_tick(fast_timer);
    }

    printf("\n[Server] Shutting down...\n");
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_sessions[i].socket_fd >= 0) {
            disconnect_client(i, "SERVER_SHUTDOWN");
        }
    }
    close(listener_fd);
    log_activity("SYSTEM", "SERVER", "STOP", "SUCCESS");

    return EXIT_SUCCESS;
}
