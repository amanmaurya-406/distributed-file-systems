#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include "net.h"

typedef struct {
    int    index;                // Index of chunk, used to recover back the original order
    size_t size;                 // Chunk size
    char   local[MAX_NAME_LEN];  // Local filename
    char   remote[MAX_NAME_LEN]; // Remote filename
    Node  host;                  // Stores host info, where chunk is stored
    off_t offset;                // offset of this chunk in original file
} ChunkInfo;

static void  print_usage(const char *program);
static void* upload_chunk(void *arg);
static void* download_chunk(void *arg);
static int   metadata_request(Node *meta, const char *request, char *response);

static int ls(Node *meta);
static int put(Node *meta, const char *localfile, const char *remote_name);
static int get(Node *meta, const char *remotefile, const char *local_name);
static int rm(Node *meta, const char *remotefile);

int main(int argc, char **argv)
{
    char    *md_ip   = METADATA_DEFAULT_IP;
    uint16_t md_port = METADATA_DEFAULT_PORT;
    int      i       = 1;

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
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (i >= argc) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    char *cmd  = argv[i++];
    Node  meta; 
    strcpy(meta.ip, md_ip);
    meta.port = md_port;

    if (!strcmp(cmd, "list") && i == argc) {
        return ls(&meta);
    }

    if (!strcmp(cmd, "upload") && i + 1 < argc) {
        return put(&meta, argv[i], argv[i + 1]);
    }

    if (!strcmp(cmd, "download") && i + 1 < argc) {
        return get(&meta, argv[i], argv[i + 1]);
    }

    if (!strcmp(cmd, "remove") && i < argc) {
        return rm(&meta, argv[i]);
    }

    print_usage(argv[0]);
    return EXIT_FAILURE;
}

static void print_usage(const char *program)
{
    const char *options[] = {
        "list",
        "upload LOCAL_FILE REMOTE_NAME",
        "download REMOTE_NAME LOCAL_FILE",
        "remove REMOTE_NAME",
    };

    int options_size = sizeof(options) / sizeof(options[0]);

    printf("Usage: %s [-h METADATA_IP] [-p METADATA_PORT] <OPTIONS>\n", program);
    printf("\nOptions:\n");

    for (int i = 0; i < options_size; i++) {
        printf("    %s\n", options[i]);
    }
}

void *upload_chunk(void *arg)
{
    ChunkInfo *chunk = (ChunkInfo *)arg;
    char       request[MAX_LINE_LEN], response[MAX_LINE_LEN];
    int        status = 1;
    int        in;
    ssize_t    n;
    size_t     left = chunk->size;
    char       buf[left];

    int client_fd = connect_to(&chunk->host);
    if (client_fd < 0) {
        fprintf(stderr, "[DATANODE] ERR host-unreachable\n");
        goto cleanup;
    }

    snprintf(request, sizeof request, "PUT %s %zu", chunk->remote, chunk->size);

    if (send_line(client_fd, request) == -1) {
        fprintf(stderr, "[DATANODE] ERR failed-to-send-upload-request\n");
        goto cleanup;
    }
    else if (recv_line(client_fd, response, sizeof response) == -1) {
        fprintf(stderr, "[DATANODE] ERR failed-to-receive-response\n");
        goto cleanup;
    }
    else if (strncmp(response, "ERR", 3) == 0) {
        fprintf(stderr, "[DATANODE] %s\n", response);
        goto cleanup;
    }

    // response is "READY"
    in = open(chunk->local, O_RDONLY);
    if (in < 0) {
        perror("open");
        goto cleanup;
    }

    lseek(in, chunk->offset, SEEK_SET);

    while ((n = read(in, buf, left)) > 0) {
        if (send_all(client_fd, buf, (size_t)n) == -1) {
            fprintf(stderr, "[DATANODE] ERR failed-to-send-file-chunk\n");
            break;
        }

        left -= n;
    }

    close(in);

    if (n < 0) {
        perror("failed to read input file");
        goto cleanup;
    }

    if (recv_line(client_fd, response, sizeof response) == -1) {
        fprintf(stderr, "[DATANODE] ERR failed-to-receive-response\n");
        goto cleanup;
    }
    else if (strncmp(response, "ERR", 3) == 0) {
        fprintf(stderr, "[DATANODE] %s\n", response);
        goto cleanup;
    }

    // response is "STORE_COMPLETED"
    status = 0;

    cleanup:
    free(chunk);
    close(client_fd);
    return (void *)(intptr_t)status;
}

typedef struct {
    char* data;
    size_t size;
} ChunkData;

