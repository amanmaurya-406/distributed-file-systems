#define _POSIX_C_SOURCE 200112L

#include <netdb.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "database.h"
#include "metadata.h"
#include "utils.h"

static void  list_nodes(void);
static void  user_request(sqlite3 *, int, char *, UploadContext *);
static void  datanode_register(sqlite3 *, int, char *);
static int   datanode_heartbeat(sqlite3 *, int, char *);
static void  usage(const char *);
static void* client_handler(void *);
static void* monitor_activity(void *);

typedef struct {
    int      client_fd;
    sqlite3* db;
} ClientArgs;

// FIXME: Before terminating the program update nodes is_active status to `inactive`
int main(int argc, char **argv)
{
    // Default configuration
    uint16_t port = METADATA_DEFAULT_PORT;
    const char* database = "metadata.db";
    int list_mode = 0;

    // Parse arguments
    for (int i = 1; i < argc; i++) {

        if (strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return EXIT_SUCCESS;
        }

        else if (strcmp(argv[i], "-l") == 0) {
            list_mode = 1;
        }

        else if (strcmp(argv[i], "-p") == 0) {

            if (i + 1 >= argc) {
                usage(argv[0]);
                return EXIT_FAILURE;
            }

            char *end;
            long value = strtol(argv[++i], &end, 10);

            if (*end != '\0' || value < 1 || value > UINT16_MAX) {
                fprintf(stderr, "Invalid port number\n");
                return EXIT_FAILURE;
            }

            port = (uint16_t)value;
        }

        else {
            database = argv[i];
        }
    }

    // Load database
    sqlite3* db = setup_db(database);
    if (!db) { return EXIT_FAILURE; }

    // Fetch available nodes
    int status = fetch_nodes(db);
    if (status == -1) {
        fprintf(stderr, "Failed to fetch storage nodes\n");
        sqlite3_close(db);
        return EXIT_FAILURE;
    }

    // List all nodes (active/inactive)
    if (list_mode) {
        list_nodes();
        sqlite3_close(db);
        return EXIT_SUCCESS;
    }

    // Start metadata server
    int server_fd = listen_on(port);
    if (server_fd == -1) {
        sqlite3_close(db);
        return EXIT_FAILURE;
    }

    printf("Metadata server listening on %d\n", port);

    // Periodically monitor `storage node` is active or not
    pthread_t monitor_thread;

    int rc = pthread_create(&monitor_thread, NULL, monitor_activity, db);
    if (rc != 0) {
        fprintf(stderr, "Failed to create monitor thread: %s\n", strerror(rc));

        close(server_fd);
        sqlite3_close(db);
        return EXIT_FAILURE;
    }

    pthread_detach(monitor_thread);

    // Accept requests from multiple clients
    for (;;) {
        int client_fd = accept(server_fd, NULL, NULL);
        if (client_fd < 0) {
            perror("accept");
            continue;
        }

        ClientArgs *args = malloc(sizeof *args);
        if (!args) {
            perror("malloc");
            close(client_fd);
            continue;
        }

        args->client_fd  = client_fd;
        args->db         = db;

        pthread_t client_thread;

        rc = pthread_create(&client_thread, NULL, client_handler, args);
        if (rc != 0) {
            fprintf(stderr, "Failed to create client thread: %s\n", strerror(rc));

            close(client_fd);
            free(args);
            continue;
        }

        pthread_detach(client_thread);
    }

    // Unreachable during normal server operation
    close(server_fd);
    sqlite3_close(db);

    return EXIT_SUCCESS;
}

static void list_nodes(void)
{
    printf("╭──────────────────┬────────┬──────────╮\n");
    printf("│        IP        │  Port  │  Status  │\n");
    printf("╞══════════════════╪════════╪══════════╡\n");

    for (int i = 0; i < node_count; i++) {
        printf("│ %15s │ %4hu │ %8s │\n",
               nodes[i].host.ip,
               nodes[i].host.port,
               (nodes[i].is_active == 1) ? "Active" : "Inactive");
    }

    printf("╰──────────────────┴────────┴──────────╯\n");
}

static void *monitor_activity(void *arg)
{
    sqlite3 *db = (sqlite3 *)arg;

    // FIXME: Move this database operation into `database.c`
    const char *sql =
        "UPDATE nodes "
        "SET is_active = 0 "
        "WHERE is_active = 1 "
        "AND (? - last_heartbeat) > 15 "
        "RETURNING id;";

    while (1) {
        sleep(5);

        pthread_mutex_lock(&db_mutex);

        sqlite3_stmt *stmt = prepare_stmts(db, sql);

        if (!stmt) {
            pthread_mutex_unlock(&db_mutex);
            continue;
        }

        sqlite3_bind_int64(stmt, 1, time(NULL));

        int rc;

        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            int node_id = sqlite3_column_int(stmt, 0);
            int idx     = find_node(node_id);

            if (idx != -1) {
                nodes[idx].is_active = 0;
            }
        }

        if (rc != SQLITE_DONE) {
            fprintf(stderr, "Activity monitoring failed: %s\n", sqlite3_errmsg(db));
        }

        sqlite3_finalize(stmt);

        pthread_mutex_unlock(&db_mutex);
    }

    return NULL;
}

