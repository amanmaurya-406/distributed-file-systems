#include <sqlite3.h>
#include <stdio.h>

#include "darray.h"
#include "database.h"
#include "metadata.h"
#include "net.h"

int metadata_list(sqlite3 *db, int fd)
{
    char response[MAX_LINE_LEN];
    FileInfo* files = fetch_files(db);

    snprintf(response, MAX_LINE_LEN, "LIST_OK %d", arr_len(files));

    printf("[CLIENT ⬆] %s\n", response);
    if (send_line(fd, response) < 0) {
        fprintf(stderr, "[META] Sending LIST count failed\n");
        return -1;
    }

    for (int i = 0; i < arr_len(files); i++) {
        snprintf(response, MAX_LINE_LEN, "LIST %.255s %zu", files[i].name,
                files[i].totalsize);

        printf("[CLIENT ⬆] %s\n", response);
        if (send_line(fd, response) < 0) {
            fprintf(stderr, "[META] Sending available files failed\n");
            arr_free(files);
            return -1;
        }
    }

    arr_free(files);

    printf("[CLIENT ⬆] LIST_END\n");
    if (send_line(fd, "LIST_END") < 0) {
        fprintf(stderr, "[META] Sending LIST_END failed\n");
        return -1;
    }

    return 0;
}
