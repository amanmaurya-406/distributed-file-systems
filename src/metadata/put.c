#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "database.h"
#include "metadata.h"
#include "utils.h"

static Node *get_available_nodes(int *locations_count)
{
    Node *locations = calloc(MAX_NODES, sizeof(NodeInfo));

    int j = 0;
    for (int i = 0; i < node_count; i++) {
        if (!nodes[i].is_active) { continue; }

        locations[j++] = nodes[i].host;
    }

    *locations_count = j;
    return locations;
}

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

    int location_count;
    upload->locations = get_available_nodes(&location_count);

    int required_chunks = (int)(filesize / MAX_CHUNK_SIZE) + (filesize % MAX_CHUNK_SIZE != 0);
    if (required_chunks > location_count) { required_chunks = location_count; }

    upload->location_count = required_chunks;
    upload->chunk_sizes = calloc(required_chunks, sizeof(size_t));

    char response[MAX_LINE_LEN];

    snprintf(response, MAX_LINE_LEN, "STORE %d", required_chunks);
    if (send_line(fd, response) != 0) {
        fprintf(stderr, "ERR sending STORE request failed\n");
        return -1;
    }

    size_t base_size = filesize / required_chunks;
    int remainder = (int)filesize % required_chunks;

    for (int i = 0; i < required_chunks; i++) {
        upload->chunk_sizes[i] = base_size + (i < remainder);

        snprintf(response, MAX_LINE_LEN, "STORE %s %hu %zu", upload->locations[i].ip, upload->locations[i].port, upload->chunk_sizes[i]);

        if (send_line(fd, response) != 0) {
            fprintf(stderr, "ERR sending STORE location failed\n");
            return -1;
        }
    }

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
