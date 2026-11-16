#ifndef DATABASE_H
#define DATABASE_H

#include <sqlite3.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include "utils.h"

typedef struct {
    int    id;
    Node   host;
    int    is_active;
    time_t last_heartbeat;
} NodeInfo;

typedef struct {
    Node   host;
    int    index;
    size_t size;
} ChunkInfo;

typedef struct {
    int        file_id;
    char       name[MAX_NAME_LEN];
    size_t     totalsize;
    int        chunk_count;
    ChunkInfo *chunks;
} FileInfo;

int find_node(int node_id);

sqlite3      *setup_db(const char *database);
sqlite3_stmt *prepare_stmts(sqlite3 *db, const char *query);

#define SQL_QUERY_SIZE 256

int   fetch_nodeid(sqlite3 *db, const char *ip, uint16_t port);
Node* fetch_nodeinfo(sqlite3* db, int node_id);
int   fetch_nodes(sqlite3 *db);

int       fetch_fileid(sqlite3 *db, const char *filename);
FileInfo* fetch_fileinfo(sqlite3 *db, const char *filename);
int       fetch_files(sqlite3 *db, FileInfo **files);

int insert_node(sqlite3 *db, const char *ip, uint16_t port);
int insert_file(sqlite3 *db, const char *filename, size_t filesize);
int insert_chunk(sqlite3 *db, int file_id, int node_id, int index, size_t size);

int delete_file(sqlite3 *db, const char *filename);
int delete_chunk(sqlite3 *db, int file_id);

int register_node(sqlite3 *db, const char *ip, uint16_t port);
int update_node(sqlite3 *db, int node_id, int is_active);

#endif
