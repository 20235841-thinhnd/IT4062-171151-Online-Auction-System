#include "protocol.h"
#include "stream_buffer.h"
#include "logger.h"
#include "auth.h"
#include "room.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <limits.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>

/* Biến cờ toàn cục điều khiển vòng lặp chính khi nhận tín hiệu dừng (Ctrl+C) */
static volatile sig_atomic_t g_running = 1;

/* Mảng quản lý toàn bộ phiên kết nối của các Client */
static ClientSession g_sessions[MAX_CLIENTS];
static void send_raw(int socket_fd, const char *msg);

static void broadcast_room(int room_id, const char *message) {
    for (int i = 0; i < MAX_CLIENTS; ++i)
        if (g_sessions[i].socket_fd >= 0 && g_sessions[i].is_authenticated &&
            g_sessions[i].current_room_id == room_id)
            send_raw(g_sessions[i].socket_fd, message);
}

static void leave_room(ClientSession *session) {
    if (!session || session->current_room_id < 0) return;
    int id = session->current_room_id;
    char event[MAX_LINE_LENGTH];
    snprintf(event, sizeof(event), "%s|%s|%s%s", RESP_NOTIFY, EVENT_USER_LEFT,
             session->username, PROTOCOL_DELIMITER);
    broadcast_room(id, event);
    session->current_room_id = -1;
}

static int split_fields(char *line, char *fields[], int capacity) {
    int n = 0;
    char *p = line;
    while (n < capacity) {
        fields[n++] = p;
        char *sep = strchr(p, FIELD_SEPARATOR_CHAR);
        if (!sep) return n;
        *sep = '\0';
        p = sep + 1;
    }
    return strchr(p, FIELD_SEPARATOR_CHAR) ? capacity + 1 : n;
}

static bool parse_positive_long(const char *s, long *out) {
    if (!s || !*s) return false;
    char *end = NULL;
    errno = 0;
    long value = strtol(s, &end, 10);
    if (errno || *end || value <= 0) return false;
    *out = value;
    return true;
}

static bool parse_positive_id(const char *s, int *out) {
    long value;
    if (!parse_positive_long(s, &value) || value > INT_MAX) return false;
    *out = (int)value;
    return true;
}

static bool is_protocol_text(const char *s) {
    if (!s) return false;
    for (; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c < 32 || c == 127 || c == FIELD_SEPARATOR_CHAR) return false;
    }
    return true;
}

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
 * Gửi chuỗi phản hồi hoàn chỉnh (đã kèm \r\n) xuống socket client
 */
static void send_raw(int socket_fd, const char *msg) {
    if (socket_fd < 0 || msg == NULL) {
        return;
    }
    size_t total_len = strlen(msg);
    size_t sent = 0;
    while (sent < total_len) {
        ssize_t n = send(socket_fd, msg + sent, total_len - sent, 0);
        if (n <= 0) {
            break;
        }
        sent += (size_t)n;
    }
}

/**
 * Ngắt kết nối, ghi log và giải phóng slot phiên làm việc của client
 */
