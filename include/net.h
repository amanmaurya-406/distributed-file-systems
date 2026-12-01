#ifndef NET_H
#define NET_H

#include <stddef.h>
#include <stdint.h>

#define MAX_NODES      32
#define MAX_FILES      1024
#define MAX_IP_LEN     16
#define MAX_NAME_LEN   256
#define MAX_LINE_LEN   512
#define MAX_CHUNK_SIZE 1024
#define MAX_DIR_LEN    64
#define MAX_PATH_LEN   1024
#define MAX_CMD_LEN    128

#define METADATA_DEFAULT_IP   "127.0.0.1";
#define METADATA_DEFAULT_PORT 9000

typedef struct {
    int      id;
    int      is_active;
    char     ip[MAX_IP_LEN];
    uint16_t port;
} Node;

int send_all(int fd, const void* v, size_t n);
int recv_all(int fd, void* v, size_t n);
int send_line(int fd, const char* s);
int recv_line(int fd, char* s, size_t cap);

int connect_to(Node* node);
int listen_on(uint16_t port);

int is_valid_ip(const char* ip);
int is_valid_name(const char* name);

#endif
