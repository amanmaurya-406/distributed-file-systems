#define _POSIX_C_SOURCE 200112L

#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <readline/readline.h>

#include "darray.h"
#include "database.h"
#include "logger.h"
#include "metadata.h"
#include "net.h"

static void print_usage(const char*);
static int  parse_arguments( const int argc, const char** argv, const char** database, uint16_t* port);
static int  log_init(void);

typedef struct {
    int      client_fd;
    sqlite3* db;
} Args;

FILE* log_fp = NULL;
static off_t session_start = 0;
static atomic_bool shutdown_requested = false;

static int   create_cli_thread(const char*);
static void* handle_cli(void*);
static void  list_nodes(sqlite3*);
static void  list_files(sqlite3*);

static int   create_monitor_thread(const char*);
static void* handle_activity(void*);

static void  user_request(sqlite3*, int, char*, UploadContext*);
static void  datanode_handshake(sqlite3*, int, char*);
static void  datanode_heartbeat(sqlite3*, int, char*);
static void* client_handler(void*);


int main(int argc, const char** argv)
{
    // Default configuration
    uint16_t port = METADATA_DEFAULT_PORT;
    const char* database = "metadata.db";

    // Parse arguments
    int rc = parse_arguments(argc, argv, &database, &port);
    if (rc == -1) { return EXIT_FAILURE; }

    // Enable logging to a log file
    rc = log_init();
    if (rc == -1) { return EXIT_FAILURE; }

    // Load database
    sqlite3* db = setup_db(database);
    if (db == NULL) { return EXIT_FAILURE; }

    // Create CLI thread for handling commands from CLI
    rc = create_cli_thread(database);
    if (rc == -1) {
        sqlite3_close(db);
        return EXIT_FAILURE;
    }

    // Create monitor thread for periodically monitoring storage node is active or not
    rc = create_monitor_thread(database);
    if (rc == -1) {
        sqlite3_close(db);
        return EXIT_FAILURE;
    }

    // Start metadata server
    int server_fd = listen_on(port);
    if (server_fd == -1) {
        sqlite3_close(db);
        return EXIT_FAILURE;
    }

    LOG_INFO(log_fp, "Metadata server listening on %d", port);

    // Accept requests from multiple clients
    struct pollfd pfd = {
        .fd = server_fd,
        .events = POLLIN,
        .revents = 0,
    };

    while (!atomic_load(&shutdown_requested)) {
        rc = poll(&pfd, 1, 1000);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }

            LOG_ERROR(log_fp, "[META] poll: %s", strerror(errno));
            break;
        }

        if (rc == 0 || !(pfd.revents & POLLIN)) {
            continue;
        }

        int client_fd = accept(server_fd, NULL, NULL);
        if (client_fd < 0) {
            LOG_ERROR(log_fp, "[META] accept: %s", strerror(errno));
            continue;
        }

        Args *args = malloc(sizeof *args);
        if (!args) {
            LOG_ERROR(log_fp, "[META] malloc: %s", strerror(errno));
            close(client_fd);
            continue;
        }

        args->client_fd = client_fd;
        args->db        = db;

        pthread_t client_thread;

        rc = pthread_create(&client_thread, NULL, client_handler, args);
        if (rc != 0) {
            LOG_ERROR(log_fp, "Failed to create client thread: %s", strerror(rc));

            close(client_fd);
            free(args);
            continue;
        }

        pthread_detach(client_thread);
    }

    LOG_INFO(log_fp, "Metadata server stopped");
    printf("Server shutdown successfully\n");

    // FIXME: Before terminating the program
    // update nodes `active` status to `inactive`

    fclose(log_fp);
    close(server_fd);
    sqlite3_close(db);
    return EXIT_SUCCESS;
}

