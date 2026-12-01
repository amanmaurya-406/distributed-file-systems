#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "heartbeat.h"
#include "net.h"

atomic_bool meta_unreachable = false;

void* heartbeat_handler(void* arg)
{
    HeartbeatArgs* hb_args = (HeartbeatArgs*)arg;

    char request[MAX_LINE_LEN], response[MAX_LINE_LEN];
    snprintf(request, sizeof request, "HEARTBEAT %d", hb_args->datanode_id);

    while (!atomic_load(&meta_unreachable)) {
        int client_fd = connect_to(hb_args->md_node);
        if (client_fd < 0) {
            fprintf(stderr, "[META] host-unreachable\n");
            atomic_store(&meta_unreachable, true);
            break;
        }

        while (1) {
            if (send_line(client_fd, request) < 0) {
                fprintf(stderr, "[META] ERR failed to send request\n");
                break;
            }

            if (recv_line(client_fd, response, MAX_LINE_LEN) < 0) {
                fprintf(stderr, "[META] ERR failed to receive response\n");
                break;
            }

            if (strncmp(response, "ERR", 3) == 0) {
                fprintf(stderr, "[META] %s\n", response);
                break;
            }

            // response is "HEARTBEAT_OK"
            sleep(5);
        }

        close(client_fd);
        sleep(5);
    }

    return NULL;
}
