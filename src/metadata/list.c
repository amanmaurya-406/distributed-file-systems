#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include "database.h"
#include "metadata.h"
#include "utils.h"

int metadata_list(sqlite3 *db, int fd)
{
    int rc = send_line(fd, "READY");
    if (rc == -1) {
        fprintf(stderr, "Sending READY state failed\n");
        return -1;
    }

    char request[MAX_LINE_LEN];
    FileInfo* files = NULL;

    int file_count = fetch_files(db, &files);

    for (int i = 0; i < file_count; i++) {
        snprintf(request, MAX_LINE_LEN, "%.255s %zu", files[i].name,
                files[i].totalsize);

        if (send_line(fd, request) < 0) {
            fprintf(stderr, "Sending available files failed\n");
            free(files);
            return -1;
        }
    }

    free(files);
    send_line(fd, "END");
    return 0;
}
