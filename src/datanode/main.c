#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "net.h"
#include "heartbeat.h"

typedef struct {
    int fd;
    const char* dir;
} Args;


static void  print_usage(const char* program);
static int   metadata_handshake(Node* md_node, uint16_t datanode_port);
static void* connection_handler(void*);


int main(int argc, char **argv)
{
    // Default configuration
    char*    md_ip = METADATA_DEFAULT_IP;
    uint16_t md_port = METADATA_DEFAULT_PORT;
    int i = 1;

    // Parse Arguments
    while (i < argc && argv[i][0] == '-') {
        if (strcmp(argv[i], "-h") == 0 && i + 1 < argc) {
            md_ip = argv[i + 1];
            i += 2;
        }

        else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            md_port = strtol(argv[i + 1], NULL, 10);
            i += 2;
        }

        else {
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (i >= argc || i + 1 >= argc) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    uint16_t port = strtol(argv[i], NULL, 10);
    const char* dir = argv[i + 1];

    if (mkdir(dir, 0755) < 0 && errno != EEXIST) {
        fprintf(stderr, "[DATANODE] mkdir: %s\n", strerror(errno));
        return 1;
    }


    Node md_node;
    strcpy(md_node.ip, md_ip);
    md_node.port = md_port;

    // Initial handshake with metadata
    int node_id = metadata_handshake(&md_node, port);
    if (node_id == -1) {
        return EXIT_FAILURE;
    }

    // Start heartbeat_handler thread
    pthread_t hb_thread;
    HeartbeatArgs hb_args = {
        .md_node = &md_node,
        .datanode_id = node_id
    };

    int rc = pthread_create(&hb_thread, NULL, heartbeat_handler, &hb_args);
    if (rc != 0) {
        fprintf(stderr, "[DATANODE] pthread_create heartbeat: %s\n", strerror(rc));
        return EXIT_FAILURE;
    }

    pthread_detach(hb_thread);

    // Start listening
    int socket_fd = listen_on(port);
    if (socket_fd < 0) {
        fprintf(stderr, "[DATANODE] listen: %s\n", strerror(errno));
        pthread_cancel(hb_thread);
        return EXIT_FAILURE;
    }

    printf("Storage node listening on %d (%s) ...\n", port, dir);

    // Accept requests from multiple clients
    struct pollfd pfd = {
        .fd = socket_fd,
        .events = POLLIN,
    };

    while (!atomic_load(&meta_unreachable)) {
        rc = poll(&pfd, 1, 1000);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }

            fprintf(stderr, "[DATANODE] poll: %s\n", strerror(errno));
            break;
        }

        if (rc == 0 || !(pfd.revents & POLLIN)) {
            continue;
        }

        int client_fd = accept(socket_fd, NULL, NULL);
        if (client_fd < 0) {
            fprintf(stderr, "[DATANODE] accept: %s\n", strerror(errno));
            continue;
        }

        Args* args = malloc(sizeof *args);
        if (!args) {
            close(client_fd);
            continue;
        }

        args->fd  = client_fd;
        args->dir = dir;

        pthread_t thread;
        int rc = pthread_create(&thread, NULL, connection_handler, args);
        if (rc != 0) {
            fprintf(stderr, "[DATANODE] pthread_create connection_handler: %s\n", strerror(rc));

            free(args);
            close(client_fd);
            continue;
        }

        pthread_detach(thread);
    }

    printf("Storage node stopped listening\n");

    close(socket_fd);
    return EXIT_SUCCESS;
}

static void print_usage(const char* program)
{
    printf("Usage: %s [-h METADATA_IP] [-p METADATA_PORT] <PORT> <STORAGE>\n", program);
}

