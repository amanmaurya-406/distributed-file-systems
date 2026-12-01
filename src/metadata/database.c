#define _POSIX_C_SOURCE 200809L

#include <pthread.h>
#include <sqlite3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "darray.h"
#include "database.h"
#include "net.h"

pthread_mutex_t db_mutex = PTHREAD_MUTEX_INITIALIZER;

sqlite3 *setup_db(const char *database)
{
    sqlite3 *db;

    int rc = sqlite3_open(database, &db);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "[DATABASE] Unable to open '%s': %s\n", database, sqlite3_errmsg(db));
        sqlite3_close(db);
        return NULL;
    }

    rc = sqlite3_exec(db, "PRAGMA foreign_keys = ON;", NULL, NULL, NULL);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "[DATABASE] Cannot enable foreign keys: %s\n", sqlite3_errmsg(db));
        sqlite3_close(db);
        return NULL;
    }

    return db;
}

sqlite3_stmt *prepare_stmts(sqlite3 *db, const char *query)
{
    sqlite3_stmt *stmt = NULL;

    int rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "[DATABASE] SQLite error: %s (code: %d, extended: %d)\n",
                         sqlite3_errmsg(db), rc, sqlite3_extended_errcode(db));
        return NULL;
    }

    return stmt;
}

// ============================================================================
//    FETCH COLUMNS FROM SQLITE DATABASE
// ============================================================================

int fetch_nodeid(sqlite3 *db, const char *ip, uint16_t port)
{
    const char* select_sql = "SELECT id FROM nodes WHERE ip = ? AND port = ?";

    sqlite3_stmt *stmt = prepare_stmts(db, select_sql);
    if (!stmt) { return -1; }

    sqlite3_bind_text(stmt, 1, ip, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, port);

    int rc      = sqlite3_step(stmt);
    int node_id = -1;

    if (rc == SQLITE_ROW) { node_id = sqlite3_column_int(stmt, 0); }

    sqlite3_finalize(stmt);
    return node_id;
}

Node* fetch_node(sqlite3* db, int node_id)
{
    const char* select_sql = "SELECT ip, port FROM nodes WHERE id = ?;";

    sqlite3_stmt* stmt = prepare_stmts(db, select_sql);
    if (!stmt) { return NULL; }

    sqlite3_bind_int(stmt, 1, node_id);

    int rc = sqlite3_step(stmt);
    if (rc != SQLITE_ROW) {
        // No records found
        sqlite3_finalize(stmt);
        return NULL;
    }

    Node* node = malloc(sizeof(Node));
    if (!node) {
        perror("malloc");
        return NULL;
    }

    strcpy(node->ip, (const char*)sqlite3_column_text(stmt, 0));
    node->port = sqlite3_column_int(stmt, 1);

    sqlite3_finalize(stmt);
    return node;
}

Node* fetch_nodes(sqlite3 *db, int status)
{
    char select_sql[SQL_QUERY_SIZE] = "SELECT id, ip, port, is_active FROM nodes";

    if (status != All) {
        strcat(select_sql, " WHERE is_active = ?;");
    }

    sqlite3_stmt *stmt = prepare_stmts(db, select_sql);
    if (!stmt) { return NULL; }

    if (status != All) {
        sqlite3_bind_int(stmt, 1, status);
    }

    Node* nodes = NULL;
    int rc;

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        const char *ip = (const char *)sqlite3_column_text(stmt, 1);
        if (!ip) {
            fprintf(stderr, "[DATABASE] Failed to fetch IP\n");
            sqlite3_finalize(stmt);
            arr_free(nodes);
            return NULL;
        }

        Node node;
        strcpy(node.ip, ip);
        node.id = sqlite3_column_int(stmt, 0);
        node.port = (uint16_t)sqlite3_column_int(stmt, 2);
        node.is_active = sqlite3_column_int(stmt, 3);

        arr_push(nodes, node);
    }

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to fetch nodes: %s\n", sqlite3_errmsg(db));
        arr_free(nodes);
        return NULL;
    }

    return nodes;
}


int fetch_fileid(sqlite3 *db, const char *filename)
{
    char select_sql[SQL_QUERY_SIZE] = "SELECT id FROM files "
                                      "WHERE name = ?";

    sqlite3_stmt *stmt = prepare_stmts(db, select_sql);
    if (!stmt) { return -1; }

    sqlite3_bind_text(stmt, 1, filename, -1, SQLITE_TRANSIENT);

    int rc      = sqlite3_step(stmt);
    int file_id = -1;

    if (rc == SQLITE_ROW) { file_id = sqlite3_column_int(stmt, 0); }

    sqlite3_finalize(stmt);
    return file_id;
}

