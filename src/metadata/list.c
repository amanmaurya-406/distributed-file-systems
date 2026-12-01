#include <sqlite3.h>
#include <stdio.h>

#include "darray.h"
#include "database.h"
#include "logger.h"
#include "metadata.h"
#include "net.h"

int metadata_list(sqlite3 *db, int fd)
{
    char response[MAX_LINE_LEN];
    FileInfo* files = fetch_files(db);

    snprintf(response, MAX_LINE_LEN, "LIST_OK %d", arr_len(files));
    LOG_INFO(log_fp, "[CLIENT ⬆] %s", response);

    if (send_line(fd, response) < 0) {
        LOG_ERROR(log_fp, "[META] Sending LIST count failed");
        return -1;
    }

    for (int i = 0; i < arr_len(files); i++) {
        snprintf(response, MAX_LINE_LEN, "LIST %.255s %zu", files[i].name, files[i].totalsize);
        LOG_INFO(log_fp, "[CLIENT ⬆] %s", response);

        if (send_line(fd, response) < 0) {
            LOG_ERROR(log_fp, "[META] Sending available files failed");
            arr_free(files);
            return -1;
        }
    }

    arr_free(files);

    LOG_INFO(log_fp, "[CLIENT ⬆] LIST_END");

    if (send_line(fd, "LIST_END") < 0) {
        LOG_ERROR(log_fp, "[META] Sending LIST_END failed");
        return -1;
    }

    return 0;
}
