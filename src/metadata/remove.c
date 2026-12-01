#include <errno.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "database.h"
#include "logger.h"
#include "metadata.h"
#include "net.h"

typedef struct {
    char*      filename;
    ChunkInfo* chunk;
} DeleteArgs;

static void* delete_request(void *arg)
{
    DeleteArgs* d_arg  = (DeleteArgs *)arg;
    int status = 1;

    int client_fd = connect_to(&(d_arg->chunk->host));
    if (client_fd == -1) {
        LOG_ERROR(log_fp, "[DATANODE] ERR host-unreachable");
        goto cleanup;
    }

    char request[MAX_LINE_LEN], response[MAX_LINE_LEN];
    snprintf(request, sizeof request, "DELETE %s", d_arg->filename);

    if (send_line(client_fd, request) == -1) {
        LOG_ERROR(log_fp, "[DATANODE] ERR failed-to-send-request\n");
        goto cleanup;
    }

    if (recv_line(client_fd, response, sizeof response) == -1) {
        LOG_ERROR(log_fp, "[DATANODE] ERR failed-to-receive-response\n");
        goto cleanup;
    }

    if (strncmp(response, "ERR", 3) == 0) {
        LOG_ERROR(log_fp, "[DATANODE] %s\n", response);
        goto cleanup;
    }

    // response id "DELETE_OK"
    status = 0;

    cleanup:
    close(client_fd);
    free(d_arg);

    return (void *)(intptr_t)status;
}

int metadata_delete(sqlite3 *db, int fd, char *request)
{
    char filename[MAX_NAME_LEN];

    if (sscanf(request, "DELETE %255s", filename) != 1) {
        LOG_ERROR(log_fp, "[CLIENT] ERR Invalid request: %s", request);
        send_line(fd, "ERR bad-request");
        return -1;
    }

    if (!is_valid_name(filename)) {
        LOG_ERROR(log_fp, "[CLIENT] ERR Invalid filename: %s", filename);
        send_line(fd, "ERR invalid-filename");
        return -1;
    }

    FileInfo *file = fetch_fileinfo(db, filename);
    if (!file) {
        LOG_INFO(log_fp, "[CLIENT] File '%s' not found", filename);
        send_line(fd, "file-not-found");
        return -1;
    }

    int  started = 0;
    bool failed  = false;
    pthread_t datanode_thread[file->chunk_count];

    // Create deletion threads
    for (int i = 0; i < file->chunk_count; i++) {

        DeleteArgs *d_arg = malloc(sizeof(DeleteArgs));
        if (!d_arg) {
            LOG_ERROR(log_fp, "malloc: %s", strerror(errno));
            failed = true;
            break;
        }

        d_arg->filename = file->name;
        d_arg->chunk    = &file->chunks[i];

        int rc = pthread_create(&datanode_thread[i], NULL, delete_request, d_arg);
        if (rc != 0) {
            LOG_ERROR(log_fp, "[META] Failed to create deletion thread: %s", strerror(rc));
            free(d_arg);
            failed = true;
            break;
        }

        started++;
    }

    // Wait for every successfully created thread
    for (int i = 0; i < started; i++) {
        void *retval = NULL;

        int rc = pthread_join(datanode_thread[i], &retval);
        if (rc != 0 || (intptr_t)retval != 0) { failed = true; }
    }

    if (failed) {
        // FIXME: Full deletion failed, recover partially deleted file chunks
        send_line(fd, "ERR failed-to-delete-file");
        return -1;
    }

    if (delete_file(db, filename) == -1) {
        // FIXME: Mark file as deleted in database or try again to delete that entry

        // Do we really need to send this or we should send deleted successfully
        // send_line(fd, "ERR failed to delete record");
        // return -1;
    }

    LOG_INFO(log_fp, "[CLIENT ⬆] DELETE_OK");

    if (send_line(fd, "DELETE_OK") < 0) {
        LOG_ERROR(log_fp, "[META] Sending DELETE_OK failed");
        return -1;
    }

    return 0;
}
