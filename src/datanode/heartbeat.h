#ifndef HEARTBEAT_H
#define HEARTBEAT_H

#include <stdatomic.h>
#include "net.h"

extern atomic_bool meta_unreachable;

typedef struct {
    Node* md_node;
    int   datanode_id;
} HeartbeatArgs;

void* heartbeat_handler(void*);

#endif