static void* download_chunk(void *arg)
{
    ChunkInfo* chunk = (ChunkInfo*)arg;

    char request[MAX_LINE_LEN], response[MAX_LINE_LEN];
    snprintf(request, MAX_LINE_LEN, "GET %s", chunk->remote);

    int client_fd = metadata_request(&chunk->host, request, response);
    if (client_fd == -1) {
        free(chunk);
        return NULL;
    }

    size_t chunk_size;

    if (sscanf(response, "GET_OK %zu", &chunk_size) != 1) {
        fprintf(stderr, "[DATANODE] %s\n", response);
        free(chunk);
        return NULL;
    }

    char* buf = malloc(chunk_size * sizeof(char) + 1);
    if (!buf) {
        perror("malloc");
        free(chunk);
        return NULL;
    }

    if (recv_all(client_fd, buf, chunk_size) < 0) {
        fprintf(stderr, "[DATANODE] failed to receive full chunk\n");
        free(chunk);
        free(buf);
        return NULL;
    }

    buf[chunk_size] = '\0';
    free(chunk);

    ChunkData* chunkdata = malloc(sizeof(ChunkData));
    if (!chunkdata) {
        perror("malloc");
        free(buf);
        return NULL;
    }

    chunkdata->data = buf;
    chunkdata->size = chunk_size;

    return chunkdata;
}

static int metadata_request(Node *meta, const char *request, char *response)
{
    int client_fd = connect_to(meta);
    if (client_fd < 0) {
        fprintf(stderr, "[META] ERR host-unreachable\n");
        return -1;
    }

    int rc = send_line(client_fd, request);
    if (rc == -1) {
        fprintf(stderr, "[META] ERR failed-to-send-request\n");
        close(client_fd);
        return -1;
    }

    rc = recv_line(client_fd, response, MAX_LINE_LEN);
    if (rc == -1) {
        fprintf(stderr, "[META] ERR failed-to-receive-response\n");
        close(client_fd);
        return -1;
    }

    return client_fd;
}

static int ls(Node *meta)
{
    char request[MAX_LINE_LEN] = "LIST";
    char response[MAX_LINE_LEN];
    int file_count = 0;

    int client_fd = metadata_request(meta, request, response);
    if (client_fd == -1) { return -1; }

    if (sscanf(response, "LIST_OK %d", &file_count) != 1) {
        fprintf(stderr, "[META] BAD_RESPONSE: %s\n", response);
        return -1;
    }

    char   filename[MAX_NAME_LEN];
    size_t filesize;

    printf("╭────────────────┬────────╮\n");
    printf("│    filename    │  size  │\n");
    printf("╞════════════════╪════════╡\n");

    for (int i = 0; i < file_count; i++) {
        int rc = recv_line(client_fd, response, sizeof response);
        if (rc == -1) {
            fprintf(stderr, "[CLIENT] Failed to receive response\n");
            continue;
        }

        if (sscanf(response, "LIST %s %zu", filename, &filesize) != 2) {
            fprintf(stderr, "[META] BAD_RESPONSE: %s\n", response);
            continue;
        }

        printf("│ %-14s │ %6zu │\n", filename, filesize);
    }

    printf("╰────────────────┴────────╯\n");

    recv_line(client_fd, response, sizeof response);
    if (strcmp(response, "LIST_END") != 0) {
        fprintf(stderr, "[META] Invalid end marker\n");
    }

    close(client_fd);
    return 0;
}

static int put(Node *meta, const char *localfile, const char *remote_name)
{
    struct stat st;
    if (stat(localfile, &st) < 0 || !S_ISREG(st.st_mode)) {
        perror("local file");
        return -1;
    }

    size_t localfile_size = (size_t)st.st_size;
    int    chunk_count    = 0;
    char   request[MAX_LINE_LEN], response[MAX_LINE_LEN];

    snprintf(request, sizeof request, "PUT %s %zu", remote_name, localfile_size);

    int client_fd = metadata_request(meta, request, response);
    if (client_fd == -1) { return -1; }

    if (sscanf(response, "PUT_OK %d", &chunk_count) != 1) {
        fprintf(stderr, "[META] %s\n", response);
        close(client_fd);
        return -1;
    }

    pthread_t threads[chunk_count];
    off_t     offset = 0;
    bool      failed = false;

    for (int i = 0; i < chunk_count; i++) {
        if (recv_line(client_fd, response, MAX_LINE_LEN) < 0) {
            fprintf(stderr, "[META] %s\n", response);
            failed = true;
            break;
        }

        ChunkInfo *chunk = malloc(sizeof(ChunkInfo));
        if (!chunk) {
            perror("malloc");
            failed = true;
            break;
        }

        if (sscanf(response, "STORE %s %hu %zu", chunk->host.ip, &chunk->host.port, &chunk->size) != 3) {
            fprintf(stderr, "[META] %s\n", response);
            free(chunk);
            failed = true;
            break;
        }

        strcpy(chunk->local, localfile);
        strcpy(chunk->remote, remote_name);
        chunk->index  = i;
        chunk->offset = offset;

        offset += (off_t)chunk->size;

        int rc = pthread_create(&threads[i], NULL, upload_chunk, chunk);
        if (rc != 0) {
            fprintf(stderr, "[CLIENT] ERR Failed to create upload thread: %s\n", strerror(rc));
            free(chunk);
            failed = true;
            break;
        }
    }

    // FIXME: if thread above loop breaks, then we have not created chunk_count
    // number of threads but we are joing it - 
    // ==34601==ERROR: AddressSanitizer: Joining already joined thread, aborting
    for (int i = 0; i < chunk_count; i++) {
        void *retval = NULL;

        int rc = pthread_join(threads[i], &retval);
        if (rc != 0 || (intptr_t)retval != 0) { failed = true; }
    }


    if (failed) {
        // FIXME: Tell metadata that full file upload is failed if some
        // chunks are uploaded then delete them from storage nodes.
        // Metadata already knows the storage node locations.

        close(client_fd);
        return -1;
    }

    snprintf(request, sizeof request, "COMMIT %s %zu", remote_name, localfile_size);

    if (send_line(client_fd, request) < 0) {
        fprintf(stderr, "[CLIENT] ERR failed to send commit request\n");
        close(client_fd);
        return -1;
    }

    if (recv_line(client_fd, response, MAX_LINE_LEN) < 0) {
        fprintf(stderr, "[CLIENT] ERR failed to receive response\n");
        close(client_fd);
        return -1;
    }

    close(client_fd);

    if (strncmp(response, "ERR", 3) == 0) {
        fprintf(stderr, "[META] %s\n", response);
        return -1;
    }

    // response is "COMMIT_OK"
    printf("Uploaded %s as %s (%zu bytes)\n", localfile, remote_name, localfile_size);
    return 0;
}

