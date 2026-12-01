#ifndef METADATA_H
#define METADATA_H

#include <stdio.h>
#include <sqlite3.h>
#include <stddef.h>

#include "net.h"

extern FILE* log_fp;

typedef struct {
    int     location_count;
    Node*   locations;
    size_t* chunk_sizes;
} UploadContext;

int metadata_put(sqlite3* db, int fd, char *request, UploadContext* upload);
int metadata_commit(sqlite3 *db, int fd, char *request, UploadContext* upload);
int metadata_get(sqlite3 *db, int fd, char *request);
int metadata_delete(sqlite3 *db, int fd, char *request);
int metadata_list(sqlite3 *db, int fd);

#endif
