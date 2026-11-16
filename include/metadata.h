#ifndef METADATA_H
#define METADATA_H

#include <pthread.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <sys/types.h>
#include <unistd.h>
#include "database.h"
#include "utils.h"

extern int             node_count;
extern NodeInfo        nodes[MAX_NODES];
extern pthread_mutex_t db_mutex;

typedef struct {
    int     location_count;
    Node*   locations;
    size_t* chunk_sizes;
} UploadContext;

int  metadata_init(sqlite3 *db, const char *database);
void metadata_close(sqlite3 *db);

// enum Command { LIST, PUT, COMMIT, GET, DELETE };
int metadata_put(sqlite3* db, int fd, char *request, UploadContext* upload);
int metadata_commit(sqlite3 *db, int fd, char *request, UploadContext* upload);
int metadata_get(sqlite3 *db, int fd, char *request);
int metadata_delete(sqlite3 *db, int fd, char *request);
int metadata_list(sqlite3 *db, int fd);

#endif
