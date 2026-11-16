#include <stdio.h>
#include <stdlib.h>
#include "metadata.h"
#include "utils.h"

int metadata_get(sqlite3 *db, int fd, char *request)
{
    char filename[MAX_NAME_LEN];
    char response[MAX_LINE_LEN];

    if (sscanf(request, "GET %255s", filename) != 1) {
        fprintf(stderr, "[META] Invalid GET request\n");
        send_line(fd, "ERR invalid-request");
        return -1;
    }

    FileInfo *file = fetch_fileinfo(db, filename);
    if (!file) {
        fprintf(stderr, "[META] File not found\n");
        send_line(fd, "ERR file-not-found");
        return -1;
    }

    snprintf(response, MAX_LINE_LEN, "GET_OK %zu %d", file->totalsize, file->chunk_count);
    if (send_line(fd, response) < 0) {
        fprintf(stderr, "ERR failed to send response\n");
        free(file->chunks);
        free(file);
        return -1;
    }

    for (int i = 0; i < file->chunk_count; i++) {
        snprintf(response, MAX_LINE_LEN, "GET_FROM %s %hu %s", file->chunks[i].host.ip,
                 file->chunks[i].host.port, file->name);
        if (send_line(fd, response) < 0) {
            fprintf(stderr, "ERR failed to send response\n");
            free(file->chunks);
            free(file);
            return -1;
        }
    }

    free(file->chunks);
    free(file);
    return 0;
}
