#include <sqlite3.h>
#include <stdio.h>
#include <string.h>

#include "darray.h"
#include "database.h"
#include "logger.h"
#include "metadata.h"
#include "net.h"

int metadata_commit(sqlite3 *db, int fd, char *request, UploadContext* upload)
{
    char   filename[MAX_NAME_LEN];
    size_t filesize;

    if (sscanf(request, "COMMIT %255s %zu", filename, &filesize) != 2) {
        LOG_WARN(log_fp, "[META] Invalid request: %s", request);
        send_line(fd, "ERR bad-request");
        return -1;
    }

    /** No need to check these As if filename is invalid or file already exists
     * then PUT request failed and it will never reach till commit stage

    if (!valid_name(filename)) {
        fprintf(stderr, "[META] Invalid filename\n");
        send_line(fd, "ERR invalid-name");
        return -1;
    }

    if (fetch_file_id(db, filename) != -1) {
        fprintf(stderr, "[META] File already exists\n");
        send_line(fd, "ERR file-already-exists");
        return -1;
    }
    */

    // FIXME: If any commit fails try to commit again as file is
    // uploaded successfully to storage nodes
    int rc = insert_file(db, filename, filesize);
    if (rc == -1) {
        send_line(fd, "ERR file-commit-failed");
        return -1;
    }

    int file_id = fetch_fileid(db, filename);

    for (int i = 0; i < upload->location_count; i++) {
        int node_id = fetch_nodeid(db, upload->locations[i].ip, upload->locations[i].port);

        rc = insert_chunk(db, file_id, node_id, i, upload->chunk_sizes[i]);
        if (rc == -1) {
            send_line(fd, "ERR file-commit-failed-partially");
            arr_free(upload->locations);
            return -1;
        }
    }

    arr_free(upload->locations);
    send_line(fd, "COMMIT_OK");
    LOG_INFO(log_fp, "[CLIENT ⬆] COMMIT_OK");

    return 0;
}