static void print_usage(const char *program)
{
    // Just playing with toggle comments

    /*

    const char *options[] = {
        "[-d database]      # Specify database",
        "[-p port]          # Start server at specified port",
    };

    size_t options_size = sizeof options / sizeof options[0];

    printf("\033[38;5;51mUsage:\033[0m %s [OPTIONS]\n", program);
    printf("\nOptions:\n");

    for (size_t i = 0; i < options_size; i++) {
        printf("    %s\n", options[i]);
    }

    /*/

    printf("\033[38;5;51mUsage:\033[0m %s [-d database] [-p port]\n", program);
    //*/
}

static int parse_arguments(const int argc, const char** argv, const char** database, uint16_t* port)
{
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            // FIXME: Its not good to return -1 as this operation is successfull.
            // but for now let's do it in this way, he he he he 
            return -1;
        }

        else if (strcmp(argv[i], "-d") != 0 && i + 1 < argc) {
            *database = (char*)argv[++i];
        }

        else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            char* end;
            long val = strtol(argv[++i], &end, 10);

            if (*end != '\0' || val <= 1 || val > UINT16_MAX) {
                fprintf(stderr, "Invalid port number\n");
                return -1;
            }

            *port = (uint16_t)val;
        }

        else {
            fprintf(stderr, "Invalid command\n");
            print_usage(argv[0]);
            return -1;
        }
    }

    return 0;
}

static int log_init(void)
{
    log_fp = fopen("logs/metadata.log", "a");
    if (log_fp == NULL) {
        fprintf(stderr, "ERR failed to open log file\n");
        return -1;
    }

    setvbuf(log_fp, NULL, _IOLBF, 0); // Flush each completed log line

    time_t now = time(NULL);
    char buf[30];

    fprintf(log_fp, "\n------------------------- ");
    strftime(buf, sizeof(buf), "%c", localtime(&now));
    fprintf(log_fp, "[%s]", buf);
    fprintf(log_fp, " -------------------------\n");

    session_start = ftell(log_fp);

    return 0;
}



static int create_cli_thread(const char* database)
{
    pthread_t cli_thread;

    int rc = pthread_create(&cli_thread, NULL, handle_cli, (void*)database);
    if (rc != 0) {
        fprintf(stderr, "Failed to create CLI thread: %s\n", strerror(rc));
        return -1;
    }

    pthread_detach(cli_thread);
    return 0;
}

static void* handle_cli(void* arg)
{
    char* database = (char*)arg;

    sqlite3* db = setup_db(database);
    if (!db) { return NULL; }

    for (;;) {
        char* cmd = readline("\033[38;5;51m>>> \033[0m");
        if (!cmd || strcmp(cmd, "") == 0) { continue; }

        if (strcmp(cmd, "list nodes") == 0) {
            list_nodes(db);
        }

        else if (strcmp(cmd, "list files") == 0) {
            list_files(db);
        }

        else if (strcmp(cmd, "log") == 0) {
            FILE* reader = fopen("logs/metadata.log", "r");
            if (reader == NULL) {
                fprintf(stderr, "ERR Failed to open log file\n");
                continue;
            }

            fseek(reader, session_start, SEEK_SET);

            char buffer[MAX_LINE_LEN];

            while (fgets(buffer, MAX_LINE_LEN, reader)) {
                printf("%s", buffer);
            }

            fclose(reader);
        }

        else if (strncmp(cmd, "register ", 9) == 0) {
            char ip[MAX_IP_LEN];
            uint16_t port;

            if (sscanf(cmd, "register %15s %hu", ip, &port) != 2) {
                fprintf(stderr, "ERR invalid format: %s\n", cmd);
                fprintf(stderr, "Expects -> register <ip> <port>\n\n");
                continue;
            }

            if (register_node(db, ip, port, 0) != -1) {
                printf("Node is registered successfully\n");
            }
        }

        else if (strncmp(cmd, "deregister ", 11) == 0) {
            int node_id;

            if (sscanf(cmd, "deregister %d", &node_id) != 1) {
                fprintf(stderr, "ERR invalid format: %s\n", cmd);
                fprintf(stderr, "Expects -> deregister <node_id>\n\n");
                continue;
            }

            if (delete_node(db, node_id) != -1) {
                printf("Node is deregistered successfully\n");
            }
        }

        else if (strcmp(cmd, "clear") == 0) {
            printf("\033[H\033[2J");
            continue;
        }

        else if (strcmp(cmd, "quit") == 0) {
            printf("Shuting down the server ...\n");
            atomic_store(&shutdown_requested, true);
            free(cmd);
            break;
        }

        else if (strcmp(cmd, "help") == 0) {
            printf("╭─────────────────────────────────────────────────────────────╮\n");
            printf("│  Suported Commands:                                         │\n");
            printf("╞════════════════════════╤════════════════════════════════════╡\n");
            printf("│  list nodes            │  list all registered nodes         │\n");
            printf("│  list files            │  list all uploaded files           │\n");
            printf("│  register <IP> <PORT>  │  register a new node               │\n");
            printf("│  deregister <node_id>  │  deregister an existing node       │\n");
            printf("│  log                   │  show logs for the current session │\n");
            printf("│  clear                 │  clear the terminal                │\n");
            printf("│  help                  │  print supported commands          │\n");
            printf("│  quit                  │  gracefully shuts down the server  │\n");
            printf("╰────────────────────────┴────────────────────────────────────╯\n");
        }

        else {
            printf("Invalid command\n");
            printf("Use 'help' to display supported commands.\n");
        }

        printf("\n");
        free(cmd);
    }

    sqlite3_close(db);
    return NULL;
}

