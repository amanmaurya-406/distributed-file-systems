#include <stdio.h>
#include <stdlib.h>

#include "database.h"
#include "logger.h"
#include "metadata.h"
#include "net.h"

int metadata_get(sqlite3 *db, int fd, char *request)
{
    char filename[MAX_NAME_LEN];
    char response[MAX_LINE_LEN];

    if (sscanf(request, "GET %255s", filename) != 1) {
        LOG_WARN(log_fp, "[META] Invalid request: %s", request);
        send_line(fd, "ERR bad-request");
        return -1;
    }

    FileInfo *file = fetch_fileinfo(db, filename);
    if (!file) {
        LOG_INFO(log_fp, "[META] File '%s' not found", filename);
        send_line(fd, "file-not-found");
        return -1;
    }

    snprintf(response, MAX_LINE_LEN, "GET_OK %zu %d", file->totalsize, file->chunk_count);
    LOG_INFO(log_fp, "[CLIENT ⬆] %s", response);

    if (send_line(fd, response) < 0) {
        LOG_WARN(log_fp, "[META] ERR failed to send response");
        free(file->chunks);
        free(file);
        return -1;
    }

    for (int i = 0; i < file->chunk_count; i++) {
        snprintf(response, MAX_LINE_LEN, "GET_FROM %s %hu %s", file->chunks[i].host.ip,
                 file->chunks[i].host.port, file->name);
        LOG_INFO(log_fp, "[CLIENT ⬆] %s", response);

        if (send_line(fd, response) < 0) {
            LOG_WARN(log_fp, "[META] ERR failed to send response");
            free(file->chunks);
            free(file);
            return -1;
        }
    }

    free(file->chunks);
    free(file);
    return 0;
}