static int get_peer_host(int fd, char *host, size_t size)
{
    struct sockaddr_storage addr;
    socklen_t addr_len = sizeof addr;

    if (getpeername(fd, (struct sockaddr *)&addr, &addr_len) < 0) {
        return -1;
    }

    return getnameinfo((struct sockaddr *)&addr, addr_len, host, size, NULL, 0,
                       NI_NUMERICHOST);
}

static void datanode_register(sqlite3 *db, int client_fd, char *request)
{
    uint16_t port;

    if (sscanf(request, "REGISTER %hu", &port) != 1) {
        fprintf(stderr, "[DATANODE] ERR invalid request");
        send_line(client_fd, "ERR invalid-request");
        return;
    }

    char ip[MAX_IP_LEN];

    if (get_peer_host(client_fd, ip, sizeof ip) != 0) {
        fprintf(stderr, "[DATANODE] ERR unable to find peer host\n");
        send_line(client_fd, "ERR unable-to-get-peer-host");
        return;
    }

    int id = register_node(db, ip, port);
    if (id == -1) {
        fprintf(stderr, "[DATANODE] Registration failed\n");
        send_line(client_fd, "ERR registration-failed");
        return;
    }

    char response[MAX_LINE_LEN];
    snprintf(response, MAX_LINE_LEN, "REGISTER_OK %d", id);

    if (send_line(client_fd, response) != 0) {
        fprintf(stderr, "[DATANODE] failed to send response\n");
    }
}

static int datanode_heartbeat(sqlite3 *db, int client_fd, char *request)
{
    int node_id = -1;

    if (sscanf(request, "HEARTBEAT %d", &node_id) != 1) {
        fprintf(stderr, "[DATANODE] ERR invalid request: %s\n", request);
        send_line(client_fd, "ERR invalid-request");
        return -1;
    }

    int rc = update_node(db, node_id, 1);
    if (rc != 0) {
        send_line(client_fd, "ERR failed-to-update-heartbeat");
        fprintf(stderr, "[DATANODE] ERR heartbeat update failed\n");
        return -1;
    }

    if (send_line(client_fd, "HEARTBEAT_OK") != 0) {
        fprintf(stderr, "[DATANODE] Response send failed");
        return -1;
    }

    return 0;
}

static void user_request(sqlite3 *db, int fd, char *request, UploadContext* upload)
{
    char cmd[16];

    if (sscanf(request, "%15s", cmd) != 1) {
        send_line(fd, "[META] ERR Request");
        return;
    }

    if (!strcmp(cmd, "PUT")) {
        metadata_put(db, fd, request, upload);
    }

    else if (!strcmp(cmd, "COMMIT")) {
        metadata_commit(db, fd, request, upload);
    }

    else if (!strcmp(cmd, "GET")) {
        metadata_get(db, fd, request);
    }

    else if (!strcmp(cmd, "DELETE")) {
        metadata_delete(db, fd, request);
    }

    else if (!strcmp(cmd, "LIST")) {
        metadata_list(db, fd);
    }

    else {
        send_line(fd, "ERR bad-request");
    }
}

static void *client_handler(void *arg)
{
    ClientArgs *c_args = (ClientArgs *)arg;

    int client_fd = c_args->client_fd;
    sqlite3 *db = c_args->db;

    free(c_args);

    char request[MAX_LINE_LEN];

    // Receive the first request
    if (recv_line(client_fd, request, sizeof request) < 0) {
        fprintf(stderr, "[META] Request receiving failed\n");
        close(client_fd);
        return NULL;
    }

    // DataNode registration: one request per connection
    if (strncmp(request, "REGISTER ", 9) == 0) {
        printf("[DATANODE] %s\n", request);
        datanode_register(db, client_fd, request);
        close(client_fd);
    }

    // DataNode heartbeat: persistent connection
    else if (strncmp(request, "HEARTBEAT ", 10) == 0) {
        printf("[DATANODE] Heartbeat connection established\n");

        while (1) {
            // Process heartbeat
            if (datanode_heartbeat(db, client_fd, request) != 0) {
                break;
            }

            // Wait for the next heartbeat on the same connection
            if (recv_line(client_fd, request, sizeof request) < 0) {
                break;
            }

            // Reject unexpected requests on heartbeat connection
            if (strncmp(request, "HEARTBEAT ", 10) != 0) {
                send_line(client_fd, "ERR invalid-heartbeat-request");
                break;
            }
        }

        printf("[DATANODE] Heartbeat connection closed\n");
    }

    // User request: one operation per connection
    else {
        printf("[CLIENT] %s\n", request);

        UploadContext upload = {0};

        do {
            user_request(db, client_fd, request, &upload);

            if (recv_line(client_fd, request, sizeof request) < 0) {
                break;
            }

        } while (1);
    }

    close(client_fd);
    return NULL;
}

static void usage(const char *program)
{
    const char *options[] = {
        "[-p port]   # Start server at specified port",
        "-l          # List all Nodes",
        "-h          # Help",
    };

    size_t options_size = sizeof options / sizeof options[0];

    printf("Usage: %s [OPTIONS] [DATABASE]\n", program);
    printf("\nOptions:\n");

    for (size_t i = 0; i < options_size; i++) {
        printf("    %s\n", options[i]);
    }
}
