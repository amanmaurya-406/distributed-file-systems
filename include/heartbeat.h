#ifndef HEARTBEAT_H
#define HEARTBEAT_H

#include "utils.h"

typedef struct {
    Node* md_node;
    int   datanode_id;
} HeartbeatArgs;

void* heartbeat_handler(void*);

#endif
