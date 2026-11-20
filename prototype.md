![DFS](./distributed-file-systems.png)

                                                                   ┌─────────────────┐
              ┌───────────────────────────────────────────────────▶│     Client      │◀──────────────────────────────────────────────────┐
              │ ┌─────────────────────────────────────────────────▶│    C program    │◀────────────────────────────────────────────────┐ │
              │ │                                                  └────────▲────────┘                                                 │ │
              │ │                                                           │                                                          │ │
              │ │                                                           │                                                          │ │
              │ │                                                           │                                                          │ │
              │ │                                                           │                                                          │ │
              │ │                                                           │                                                          │ │
              │ │                                                           │                                                          │ │
              │ │                                                           │                                                          │ │
              │ │                                                           │                                                          │ │
              │ │    ┌───────────┐                                          │                                          ┌───────────┐   │ │
              │ └───▶│ Data Node │                                          │                                          │ Data Node │◀──┘ │
              │      │  Node 1   │                           ┌──────────────▼──────────────┐                           │  Node 3   │     │
              │      │           │                           │                             │                           │           │     │
              │      │  chunk A  │                           │                             │                           │  chunk A  │     │
              │      │  chunk C  │◀─────────────────────────▶│      Metadata Server        │◀─────────────────────────▶│  chunk C  │     │
              │      └───────────┘                           │                             │                           └───────────┘     │
              │                                              │                             │                                             │
              │      ┌───────────┐                           │  filename → file location   │                           ┌───────────┐     │
              └─────▶│ Data Node │◀─────────────────────────▶│    file → chunk mapping     │◀─────────────────────────▶│ Data Node │◀────┘
                     │  Node 2   │                           │         node status         │                           │  Node 4   │
                     │           │                           └─────────────────────────────┘                           │           │
                     │  chunk B  │                                                                                     │  chunk B  │
                     │  chunk D  │                                                                                     │  chunk D  │
                     └───────────┘                                                                                     └───────────┘

# Protocols

            CLIENT         ◀─────────────────────────▶        METADATA
       ┌                                                                                                           ┐
       │   PUT filename filesize    ──────────────────────▶                                                        │
       │                            ◀──────────────────────    PUT_OK number_of_nodes_needed_to_store_this_file    │
       │                            ◀──────────────────────    STORE  ip1 port1                                    │
       │                            ◀──────────────────────    STORE  ip2 port2                                    │
       │                            ◀──────────────────────    STORE  ip3 port3                                    │
       │                                                       ....                                                │
       └                                                                                                           ┘

       ┌                                                                              ┐
       │   COMMIT remote-filename filesize    ──────────────────────▶                 │
       │                                      ◀──────────────────────    COMMIT_OK    │
       └                                                                              ┘

       ┌                                                                                                           ┐
       │   GET filename    ──────────────────────▶                                                                 │
       │                   ◀──────────────────────    GET_OK filesize number_of_nodes_needed_to_store_this_file    │
       │                   ◀──────────────────────    GET_FROM  ip1 port1                                          │
       │                   ◀──────────────────────    GET_FROM  ip2 port2                                          │
       │                   ◀──────────────────────    GET_FROM  ip3 port3                                          │
       │                                              ....                                                         │
       └                                                                                                           ┘

       ┌                                                              ┐
       │   DELETE filename    ──────────────────────▶                 │
       │                      ◀──────────────────────    DELETE_OK    │
       └                                                              ┘

       ┌                                                                ┐
       │   LIST    ──────────────────────▶                              │
       │           ◀──────────────────────    LIST_OK file_count        │
       │           ◀──────────────────────    LIST filename filesize    │
       │           ◀──────────────────────    LIST filename filesize    │
       │           ◀──────────────────────    LIST filename filesize    │
       │                                      ....                      │
       └                                                                ┘

       Error messages are also sent through the protocol