static int get(Node *meta, const char *remotefile, const char *local_name)
{
    char request[512], response[512];
    snprintf(request, sizeof request, "GET %s", remotefile);

    int client_fd = metadata_request(meta, request, response);
    if (client_fd == -1) { return -1; }

    int chunk_count;
    size_t totalsize;
    bool failed = false;

    if (sscanf(response, "GET_OK %zu %d", &totalsize, &chunk_count) != 2) {
        fprintf(stderr, "[META] %s\n", response);
        close(client_fd);
        return -1;
    }

    pthread_t threads[chunk_count];

    for (int i = 0; i < chunk_count; i++) {

        if (recv_line(client_fd, response, MAX_LINE_LEN) < 0) {
            fprintf(stderr, "[CLIENT] ERR failed to receive resonse\n");
            close(client_fd);
            failed = true;
            break;
        }

        ChunkInfo* chunk = malloc(sizeof(ChunkInfo));
        if (!chunk) {
            perror("malloc");
            failed = true;
            close(client_fd);
            break;
        }

        if (sscanf(response, "GET_FROM %15s %hu %255s", chunk->host.ip, &chunk->host.port, chunk->remote) != 3) {
            fprintf(stderr, "[META] %s\n", response);
            close(client_fd);
            failed = true;
            free(chunk);
            break;
        }

        int rc = pthread_create(&threads[i], NULL, download_chunk, chunk);
        if (rc != 0) {
            fprintf(stderr, "[CLIENT] ERR failed to create download thread: %s\n", strerror(rc));
            free(chunk);
            failed = true;
            break;
        }
    }

    void* retval[chunk_count];

    for (int i = 0; i < chunk_count; i++) {
        int rc = pthread_join(threads[i], &retval[i]);
        if (rc != 0 || retval[i] == NULL) { failed = true; }
    }

    if (failed) {
        for (int i = 0; i < chunk_count; i++) {
            free(retval[i]);
        }

        printf("Failed to download file\n");
        return -1;
    }

    int out = open(local_name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        perror("output");
        close(client_fd);
        return -1;
    }

    size_t filesize = 0;

    for (int i = 0; i < chunk_count; i++) {
        ChunkData *buffer = retval[i];

        if (buffer) {
            size_t written = 0;

            while (written < buffer->size) {
                ssize_t n = write(
                        out,
                        buffer->data + written,
                        buffer->size - written
                        );

                if (n <= 0) {
                    failed = true;
                    break;
                }

                written += (size_t)n;
            }

            filesize += written;

            free(buffer->data);
            free(buffer);
        }
    }

    close(out);
    close(client_fd);

    if ((size_t)filesize != totalsize) {
        printf("Failed to download file\n");
    }

    printf("Downloaded %s to %s (%zu bytes)\n", remotefile, local_name, totalsize);

    return 0;
}

static int rm(Node *meta, const char *remotefile)
{
    char request[512], response[512];
    snprintf(request, sizeof request, "DELETE %s", remotefile);

    int client_fd = metadata_request(meta, request, response);
    if (client_fd == -1) { return -1; }

    close(client_fd);

    if (strcmp(response, "DELETE_OK") == 0) {
        printf("Deleted %s successfully\n", remotefile);
        return 0;
    }

    if (strncmp(response, "ERR", 3) == 0) {
        fprintf(stderr, "[META] %s\n", response);
    }
    else {
        printf("[META] %s\n", response);
    }

    return -1;
}