static void disconnect_client(int index, const char *reason) {
    if (index < 0 || index >= MAX_CLIENTS || g_sessions[index].socket_fd < 0) {
        return;
    }

    ClientSession *session = &g_sessions[index];
    leave_room(session);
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

    // Tìm slot trống trong mảng g_sessions
    int free_idx = -1;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_sessions[i].socket_fd == -1) {
            free_idx = i;
            break;
        }
    }

    // Nếu đạt giới hạn MAX_CLIENTS -> Từ chối kết nối lịch sự
    if (free_idx == -1) {
        char err_msg[128];
        snprintf(err_msg, sizeof(err_msg), "%s|%d|Server is full%s",
                 RESP_ERR, ERR_SERVER_FULL, PROTOCOL_DELIMITER);
        send_raw(new_fd, err_msg);
        log_activity(ip_str, "GUEST", "CONNECT", "ERR_SERVER_FULL");
        close(new_fd);
        return;
    }

    // Khởi tạo phiên mới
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
static void dispatch_command(int index, const char *line) {
    ClientSession *session = &g_sessions[index];
    char response[MAX_LINE_LENGTH];

    if (line[0] == '\0') {
        return;
    }

    // 1. Lệnh PING
    if (strcmp(line, CMD_PING) == 0) {
        snprintf(response, sizeof(response), "%s|%d|PONG%s",
                 RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        return;
    }

    if (strncmp(line, "CREATE_ROOM|", 12) == 0) {
        if (!session->is_authenticated) goto unauthorized;
        const char *name = line + 12;
        if (!*name || strlen(name) >= MAX_ROOM_NAME_LEN || !is_protocol_text(name)) goto bad_request;
        AuctionRoom *r = room_create(name, session->username);
        if (!r) { snprintf(response, sizeof(response), "%s|%d|Room limit reached%s", RESP_ERR, ERR_INTERNAL_ERROR, PROTOCOL_DELIMITER); }
        else snprintf(response, sizeof(response), "%s|%d|%d|%s%s", RESP_OK, STATUS_CREATED, r->id, r->name, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response); return;
    }

    if (strcmp(line, CMD_LIST_ROOMS) == 0) {
        size_t used = 0;
        used += (size_t)snprintf(response + used, sizeof(response) - used, "%s|%d", RESP_OK, STATUS_SUCCESS);
        for (int i = 0; i < MAX_ROOMS && used + 32 < sizeof(response); ++i) {
            AuctionRoom *r = room_at(i);
            if (r) {
                int n = snprintf(response + used, sizeof(response) - used, "|%d,%s,%s", r->id, r->name, r->owner);
                if (n < 0 || (size_t)n >= sizeof(response) - used) break;
                used += (size_t)n;
            }
        }
        snprintf(response + used, sizeof(response) - used, "%s", PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response); return;
    }

    if (strncmp(line, "JOIN_ROOM|", 10) == 0) {
        if (!session->is_authenticated) goto unauthorized;
        int id;
        if (!parse_positive_id(line + 10, &id) || strchr(line + 10, '|')) goto bad_request;
        AuctionRoom *r = room_find(id);
        if (!r) { snprintf(response, sizeof(response), "%s|%d|Room not found%s", RESP_ERR, ERR_ROOM_NOT_FOUND, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        if (session->current_room_id >= 0) { snprintf(response, sizeof(response), "%s|%d|Already in a room%s", RESP_ERR, ERR_ALREADY_IN_ROOM, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        session->current_room_id = r->id;
        snprintf(response, sizeof(response), "%s|%d|Joined room %d%s", RESP_OK, STATUS_SUCCESS, r->id, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        snprintf(response, sizeof(response), "%s|%s|%s%s", RESP_NOTIFY, EVENT_USER_JOINED, session->username, PROTOCOL_DELIMITER);
        broadcast_room(r->id, response); return;
    }

    if (strcmp(line, CMD_LEAVE_ROOM) == 0) {
        if (!session->is_authenticated) goto unauthorized;
        if (session->current_room_id < 0) { snprintf(response, sizeof(response), "%s|%d|Not in a room%s", RESP_ERR, ERR_NOT_IN_ROOM, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        leave_room(session);
        snprintf(response, sizeof(response), "%s|%d|Left room%s", RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response); return;
    }

    if (strncmp(line, "ADD_ITEM|", 9) == 0) {
        char copy[MAX_LINE_LENGTH], *f[7];
        if (!session->is_authenticated) goto unauthorized;
        strncpy(copy, line, sizeof(copy)-1); copy[sizeof(copy)-1] = '\0';
        int n = split_fields(copy, f, 7);
        int rid;
        long start, buy;
        if (n != 6 || !parse_positive_id(f[1], &rid) || !*f[2] || strlen(f[2]) >= MAX_ITEM_NAME_LEN ||
            !is_protocol_text(f[2]) || !is_protocol_text(f[5]) ||
            !parse_positive_long(f[3], &start) || !parse_positive_long(f[4], &buy) || buy < start ||
            strlen(f[5]) >= MAX_ITEM_DESC_LEN) goto bad_request;
        AuctionRoom *r = room_find(rid);
        if (!r) { snprintf(response, sizeof(response), "%s|%d|Room not found%s", RESP_ERR, ERR_ROOM_NOT_FOUND, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        if (strcmp(r->owner, session->username) != 0) { snprintf(response, sizeof(response), "%s|%d|Forbidden%s", RESP_ERR, ERR_FORBIDDEN, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        int item_id = room_add_item(r, f[2], start, buy, f[5]);
        if (item_id < 0) { snprintf(response, sizeof(response), "%s|%d|Item limit reached%s", RESP_ERR, ERR_INTERNAL_ERROR, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        snprintf(response, sizeof(response), "%s|%d|%d%s", RESP_OK, STATUS_CREATED, item_id, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        snprintf(response, sizeof(response), "%s|%s|%d|%s|%ld|%ld|%s%s", RESP_NOTIFY, EVENT_NEW_ITEM, item_id, f[2], start, buy, f[5], PROTOCOL_DELIMITER);
        broadcast_room(rid, response); return;
    }

    if (strncmp(line, "DEL_ITEM|", 9) == 0) {
        char copy[MAX_LINE_LENGTH], *f[4];
        if (!session->is_authenticated) goto unauthorized;
        strncpy(copy, line, sizeof(copy)-1); copy[sizeof(copy)-1] = '\0';
        int n = split_fields(copy, f, 4); int rid, item_id;
        if (n != 3 || !parse_positive_id(f[1], &rid) || !parse_positive_id(f[2], &item_id)) goto bad_request;
        AuctionRoom *r = room_find(rid);
        if (!r) { snprintf(response, sizeof(response), "%s|%d|Room not found%s", RESP_ERR, ERR_ROOM_NOT_FOUND, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        if (strcmp(r->owner, session->username) != 0) { snprintf(response, sizeof(response), "%s|%d|Forbidden%s", RESP_ERR, ERR_FORBIDDEN, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        StatusCode st = room_delete_item(r, (int)item_id);
        if (st != STATUS_SUCCESS) { snprintf(response, sizeof(response), "%s|%d|Cannot delete item%s", RESP_ERR, st, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        snprintf(response, sizeof(response), "%s|%d|Item deleted%s", RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        snprintf(response, sizeof(response), "%s|%s|%d%s", RESP_NOTIFY, EVENT_ITEM_REMOVED, (int)item_id, PROTOCOL_DELIMITER);
        broadcast_room(rid, response); return;
    }

    if (strncmp(line, "LIST_ITEMS|", 11) == 0) {
        int rid;
        if (!parse_positive_id(line + 11, &rid) || strchr(line + 11, '|')) goto bad_request;
        AuctionRoom *r = room_find(rid);
        if (!r) { snprintf(response, sizeof(response), "%s|%d|Room not found%s", RESP_ERR, ERR_ROOM_NOT_FOUND, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        size_t used = (size_t)snprintf(response, sizeof(response), "%s|%d", RESP_OK, STATUS_SUCCESS);
        for (int i = 0; i < r->item_count && used + 64 < sizeof(response); ++i) {
            AuctionItem *it = &r->items[i];
            int n = snprintf(response + used, sizeof(response)-used, "|%d,%s,%ld,%ld,%s", it->id, it->name, it->start_price, it->buy_now_price, it->description);
            if (n < 0 || (size_t)n >= sizeof(response)-used) break;
            used += (size_t)n;
        }
        snprintf(response + used, sizeof(response)-used, "%s", PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return;
    }

    if (strncmp(line, "START_AUCTION|", 14) == 0) {
        if (!session->is_authenticated) goto unauthorized;
        int rid;
        if (!parse_positive_id(line + 14, &rid) || strchr(line + 14, '|')) goto bad_request;
        AuctionRoom *r = room_find(rid);
        if (!r) { snprintf(response, sizeof(response), "%s|%d|Room not found%s", RESP_ERR, ERR_ROOM_NOT_FOUND, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        if (strcmp(r->owner, session->username) != 0) { snprintf(response, sizeof(response), "%s|%d|Forbidden%s", RESP_ERR, ERR_FORBIDDEN, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        AuctionItem *item = NULL;
        StatusCode st = room_start_next_auction(r, &item);
        if (st != STATUS_SUCCESS) { snprintf(response, sizeof(response), "%s|%d|No item available to start%s", RESP_ERR, st, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        snprintf(response, sizeof(response), "%s|%d|Auction started for item %d%s", RESP_OK, STATUS_SUCCESS, item->id, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        snprintf(response, sizeof(response), "%s|%s|%d|%ld|%ld%s", RESP_NOTIFY, EVENT_AUCTION_STARTED, item->id, item->start_price, item->buy_now_price, PROTOCOL_DELIMITER);
        broadcast_room(rid, response); return;
    }

    if (strncmp(line, "BID|", 4) == 0) {
        char copy[MAX_LINE_LENGTH], *f[5];
        if (!session->is_authenticated) goto unauthorized;
        strncpy(copy, line, sizeof(copy) - 1); copy[sizeof(copy) - 1] = '\0';
        int n = split_fields(copy, f, 5);
        int rid, item_id;
        long amount;
        if (n != 4 || !parse_positive_id(f[1], &rid) || !parse_positive_id(f[2], &item_id) ||
            !parse_positive_long(f[3], &amount)) goto bad_request;
        AuctionRoom *r = room_find(rid);
        if (!r) { snprintf(response, sizeof(response), "%s|%d|Room not found%s", RESP_ERR, ERR_ROOM_NOT_FOUND, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        if (session->current_room_id != rid) { snprintf(response, sizeof(response), "%s|%d|Join the room before bidding%s", RESP_ERR, ERR_NOT_IN_ROOM, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        AuctionItem *item = room_find_item(r, item_id);
        StatusCode st = item ? room_place_bid(r, item, session->username, amount) : ERR_ITEM_NOT_FOUND;
        if (st != STATUS_SUCCESS) { snprintf(response, sizeof(response), "%s|%d|Bid rejected%s", RESP_ERR, st, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        snprintf(response, sizeof(response), "%s|%d|Bid accepted|%ld%s", RESP_OK, STATUS_SUCCESS, amount, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        snprintf(response, sizeof(response), "%s|%s|%d|%s|%ld%s", RESP_NOTIFY, EVENT_NEW_BID, item_id, session->username, amount, PROTOCOL_DELIMITER);
        broadcast_room(rid, response); return;
    }

    if (strncmp(line, "BUY_NOW|", 8) == 0) {
        char copy[MAX_LINE_LENGTH], *f[4];
        if (!session->is_authenticated) goto unauthorized;
        strncpy(copy, line, sizeof(copy) - 1); copy[sizeof(copy) - 1] = '\0';
        int n = split_fields(copy, f, 4);
        int rid, item_id;
        if (n != 3 || !parse_positive_id(f[1], &rid) || !parse_positive_id(f[2], &item_id)) goto bad_request;
        AuctionRoom *r = room_find(rid);
        if (!r) { snprintf(response, sizeof(response), "%s|%d|Room not found%s", RESP_ERR, ERR_ROOM_NOT_FOUND, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        if (session->current_room_id != rid) { snprintf(response, sizeof(response), "%s|%d|Join the room before buying%s", RESP_ERR, ERR_NOT_IN_ROOM, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        AuctionItem *item = room_find_item(r, item_id);
        StatusCode st = item ? room_buy_now(r, item, session->username) : ERR_ITEM_NOT_FOUND;
        if (st != STATUS_SUCCESS) { snprintf(response, sizeof(response), "%s|%d|Buy now rejected%s", RESP_ERR, st, PROTOCOL_DELIMITER); send_raw(session->socket_fd, response); return; }
        snprintf(response, sizeof(response), "%s|%d|Purchased item %d for %ld%s", RESP_OK, STATUS_SUCCESS, item_id, item->buy_now_price, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        snprintf(response, sizeof(response), "%s|%s|%d|%s|%ld|BUY_NOW%s", RESP_NOTIFY, EVENT_ITEM_SOLD, item_id, session->username, item->current_price, PROTOCOL_DELIMITER);
        broadcast_room(rid, response); return;
    }

    // 2. Lệnh QUIT
    if (strcmp(line, "QUIT") == 0) {
        snprintf(response, sizeof(response), "%s|%d|Goodbye%s",
                 RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, response);
        disconnect_client(index, "CLIENT_QUIT");
        return;
    }

    // 3. Lệnh REGISTER|username|password
    if (strncmp(line, "REGISTER|", 9) == 0) {
        const char *p1 = line + 9;
        const char *sep = strchr(p1, FIELD_SEPARATOR_CHAR);
        if (sep == NULL || strchr(sep + 1, FIELD_SEPARATOR_CHAR) != NULL) {
            snprintf(response, sizeof(response), "%s|%d|Usage: REGISTER|username|password%s",
                     RESP_ERR, ERR_BAD_REQUEST, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
            return;
        }

        char user[MAX_USERNAME_LEN] = {0};
        char pass[MAX_PASSWORD_LEN] = {0};
        size_t ulen = (size_t)(sep - p1);
        size_t plen = strlen(sep + 1);

        if (ulen == 0 || ulen >= sizeof(user) || plen == 0 || plen >= sizeof(pass)) {
            snprintf(response, sizeof(response), "%s|%d|Invalid username or password length%s",
                     RESP_ERR, ERR_BAD_REQUEST, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
            return;
        }

        memcpy(user, p1, ulen);
        memcpy(pass, sep + 1, plen);

        StatusCode st = auth_register(user, pass);
        if (st == STATUS_CREATED) {
            log_activity(session->ip_addr, user, "REGISTER", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|Registered user %s%s",
                     RESP_OK, STATUS_CREATED, user, PROTOCOL_DELIMITER);
        } else if (st == ERR_USER_ALREADY_EXISTS) {
            log_activity(session->ip_addr, user, "REGISTER", "ERR_USER_ALREADY_EXISTS");
            snprintf(response, sizeof(response), "%s|%d|Username already exists%s",
                     RESP_ERR, ERR_USER_ALREADY_EXISTS, PROTOCOL_DELIMITER);
        } else {
            log_activity(session->ip_addr, user, "REGISTER", "ERR_BAD_REQUEST");
            snprintf(response, sizeof(response), "%s|%d|Invalid registration data%s",
                     RESP_ERR, st, PROTOCOL_DELIMITER);
        }
        send_raw(session->socket_fd, response);
        return;
    }

    // 4. Lệnh LOGIN|username|password
    if (strncmp(line, "LOGIN|", 6) == 0) {
        const char *p1 = line + 6;
        const char *sep = strchr(p1, FIELD_SEPARATOR_CHAR);
        if (sep == NULL || strchr(sep + 1, FIELD_SEPARATOR_CHAR) != NULL) {
            snprintf(response, sizeof(response), "%s|%d|Usage: LOGIN|username|password%s",
                     RESP_ERR, ERR_BAD_REQUEST, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
            return;
        }

        char user[MAX_USERNAME_LEN] = {0};
        char pass[MAX_PASSWORD_LEN] = {0};
        size_t ulen = (size_t)(sep - p1);
        size_t plen = strlen(sep + 1);

        if (ulen == 0 || ulen >= sizeof(user) || plen == 0 || plen >= sizeof(pass)) {
            snprintf(response, sizeof(response), "%s|%d|Invalid credentials%s",
                     RESP_ERR, ERR_INVALID_CREDENTIALS, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, response);
            return;
        }

        memcpy(user, p1, ulen);
        memcpy(pass, sep + 1, plen);

        StatusCode st = auth_login(session, g_sessions, MAX_CLIENTS, user, pass);
        if (st == STATUS_SUCCESS) {
            log_activity(session->ip_addr, session->username, "LOGIN", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|Welcome %s%s",
                     RESP_OK, STATUS_SUCCESS, session->username, PROTOCOL_DELIMITER);
        } else if (st == ERR_ALREADY_LOGGED_IN) {
            log_activity(session->ip_addr, user, "LOGIN", "ERR_ALREADY_LOGGED_IN");
            snprintf(response, sizeof(response), "%s|%d|Account already logged in%s",
                     RESP_ERR, ERR_ALREADY_LOGGED_IN, PROTOCOL_DELIMITER);
        } else {
            log_activity(session->ip_addr, user, "LOGIN", "ERR_INVALID_CREDENTIALS");
            snprintf(response, sizeof(response), "%s|%d|Invalid username or password%s",
                     RESP_ERR, ERR_INVALID_CREDENTIALS, PROTOCOL_DELIMITER);
        }
        send_raw(session->socket_fd, response);
        return;
    }

    // 5. Lệnh LOGOUT
    if (strcmp(line, CMD_LOGOUT) == 0) {
        char prev_user[MAX_USERNAME_LEN];
        strncpy(prev_user, session->username, sizeof(prev_user));

        leave_room(session);
        StatusCode st = auth_logout(session);
        if (st == STATUS_SUCCESS) {
            log_activity(session->ip_addr, prev_user, "LOGOUT", "SUCCESS");
            snprintf(response, sizeof(response), "%s|%d|Logged out%s",
                     RESP_OK, STATUS_SUCCESS, PROTOCOL_DELIMITER);
        } else {
            log_activity(session->ip_addr, "GUEST", "LOGOUT", "ERR_UNAUTHORIZED");
            snprintf(response, sizeof(response), "%s|%d|Not logged in%s",
                     RESP_ERR, ERR_UNAUTHORIZED, PROTOCOL_DELIMITER);
        }
        send_raw(session->socket_fd, response);
        return;
    }

unauthorized:
    snprintf(response, sizeof(response), "%s|%d|Login required%s",
             RESP_ERR, ERR_UNAUTHORIZED, PROTOCOL_DELIMITER);
    send_raw(session->socket_fd, response);
    return;

bad_request:
    snprintf(response, sizeof(response), "%s|%d|Invalid command arguments%s",
             RESP_ERR, ERR_BAD_REQUEST, PROTOCOL_DELIMITER);
    send_raw(session->socket_fd, response);
    return;

    // Lệnh chưa hỗ trợ
    log_activity(session->ip_addr,
                 session->is_authenticated ? session->username : "GUEST",
                 line,
                 "ERR_UNKNOWN_COMMAND");

    snprintf(response, sizeof(response), "%s|%d|Unknown command: %s%s",
             RESP_ERR, ERR_UNKNOWN_COMMAND, line, PROTOCOL_DELIMITER);
    send_raw(session->socket_fd, response);
}

/**
 * Đọc dữ liệu từ socket của một client, đẩy vào stream_buffer và tách từng dòng lệnh
 */
static void handle_client_io(int index) {
    ClientSession *session = &g_sessions[index];
    char recv_tmp[1024];

    ssize_t bytes_read = recv(session->socket_fd, recv_tmp, sizeof(recv_tmp), 0);
    if (bytes_read == 0) {
        // Client đóng kết nối (FIN)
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

    // Nạp byte-stream vào bộ đệm riêng của client
    StreamStatus push_st = stream_push(session, recv_tmp, (size_t)bytes_read);
    if (push_st == STREAM_BUFFER_OVERFLOW) {
        char err_msg[128];
        snprintf(err_msg, sizeof(err_msg), "%s|%d|Receive buffer overflow%s",
                 RESP_ERR, ERR_LINE_TOO_LONG, PROTOCOL_DELIMITER);
        send_raw(session->socket_fd, err_msg);
        disconnect_client(index, "BUFFER_OVERFLOW");
        return;
    }

    // Vòng lặp tách tất cả các lệnh hoàn chỉnh kết thúc bằng \r\n (xử lý dính gói)
    char line[MAX_LINE_LENGTH];
    while (session->socket_fd >= 0) {
        StreamStatus pop_st = stream_pop_line(session, line, sizeof(line));
        if (pop_st == STREAM_OK) {
            session->last_active_at = time(NULL);
            dispatch_command(index, line);
        } else if (pop_st == STREAM_NEED_MORE_DATA) {
            // Chưa đủ \r\n -> thoát vòng lặp chờ lần recv() tiếp theo
            break;
        } else if (pop_st == STREAM_LINE_TOO_LONG) {
            char err_msg[128];
            snprintf(err_msg, sizeof(err_msg), "%s|%d|Command line exceeds max length%s",
                     RESP_ERR, ERR_LINE_TOO_LONG, PROTOCOL_DELIMITER);
            send_raw(session->socket_fd, err_msg);
            disconnect_client(index, "LINE_TOO_LONG");
            break;
        } else {
            break;
        }
    }
}

/**
 * Hook kiểm tra bộ đếm thời gian đấu giá (3 phút + cảnh báo 3 lần) mỗi chu kỳ select()
 */
static void on_timer_tick(bool fast_timer) {
    (void)fast_timer;
    // Sẽ tích hợp check_room_timers() ở giai đoạn ghép module phòng đấu giá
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

    // Bỏ qua SIGPIPE để tránh sập server khi ghi vào socket đã đóng; bắt SIGINT/SIGTERM để thoát an toàn
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    int listener_fd = socket(AF_INET, SOCK_STREAM, 0);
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
    room_init();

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

        // Đặt timeout = 1 giây để select() không chặn vĩnh viễn và đảm bảo tick timer đều đặn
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

        // 1. Xử lý kết nối mới
        if (activity > 0 && FD_ISSET(listener_fd, &readfds)) {
            accept_new_client(listener_fd);
        }

        // 2. Xử lý dữ liệu hoặc ngắt kết nối từ các client hiện có
        if (activity > 0) {
            for (int i = 0; i < MAX_CLIENTS; i++) {
                int fd = g_sessions[i].socket_fd;
                if (fd >= 0 && FD_ISSET(fd, &readfds)) {
                    handle_client_io(i);
                }
            }
        }

        // 3. Kiểm tra bộ đếm thời gian đấu giá mỗi vòng lặp (tối đa 1s/lần)
        on_timer_tick(fast_timer);
    }

    // Dọn dẹp toàn bộ kết nối khi tắt Server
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
