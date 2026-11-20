#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "darray.h"
#include "database.h"
#include "metadata.h"
#include "net.h"

int metadata_put(sqlite3 *db, int fd, char *request, UploadContext* upload)
{
    char   filename[MAX_NAME_LEN];
    size_t filesize;

    if (sscanf(request, "PUT %255s %zu", filename, &filesize) != 2) {
        fprintf(stderr, "[CLIENT] invalid PUT request\n");
        send_line(fd, "ERR invalid-request");
        return -1;
    }

    if (!valid_name(filename)) {
        fprintf(stderr, "[CLIENT] invalid filename\n");
        send_line(fd, "ERR invalid-filename");
        return -1;
    }

    if (fetch_fileid(db, filename) != -1) {
        fprintf(stderr, "[CLIENT] File already exists\n");
        send_line(fd, "ERR file-already-exists");
        return -1;
    }

    Node* active_nodes = fetch_nodes(db, Active);
    if (active_nodes == NULL) {
        fprintf(stderr, "[META] None of the storage nodes are active\n");
        send_line(fd, "ERR storage-nodes-are-inactive");
        arr_free(active_nodes);
        return -1;
    }

    int required_chunks = (int)(filesize / MAX_CHUNK_SIZE) + (filesize % MAX_CHUNK_SIZE != 0);
    if (required_chunks > arr_len(active_nodes)) { required_chunks = arr_len(active_nodes); }

    upload->locations      = active_nodes;
    upload->location_count = required_chunks;
    upload->chunk_sizes    = calloc(required_chunks, sizeof(size_t));

    char response[MAX_LINE_LEN];

    snprintf(response, MAX_LINE_LEN, "PUT_OK %d", required_chunks);
    printf("[CLIENT ⬆] %s\n", response);

    if (send_line(fd, response) != 0) {
        fprintf(stderr, "[META] ERR sending STORE request failed\n");
        arr_free(active_nodes);
        return -1;
    }

    size_t base_size = filesize / required_chunks;
    int remainder = (int)filesize % required_chunks;

    for (int i = 0; i < required_chunks; i++) {
        upload->chunk_sizes[i] = base_size + (i < remainder);

        snprintf(response, MAX_LINE_LEN, "STORE %s %hu %zu", upload->locations[i].ip, upload->locations[i].port, upload->chunk_sizes[i]);
        printf("[CLIENT ⬆] %s\n", response);

        if (send_line(fd, response) != 0) {
            fprintf(stderr, "[META] ERR sending STORE location failed\n");
            arr_free(active_nodes);
            return -1;
        }
    }

    // put request end marker
    // send_line(fd, "STORE_END");

    return 0;
}

/*
Client
  |
  | PUT filename filesize
  v
Metadata Server
  |
  | 1. Validate request
  | 2. Check duplicate filename
  | 3. Calculate required chunks
  | 4. Find available nodes
  | 5. Create pending upload
  |
  | STORE number_of_chunks
  | STORE node1_host node1_port
  | STORE node2_host node2_port
  | ...
  v
Client
  |
  | Transfer chunks directly to DataNodes
  |
  | COMMIT filename ...
  v
Metadata Server
  |
  | Verify upload
  | Persist file and chunk metadata
  | Mark upload committed
  v
Client receives OK
*/
