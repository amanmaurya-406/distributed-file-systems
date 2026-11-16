CREATE table IF NOT EXISTS nodes (
    "id"              INTEGER PRIMARY KEY AUTOINCREMENT,
    "ip"              TEXT NOT NULL,
    "port"            INTEGER NOT NULL,
    "is_active"       INTEGER NOT NULL DEFAULT 0 CHECK ("is_active" IN (0, 1)),
    "last_heartbeat"  INTEGER NOT NULL DEFAULT 0,

    UNIQUE("ip", "port")
);

CREATE table IF NOT EXISTS files (
    "id"   INTEGER PRIMARY KEY AUTOINCREMENT,
    "name" TEXT NOT NULL UNIQUE,
    "size" INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS chunks (
    "file_id"     INTEGER NOT NULL,
    "node_id"     INTEGER NOT NULL,
    "chunk_index" INTEGER NOT NULL,
    "size"        INTEGER NOT NULL,

    FOREIGN KEY ("file_id") REFERENCES files(id) ON DELETE CASCADE,
    FOREIGN KEY ("node_id") REFERENCES nodes(id),
    PRIMARY KEY ("file_id", "node_id", "chunk_index")
);
