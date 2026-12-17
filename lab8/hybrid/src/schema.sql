-- Схема гибридного хранилища
PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS files (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    name        TEXT NOT NULL UNIQUE,
    size        INTEGER NOT NULL DEFAULT 0,
    tier        TEXT NOT NULL CHECK(tier IN ('hot', 'cold')),
    local_path  TEXT,
    s3_key      TEXT,
    created_at  INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    accessed_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    modified_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
);

CREATE INDEX IF NOT EXISTS idx_files_tier ON files(tier);
CREATE INDEX IF NOT EXISTS idx_files_accessed ON files(accessed_at);