static int metadata_handshake(Node* md_node, uint16_t datanode_port)
{
    int client_fd = connect_to(md_node);
    if (client_fd == -1) {
        fprintf(stderr, "[DATANODE] ERR Host unreachable\n");
        return -1;
    }

    char request[MAX_LINE_LEN], response[MAX_LINE_LEN];
    snprintf(request, sizeof request, "NODE_ONLINE %hu", datanode_port);

    int rc = send_line(client_fd, request);
    if (rc != 0) {
        fprintf(stderr, "[DATANODE] ERR Failed to send request\n");
        close(client_fd);
        return -1;
    }

    rc = recv_line(client_fd, response, MAX_LINE_LEN);
    if (rc != 0) {
        fprintf(stderr, "[DATANODE] ERR Failed to receive response\n");
        close(client_fd);
        return -1;
    }

    if (strncmp(response, "ERR", 3) == 0) {
        fprintf(stderr, "[META ⬇] You are an unauthorized datanode\n");
        close(client_fd);
        return -1;
    }

    int node_id = -1;
    if (sscanf(response, "NODE_ONLINE_OK %d", &node_id) != 1) {
        fprintf(stderr, "[META ⬇] Invalid response: %s\n", response);
        close(client_fd);
        return -1;
    }

    close(client_fd);
    return node_id;
}

static void* connection_handler(void* arg)
{
    Args* args = (Args*)arg;
    int fd = args->fd;
    const char* dir = args->dir;

    char   request[MAX_LINE_LEN];
    char   path[MAX_PATH_LEN];
    char   filename[MAX_NAME_LEN + 1];
    size_t filesize;


    if (recv_line(fd, request, sizeof request) < 0)
        goto cleanup;

    if (sscanf(request, "PUT %255s %zu", filename, &filesize) == 2 && is_valid_name(filename)) {
        snprintf(path, sizeof path, "%s/%s", dir, filename);

        int out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out < 0) {
            fprintf(stderr, "[DATANODE] ERR failed to create file: %s\n", filename);
            send_line(fd, "ERR file-creation-failed");
            goto cleanup;
        }

        if (send_line(fd, "READY") < 0) {
            fprintf(stderr, "[DATANODE] ERR failed to send `READY` status");
            close(out);
            goto cleanup;
        }

        char buf[8192];
        size_t left = filesize;

        while (left) {
            size_t  want = left < sizeof buf ? left : sizeof buf;
            ssize_t n    = recv(fd, buf, want, 0);

            if (n <= 0) {
                close(out);
                unlink(path);
                printf("n <= 0\n");
                goto cleanup;
            }

            size_t off = 0;
            while (off < (size_t)n) {
                ssize_t w = write(out, buf + off, (size_t)n - off);
                if (w <= 0) {
                    close(out);
                    unlink(path);
                    printf("w <= 0\n");
                    goto cleanup;
                }
                off += (size_t)w;
            }
            left -= (size_t)n;
        }

        close(out);
        send_line(fd, "STORE_COMPLETED");

        goto cleanup;
    }

    if (sscanf(request, "GET %255s", filename) == 1 && is_valid_name(filename)) {
        snprintf(path, sizeof path, "%s/%s", dir, filename);

        int in = open(path, O_RDONLY);
        if (in < 0) {
            send_line(fd, "ERR not-found");
            goto cleanup;
        }

        struct stat st;
        if (fstat(in, &st) < 0) {
            perror("fstat");
            close(in);
            goto cleanup;
        }

        snprintf(request, sizeof request, "GET_OK %zu", (size_t)st.st_size);

        if (send_line(fd, request) < 0) {
            close(in);
            goto cleanup;
        }

        size_t remaining = (size_t)st.st_size;
        char buf[8192];

        while (remaining > 0) {
            size_t to_read = remaining < sizeof buf
                ? remaining : sizeof buf;

            ssize_t n = read(in, buf, to_read);

            if (n <= 0) {
                break;
            }

            if (send_all(fd, buf, (size_t)n) < 0) {
                break;
            }

            remaining -= (size_t)n;
        }

        close(in);
        goto cleanup;
    }

    if (sscanf(request, "DELETE %255s", filename) == 1 && is_valid_name(filename)) {
        snprintf(path, sizeof path, "%s/%s", dir, filename);

        int rc = unlink(path);

        if (rc == 0 || errno == ENOENT)
            send_line(fd, "DELETE_OK");
        else
            send_line(fd, "ERR deletion-failed");

        goto cleanup;
    }

    send_line(fd, "ERR bad-request");

  cleanup:
    free(args);
    close(fd);
    return NULL;
}
