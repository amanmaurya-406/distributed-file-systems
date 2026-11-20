#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "net.h"
#include "heartbeat.h"

typedef struct {
    int fd;
    char *directory;
} ClientArgs;

typedef struct {
    int id;
    uint16_t port;
    char directory[MAX_DIR_LEN];
} Datanode;

static void* connection_handler(void*);
static void* client_handler(void*);
static int   register_with_metadata(Node* md_node, uint16_t datanode_port);
static void  usage(const char* program);

int main(int argc, char **argv)
{
    char*    md_ip = METADATA_DEFAULT_IP;
    uint16_t md_port = METADATA_DEFAULT_PORT;
    int i = 1;

    while (i < argc && argv[i][0] == '-') {
        if (!strcmp(argv[i], "-h") && i + 1 < argc) {
            md_ip = argv[i + 1];
            i += 2;
        }
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) {
            md_port = strtol(argv[i + 1], NULL, 10);
            i += 2;
        }
        else {
            usage(argv[0]);
            exit(EXIT_FAILURE);
        }
    }

    if (i >= argc || i + 1 >= argc) {
        usage(argv[0]);
        return EXIT_FAILURE;
    }

    pthread_t client_thread;
    Datanode datanode;

    datanode.port = strtol(argv[i], NULL, 10);
    strcpy(datanode.directory, argv[i + 1]);

    if (mkdir(datanode.directory, 0755) < 0 && errno != EEXIST) {
        perror("mkdir");
        return 1;
    }

    // Start client_handler thread
    int rc = pthread_create(&client_thread, NULL, client_handler, &datanode);
    if (rc != 0) {
        perror("[DATANODE] pthread_create client");
        return EXIT_FAILURE;
    }

    Node md_node;
    strcpy(md_node.ip, md_ip);
    md_node.port = md_port;

    // Register `Datanode` with metadata server
    int id = register_with_metadata(&md_node, datanode.port);
    if (id < 0) {
        perror("[DATANODE] Could note register with metadata server");
        return EXIT_FAILURE;
    }

    datanode.id = id;

    // Start heartbeat_handler thread
    HeartbeatArgs hb_args = {
        .md_node = &md_node,
        .datanode_id = datanode.id
    };

    pthread_t hb_thread;

    rc = pthread_create(&hb_thread, NULL, heartbeat_handler, &hb_args);
    if (rc != 0) {
        perror("[DATANODE] pthread_create heartbeat");
        return EXIT_FAILURE;
    }

    pthread_detach(hb_thread);
    pthread_join(client_thread, NULL);
}

static void usage(const char* program)
{
    printf("Usage: %s [-h METADATA_IP] [-p METADATA_PORT] <PORT> <STORAGE>\n", program);
}

void* connection_handler(void* arg)
{
    ClientArgs* c_args = (ClientArgs*)arg;
    int fd    = c_args->fd;
    char* dir = c_args->directory;

    char   request[MAX_LINE_LEN];
    char   path[MAX_PATH_LEN];
    char   filename[MAX_NAME_LEN + 1];
    size_t filesize;


    if (recv_line(fd, request, sizeof request) < 0)
        goto cleanup;

    if (sscanf(request, "PUT %255s %zu", filename, &filesize) == 2 && valid_name(filename)) {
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

    if (sscanf(request, "GET %255s", filename) == 1 && valid_name(filename)) {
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

    if (sscanf(request, "DELETE %255s", filename) == 1 && valid_name(filename)) {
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
    free(c_args);
    free(dir);
    close(fd);
    return NULL;
}

void* client_handler(void* arg)
{
    Datanode* node = (Datanode*)arg;

    int socket_fd = listen_on(node->port);
    if (socket_fd < 0) {
        perror("listen");
        return NULL;
    }

    printf("Storage node listening on %d (%s)\n", node->port, node->directory);

    for (;;) {
        int client_fd = accept(socket_fd, NULL, NULL);
        if (client_fd < 0) {
            perror("accept");
            continue;
        }

        ClientArgs* c_args = malloc(sizeof *c_args);
        if (!c_args) {
            close(client_fd);
            continue;
        }

        c_args->fd = client_fd;
        c_args->directory = strdup(node->directory);

        if (!c_args->directory) {
            free(c_args);
            close(client_fd);
            continue;
        }

        pthread_t thread;
        int rc = pthread_create(&thread, NULL, connection_handler, c_args);
        if (rc != 0) {
            fprintf(stderr, "[DATANODE] pthread_create: %s\n", strerror(rc));

            free(c_args->directory);
            free(c_args);
            close(client_fd);
            continue;
        }

        pthread_detach(thread);
    }
}

static int register_with_metadata(Node* md_node, uint16_t datanode_port)
{
    int client_fd = connect_to(md_node);
    if (client_fd == -1) {
        fprintf(stderr, "[META] ERR host-unreachable\n");
        return -1;
    }

    char request[MAX_LINE_LEN], response[MAX_LINE_LEN];
    snprintf(request, sizeof request, "REGISTER %hu", datanode_port);

    int rc = send_line(client_fd, request);
    if (rc != 0) {
        fprintf(stderr, "[META] ERR failed to send register request\n");
        close(client_fd);
        return -1;
    }

    rc = recv_line(client_fd, response, MAX_LINE_LEN);
    if (rc != 0) {
        fprintf(stderr, "[META] ERR failed to receive response\n");
        close(client_fd);
        return -1;
    }

    if (strncmp(response, "ERR", 3) == 0) {
        fprintf(stderr, "[META] %s\n", response);
        close(client_fd);
        return -1;
    }

    int node_id = -1;
    if (sscanf(response, "REGISTER_OK %d", &node_id) != 1) {
        perror("[META] Invalid response");
        close(client_fd);
        return -1;
    }

    close(client_fd);
    return node_id;
}