FileInfo* fetch_fileinfo(sqlite3* db, const char* filename)
{
    FileInfo* file = malloc(sizeof(FileInfo));
    if (!file) {
        perror("malloc");
        return NULL;
    }

    char select_sql[SQL_QUERY_SIZE] = "SELECT id, size FROM files WHERE name = ?";

    sqlite3_stmt *stmt = prepare_stmts(db, select_sql);
    if (!stmt) {
        free(file);
        return NULL;
    }

    sqlite3_bind_text(stmt, 1, filename, -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        free(file);
        return NULL;
    }

    file->file_id = sqlite3_column_int(stmt, 0);

    strcpy(file->name, filename);
    file->totalsize = sqlite3_column_int(stmt, 1);

    sqlite3_finalize(stmt);


    snprintf(select_sql, SQL_QUERY_SIZE, "SELECT node_id, chunk_index, size FROM chunks WHERE file_id = ? ORDER By chunk_index ASC");

    stmt = prepare_stmts(db, select_sql);
    if (!stmt) {
        free(file);
        return NULL;
    }

    sqlite3_bind_int(stmt, 1, file->file_id);

    ChunkInfo *chunks = NULL;
    int count    = 0;
    int capacity = 0;

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count == capacity) {
            int new_capacity = (capacity) ? capacity * 2 : 8;

            ChunkInfo *tmp = realloc(chunks, new_capacity * sizeof(ChunkInfo));
            if (!tmp) { goto error; }

            chunks   = tmp;
            capacity = new_capacity;
        }

        memset(&chunks[count], 0, sizeof(chunks[count]));

        int node_id = sqlite3_column_int(stmt, 0);
        chunks[count].index = sqlite3_column_int(stmt, 1);
        chunks[count].size = sqlite3_column_int(stmt, 2);
        chunks[count].host = *fetch_node(db, node_id);

        count++;
    }

    sqlite3_finalize(stmt);
    file->chunk_count = count;
    file->chunks = chunks;
    return file;

    error:
    free(chunks);
    free(file);
    sqlite3_finalize(stmt);
    return NULL;
}

FileInfo* fetch_files(sqlite3 *db)
{
    const char *count_sql = "SELECT name, size FROM files;";

    sqlite3_stmt *stmt = prepare_stmts(db, count_sql);
    if (!stmt) { return NULL; }

    FileInfo* files = NULL;
    int rc;

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        FileInfo file;

        const char* name = (const char*)sqlite3_column_text(stmt, 0);
        if (!name) {
            fprintf(stderr, "[DATABASE] Failed to fetch IP\n");
            sqlite3_finalize(stmt);
            arr_free(files);
            return NULL;
        }

        strcpy(file.name, name);
        file.totalsize = sqlite3_column_int64(stmt, 1);

        arr_push(files, file);
    }

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to fetch files: %s\n", sqlite3_errmsg(db));
        arr_free(files);
        return NULL;
    }

    return files;
}

// ============================================================================
//    INSERTION IN SQLITE DATABASE
// ============================================================================

int insert_node(sqlite3 *db, const char *ip, uint16_t port)
{
    const char *insert_sql = "INSERT INTO nodes (ip, port) VALUES (?, ?);";

    sqlite3_stmt *stmt = prepare_stmts(db, insert_sql);
    if (!stmt) { return -1; }

    sqlite3_bind_text(stmt, 1, ip, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, port);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to insert node: %s\n", sqlite3_errmsg(db));
        return -1;
    }

    return 0;
}

int insert_file(sqlite3 *db, const char *filename, size_t filesize)
{
    const char *insert_sql = "INSERT INTO files (name, size) VALUES (?, ?);";

    sqlite3_stmt *stmt = prepare_stmts(db, insert_sql);
    if (!stmt) {
        printf("Ohh yehh\n");
        return -1;
    }

    sqlite3_bind_text(stmt, 1, filename, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)filesize);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to insert file: %s\n", sqlite3_errmsg(db));
        return -1;
    }

    return 0;
}

int insert_chunk(sqlite3 *db, int file_id, int node_id, int index, size_t size)
{
    const char *insert_sql =
        "INSERT INTO chunks (file_id, node_id, chunk_index, size) "
        "VALUES (?, ?, ?, ?);";

    sqlite3_stmt *stmt = prepare_stmts(db, insert_sql);
    if (!stmt) { return -1; }

    sqlite3_bind_int(stmt, 1, file_id);
    sqlite3_bind_int(stmt, 2, node_id);
    sqlite3_bind_int(stmt, 3, index);
    sqlite3_bind_int64(stmt, 4, (sqlite3_int64)size);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to insert chunk: %s\n", sqlite3_errmsg(db));
        return -1;
    }

    return 0;
}

