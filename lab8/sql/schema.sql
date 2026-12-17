PRAGMA foreign_keys = ON;
PRAGMA journal_mode = WAL;
PRAGMA busy_timeout = 5000;

CREATE TABLE IF NOT EXISTS nodes (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    parent_id   INTEGER,
    name        TEXT NOT NULL,
    kind        TEXT NOT NULL CHECK(kind IN ('file', 'dir')),
    mode        INTEGER NOT NULL DEFAULT 0644,
    size        INTEGER NOT NULL DEFAULT 0,
    content     BLOB,
    ctime       INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    mtime       INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    atime       INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    FOREIGN KEY (parent_id) REFERENCES nodes(id) ON DELETE CASCADE,
    UNIQUE(parent_id, name)
);

INSERT OR IGNORE INTO nodes (id, parent_id, name, kind, mode, size, content)
VALUES (1, NULL, '/', 'dir', 0755, 0, NULL);

CREATE INDEX IF NOT EXISTS idx_nodes_parent ON nodes(parent_id);
CREATE INDEX IF NOT EXISTS idx_nodes_parent_name ON nodes(parent_id, name);