static int create_monitor_thread(const char* database)
{
    pthread_t monitor_thread;

    int rc = pthread_create(&monitor_thread, NULL, handle_activity, (void*)database);
    if (rc != 0) {
        fprintf(stderr, "Failed to create monitor thread: %s\n", strerror(rc));
        return -1;
    }

    pthread_detach(monitor_thread);
    return 0;
}

static void* handle_activity(void* arg)
{
    char* database = (char*)arg;

    sqlite3* db = setup_db(database);
    if (!db) { return NULL; }

    while (!atomic_load(&shutdown_requested)) {
        sleep(5);

        if (atomic_load(&shutdown_requested)) {
            break;
        }

        if (deactivate_inactive_nodes(db) == -1) {
            LOG_WARN(log_fp, "Failed to monitor node activity");
        }
    }

    sqlite3_close(db);
    return NULL;
}


static void list_nodes(sqlite3* db)
{
    Node* nodes = fetch_nodes(db, All);
    if (nodes == NULL) {
        fprintf(stderr, "Failed to fetch storage nodes\n");
        return;
    }

    printf("╭──────┬─────────────────┬──────┬──────────╮\n");
    printf("│  ID  │        IP       │ Port │  Status  │\n");
    printf("╞══════╪═════════════════╪══════╪══════════╡\n");

    for (int i = 0; i < arr_len(nodes); i++) {
        printf("│ %4d │ %15s │ %4hu │ %8s │\n",
               nodes[i].id,
               nodes[i].ip,
               nodes[i].port,
               (nodes[i].is_active == 1) ? "Active" : "Inactive");
    }

    printf("╰──────┴─────────────────┴──────┴──────────╯\n");

    arr_free(nodes);
}