// ============================================================================
//    DELETION FROM SQLITE DATABASE
// ============================================================================

int delete_node(sqlite3* db, int node_id)
{
    const char* delete_sql = "DELETE FROM nodes WHERE id = ?;";

    sqlite3_stmt* stmt = prepare_stmts(db, delete_sql);
    if (!stmt) { return -1; }

    sqlite3_bind_int(stmt, 1, node_id);

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to delete node %d: %s (code: %d)\n",
                node_id, sqlite3_errmsg(db), rc);

        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);
    return 0;
}

int delete_file(sqlite3 *db, const char *filename)
{
    const char* delete_sql = "DELETE FROM files WHERE name = ?;";

    sqlite3_stmt *stmt = prepare_stmts(db, delete_sql);
    if (!stmt) { return -1; }

    sqlite3_bind_text(stmt, 1, filename, -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to delete file %s: %s (code: %d)\n", filename, sqlite3_errmsg(db), rc);

        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);
    return 0;
}

int delete_chunk(sqlite3 *db, int file_id)
{
    const char* delete_sql = "DELETE FROM chunks WHERE file_id = ?;";

    sqlite3_stmt *stmt = prepare_stmts(db, delete_sql);
    if (!stmt) { return -1; }

    sqlite3_bind_int(stmt, 1, file_id);

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to delete chunk associated with file id %d: %s (code: %d)\n", file_id, sqlite3_errmsg(db), rc);

        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);
    return 0;
}

// ============================================================================
//    UPDATE AND REGISTER DATANODE IN SQLITE DATABASE
// ============================================================================

int register_node(sqlite3 *db, const char *ip, uint16_t port, int is_active)
{
    // Verify IP is valid or not
    if (is_valid_ip(ip) == -1) {
        return -1;
    }

    const char *insert_sql =
        "INSERT INTO nodes (ip, port, is_active, last_heartbeat) "
        "VALUES (?, ?, ?, ?) "
        "ON CONFLICT(ip, port) DO UPDATE "
        "SET is_active = excluded.is_active, "
        "last_heartbeat = excluded.last_heartbeat "
        "RETURNING id;";

    pthread_mutex_lock(&db_mutex);

    sqlite3_stmt *stmt = prepare_stmts(db, insert_sql);
    if (!stmt) {
        pthread_mutex_unlock(&db_mutex);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, ip, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, port);
    sqlite3_bind_int(stmt, 3, is_active);
    sqlite3_bind_int64(stmt, 4, (sqlite3_int64)time(NULL));

    int node_id = -1;

    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        node_id = sqlite3_column_int(stmt, 0);
    }
    else {
        fprintf(stderr, "[DATABASE] Failed to register node: %s:%hu: %s\n",
                ip, port, sqlite3_errmsg(db));
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(&db_mutex);

    return node_id;
}

int update_node(sqlite3 *db, int node_id, int is_active)
{
    const char *update_sql =
        "UPDATE nodes "
        "SET is_active = ?, last_heartbeat = ? "
        "WHERE id = ?;";

    pthread_mutex_lock(&db_mutex);

    sqlite3_stmt *stmt = prepare_stmts(db, update_sql);
    if (!stmt) {
        pthread_mutex_unlock(&db_mutex);
        return -1;
    }

    time_t now = time(NULL);

    sqlite3_bind_int(stmt, 1, is_active);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)now);
    sqlite3_bind_int(stmt, 3, node_id);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    pthread_mutex_unlock(&db_mutex);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to update table: %s\n", sqlite3_errmsg(db));
        return -1;
    }

    return 0;
}

int deactivate_inactive_nodes(sqlite3 *db)
{
    const char* deactivate_sql =
        "UPDATE nodes "
        "SET is_active = 0 "
        "WHERE is_active = 1 "
        "AND (? - last_heartbeat) > 15;";

    pthread_mutex_lock(&db_mutex);

    sqlite3_stmt* stmt = prepare_stmts(db, deactivate_sql);
    if (!stmt) {
        pthread_mutex_unlock(&db_mutex);
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)time(NULL));

    int rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        fprintf(stderr, "[DATABASE] Failed to update inactivity status: %s\n", sqlite3_errmsg(db));
    }

    sqlite3_finalize(stmt);

    pthread_mutex_unlock(&db_mutex);

    return (rc == SQLITE_DONE) ? 0 : -1;
}
