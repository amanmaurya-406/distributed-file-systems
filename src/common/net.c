#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <ctype.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#include "net.h"

int send_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;
    while (n) {
        ssize_t k = send(fd, p, n, 0);
        if (k <= 0) { return -1; }
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

int recv_all(int fd, void *buf, size_t n)
{
    char *p = buf;
    while (n) {
        ssize_t k = recv(fd, p, n, 0);
        if (k <= 0) { return -1; }
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

int send_line(int fd, const char *s)
{ return send_all(fd, s, strlen(s)) || send_all(fd, "\n", 1) ? -1 : 0; }

int recv_line(int fd, char *line, size_t cap)
{
    if (cap == 0) { return -1; }

    char c;
    size_t i = 0;
    line[0] = '\0';

    while (i + 1 < cap) {
        ssize_t n = recv(fd, &c, 1, 0);

        if (n <= 0) {
            if (n < 0) {
                perror("recv_line");
            }

            line[i] = '\0';
            return -1;
        }

        if (c == '\n') {
            line[i] = '\0';
            return 0;
        }

        if (c != '\r') { line[i++] = c; }
    }

    line[i] = '\0';
    return -1;
}

int connect_to(Node* node)
{
    char service[16];
    snprintf(service, sizeof service, "%hu", node->port);

    struct addrinfo hints = { 0 }, *result;

    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    int status = getaddrinfo(node->ip, service, &hints, &result);
    if (status != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(status));
        return -1;
    }

    int client_fd = -1;

    for (struct addrinfo *addr = result; addr; addr = addr->ai_next) {
        client_fd = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);

        if (client_fd == -1) { continue; }
        if (connect(client_fd, addr->ai_addr, addr->ai_addrlen) == 0) { break; }

        close(client_fd);
        client_fd = -1;
    }

    freeaddrinfo(result);
    return client_fd;
}

int listen_on(uint16_t port)
{
    int socket_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd == -1) {
        perror("socket creation failed");
        return -1;
    }

    int reuse_addr = 1;
    setsockopt(socket_fd, SOL_SOCKET, SO_REUSEADDR, &reuse_addr, sizeof reuse_addr);

    struct sockaddr_in server_addr = {
        .sin_family      = AF_INET,
        .sin_port        = htons(port),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    int status = bind(socket_fd, (struct sockaddr *)&server_addr, sizeof server_addr);
    if (status == -1) {
        close(socket_fd);
        perror("bind failed");
        return -1;
    }

    status = listen(socket_fd, 16);
    if (status == -1) {
        close(socket_fd);
        perror("listening failed");
        return -1;
    }

    return socket_fd;
}

int is_valid_ip(const char* ip)
{
    struct addrinfo addr;

    if (inet_pton(AF_INET, ip, &addr) != 1) {
        fprintf(stderr, "[DATABASE] ERR Invalid IP: %s\n", ip);
        return -1;
    }

    return 0;
}

int is_valid_name(const char *name)
{
    if (name == NULL || name[0] == '.') { return 0; }

    size_t len = strlen(name);

    if (len == 0 || len > MAX_NAME_LEN) { return 0; }

    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)name[i];

        if (!isalnum(ch) && ch != '_' && ch != '-' && ch != '.') {
            return 0;
        }
    }

    return 1;
}