static void list_files(sqlite3* db)
{
    FileInfo* files = fetch_files(db);
    if (files == NULL) {
        fprintf(stderr, "Failed to fetch files\n");
        return;
    }

    printf("╭────────────────┬────────╮\n");
    printf("│    filename    │  size  │\n");
    printf("╞════════════════╪════════╡\n");

    for (int i = 0; i < arr_len(files); i++) {
        printf("│ %-14s │ %6zu │\n", files[i].name, files[i].totalsize);
    }

    printf("╰────────────────┴────────╯\n");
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

static void datanode_handshake(sqlite3 *db, int client_fd, char *request)
{
    uint16_t port;

    if (sscanf(request, "NODE_ONLINE %hu", &port) != 1) {
        LOG_WARN(log_fp, "[DATANODE] ERR Invalid request: %s", request);
        send_line(client_fd, "ERR bad-request");
        return;
    }

    char ip[MAX_IP_LEN];

    if (get_peer_host(client_fd, ip, sizeof ip) != 0) {
        LOG_ERROR(log_fp, "[DATANODE] ERR unable to find peer host");
        send_line(client_fd, "ERR unable-to-get-peer-host");
        return;
    }

    int node_id = fetch_nodeid(db, ip, port);
    if (node_id == -1) {
        LOG_WARN(log_fp, "[DATANODE] %s:%hu is not registered", ip, port);
        send_line(client_fd, "ERR unregistered-node");
        return;
    }

    char response[MAX_LINE_LEN];
    snprintf(response, MAX_LINE_LEN, "NODE_ONLINE_OK %d", node_id);
    LOG_INFO(log_fp, "[DATANODE ⬆] %s", response);

    if (send_line(client_fd, response) != 0) {
        LOG_ERROR(log_fp, "[DATANODE] failed to send response");
    }
}

static void datanode_heartbeat(sqlite3 *db, int client_fd, char* request)
{
    int node_id = -1;

    LOG_INFO(log_fp, "[DATANODE] Heartbeat connection established");

    while (!atomic_load(&shutdown_requested)) {
        // Extract `node_id`
        if (sscanf(request, "HEARTBEAT %d", &node_id) != 1) {
            LOG_ERROR(log_fp, "[DATANODE] ERR Invalid request: %s", request);
            send_line(client_fd, "ERR bad-request");
            break;
        }

        int rc = update_node(db, node_id, 1);
        if (rc != 0) {
            send_line(client_fd, "ERR failed-to-update-heartbeat");
            LOG_ERROR(log_fp, "[DATANODE] ERR heartbeat update failed");
            break;
        }

        if (send_line(client_fd, "HEARTBEAT_OK") != 0) {
            LOG_ERROR(log_fp, "[DATANODE] Response send failed");
            break;
        }

        // Wait for the next heartbeat on the same connection
        if (recv_line(client_fd, request, MAX_LINE_LEN) < 0) {
            break;
        }

        // Reject unexpected requests on heartbeat connection
        if (strncmp(request, "HEARTBEAT ", 10) != 0) {
            send_line(client_fd, "ERR invalid-heartbeat-request");
            break;
        }
    }

    LOG_INFO(log_fp, "[DATANODE] Heartbeat connection for node_id: %d closed", node_id);
}

static void *client_handler(void *arg)
{
    Args *c_args = (Args *)arg;

    int client_fd = c_args->client_fd;
    sqlite3 *db = c_args->db;

    free(c_args);

    char request[MAX_LINE_LEN];

    // Receive the first request
    if (recv_line(client_fd, request, sizeof request) < 0) {
        LOG_ERROR(log_fp, "[META] Failed to receive request");
        close(client_fd);
        return NULL;
    }

    // DataNode registration: one request per connection
    if (strncmp(request, "NODE_ONLINE ", 12) == 0) {
        LOG_INFO(log_fp, "[DATANODE ⬇] %s", request);
        datanode_handshake(db, client_fd, request);
    }

    // DataNode heartbeat: persistent connection
    else if (strncmp(request, "HEARTBEAT ", 10) == 0) {
        LOG_INFO(log_fp, "[DATANODE ⬇] %s", request);
        datanode_heartbeat(db, client_fd, request);
    }

    // User request: one operation per connection
    else {
        UploadContext upload = {0};

        do {
            LOG_INFO(log_fp, "[CLIENT ⬇] %s", request);
            user_request(db, client_fd, request, &upload);

            if (recv_line(client_fd, request, sizeof request) < 0) {
                break;
            }

        } while (1);
    }

    close(client_fd);
    return NULL;
}
