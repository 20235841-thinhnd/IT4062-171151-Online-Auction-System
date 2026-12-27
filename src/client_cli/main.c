#include "protocol.h"

#include <errno.h>
#include <netdb.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define CLIENT_RECV_BUFFER_SIZE 16384

static int connect_to_server(const char *host, const char *port) {
    struct addrinfo hints;
    struct addrinfo *results = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    int gai_status = getaddrinfo(host, port, &hints, &results);
    if (gai_status != 0) {
        fprintf(stderr, "Cannot resolve %s: %s\n", host, gai_strerror(gai_status));
        return -1;
    }

    int connected_fd = -1;
    for (struct addrinfo *entry = results; entry != NULL; entry = entry->ai_next) {
        int fd = socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
        if (fd < 0) {
            continue;
        }
        if (connect(fd, entry->ai_addr, entry->ai_addrlen) == 0) {
            connected_fd = fd;
            break;
        }
        close(fd);
    }

    freeaddrinfo(results);
    if (connected_fd < 0) {
        perror("Could not connect to server");
    }
    return connected_fd;
}

static int send_all(int socket_fd, const char *data, size_t length) {
    size_t sent = 0;
    while (sent < length) {
        ssize_t n = send(socket_fd, data + sent, length - sent, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("send");
            return -1;
        }
        if (n == 0) {
            fprintf(stderr, "Server closed the connection while sending.\n");
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

/* Append received bytes and print every complete CRLF-framed server message. */
static int print_server_lines(char *buffer, size_t *used,
                              const char *data, size_t length) {
    if (length > CLIENT_RECV_BUFFER_SIZE - *used) {
        fprintf(stderr, "Server response buffer is full (message may be too long).\n");
        return -1;
    }

    memcpy(buffer + *used, data, length);
    *used += length;

    size_t consumed = 0;
    for (size_t i = 0; i + 1 < *used; i++) {
        if (buffer[i] == '\r' && buffer[i + 1] == '\n') {
            buffer[i] = '\0';
            printf("\n[server] %s\n", buffer + consumed);
            consumed = i + 2;
            i++;
        }
    }

    if (consumed > 0) {
        *used -= consumed;
        memmove(buffer, buffer + consumed, *used);
    }
    fflush(stdout);
    return 0;
}

static void print_usage(const char *program) {
    fprintf(stderr, "Usage: %s [host] [port]\n", program);
    fprintf(stderr, "Example: %s 127.0.0.1 %d\n", program, DEFAULT_PORT);
}

int main(int argc, char *argv[]) {
    if (argc > 3) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    const char *host = (argc >= 2) ? argv[1] : "127.0.0.1";
    char default_port[6];
    snprintf(default_port, sizeof(default_port), "%d", DEFAULT_PORT);
    const char *port = (argc >= 3) ? argv[2] : default_port;

    /* Avoid process termination if the peer closes while we are sending. */
    signal(SIGPIPE, SIG_IGN);

    int socket_fd = connect_to_server(host, port);
    if (socket_fd < 0) {
        return EXIT_FAILURE;
    }

    printf("Connected to %s:%s. Enter protocol commands (type QUIT to disconnect).\n",
           host, port);
    printf("Examples: REGISTER|alice|secret   LOGIN|alice|secret   PING\n");
    printf("> ");
    fflush(stdout);

    char recv_buffer[CLIENT_RECV_BUFFER_SIZE];
    size_t recv_used = 0;
    char input[MAX_LINE_LENGTH];
    bool running = true;
    bool reading_input = true;
    setvbuf(stdin, NULL, _IONBF, 0);

    while (running) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(socket_fd, &read_fds);
        if (reading_input) FD_SET(STDIN_FILENO, &read_fds);
        int max_fd = socket_fd > STDIN_FILENO ? socket_fd : STDIN_FILENO;

        int ready = select(max_fd + 1, &read_fds, NULL, NULL, NULL);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("select");
            break;
        }

        if (FD_ISSET(socket_fd, &read_fds)) {
            char chunk[1024];
            ssize_t n = recv(socket_fd, chunk, sizeof(chunk), 0);
            if (n == 0) {
                printf("\nServer closed the connection.\n");
                running = false;
            } else if (n < 0) {
                if (errno != EINTR) {
                    perror("recv");
                    running = false;
                }
            } else if (print_server_lines(recv_buffer, &recv_used,
                                          chunk, (size_t)n) != 0) {
                running = false;
            }
            if (running) {
                printf("> ");
                fflush(stdout);
            }
        }

        if (running && reading_input && FD_ISSET(STDIN_FILENO, &read_fds)) {
            if (fgets(input, sizeof(input), stdin) == NULL) {
                reading_input = false;
                shutdown(socket_fd, SHUT_WR);
                continue;
            }

            size_t length = strlen(input);
            bool has_newline = length > 0 && input[length - 1] == '\n';
            if (!has_newline && !feof(stdin)) {
                int ch;
                while ((ch = getchar()) != '\n' && ch != EOF) {
                    /* Discard the remainder of an overlong command. */
                }
                fprintf(stderr, "Command is too long (maximum %d characters).\n",
                        MAX_LINE_LENGTH - 3);
                printf("> ");
                fflush(stdout);
                continue;
            }

            while (length > 0 && (input[length - 1] == '\n' || input[length - 1] == '\r')) {
                input[--length] = '\0';
            }
            if (strcmp(input, "HELP") == 0 || strcmp(input, "/help") == 0) {
                puts("REGISTER|user|pass  LOGIN|user|pass  LOGOUT  PING  QUIT");
                puts("CREATE_ROOM|name  LIST_ROOMS  JOIN_ROOM|room  LEAVE_ROOM");
                puts("ADD_ITEM|room|name|start|buy[|desc]  DEL_ITEM|room|item  LIST_ITEMS|room");
                puts("GET_ITEM|room|item[|TIME]");
                puts("START_AUCTION|room  BID|room|item|amount  BUY_NOW|room|item");
                fflush(stdout);
                continue;
            }
            if (length == 0) {
                printf("> ");
                fflush(stdout);
                continue;
            }

            if (length + PROTOCOL_DELIMITER_LEN >= sizeof(input)) {
                fprintf(stderr, "Command is too long.\n");
                continue;
            }
            input[length++] = '\r';
            input[length++] = '\n';

            input[length] = '\0';
            if (send_all(socket_fd, input, length) != 0) {
                running = false;
            } else if (strcmp(input, "QUIT\r\n") == 0) {
                /* The server replies and then closes the socket. */
                reading_input = false;
                printf("Disconnecting...\n");
            } else {
                printf("> ");
                fflush(stdout);
            }
        }
    }

    close(socket_fd);
    return EXIT_SUCCESS;
}
