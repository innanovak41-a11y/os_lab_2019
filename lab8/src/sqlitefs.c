#define FUSE_USE_VERSION 31

#include <fuse.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <utime.h>

static sqlite3 *db = NULL;
static const char *db_path = "/tmp/sqlitefs.db";

/* ===== Инициализация ===== */

static void *sqlitefs_init(struct fuse_conn_info *conn, struct fuse_config *cfg) {
    (void)conn;
    cfg->kernel_cache = 0;
    cfg->attr_timeout = 0;
    cfg->entry_timeout = 0;

    const char *env_db = getenv("SQLITEFS_DB");
    if (env_db) db_path = env_db;

    int rc = sqlite3_open(db_path, &db);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "Cannot open database: %s\n", sqlite3_errmsg(db));
        sqlite3_close(db);
        return NULL;
    }

    sqlite3_exec(db, "PRAGMA foreign_keys = ON;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA journal_mode = WAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA busy_timeout = 5000;", NULL, NULL, NULL);

    const char *schema =
        "CREATE TABLE IF NOT EXISTS nodes ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  parent_id INTEGER,"
        "  name TEXT NOT NULL,"
        "  kind TEXT NOT NULL CHECK(kind IN ('file', 'dir')),"
        "  mode INTEGER NOT NULL DEFAULT 0644,"
        "  size INTEGER NOT NULL DEFAULT 0,"
        "  content BLOB,"
        "  ctime INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),"
        "  mtime INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),"
        "  atime INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),"
        "  FOREIGN KEY (parent_id) REFERENCES nodes(id) ON DELETE CASCADE,"
        "  UNIQUE(parent_id, name)"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_nodes_parent ON nodes(parent_id);"
        "INSERT OR IGNORE INTO nodes (id, parent_id, name, kind, mode, size) "
        "VALUES (1, NULL, '/', 'dir', 0755, 0);";

    sqlite3_exec(db, schema, NULL, NULL, NULL);
    return NULL;
}

static void sqlitefs_destroy(void *private_data) {
    (void)private_data;
    if (db) {
        sqlite3_close(db);
        db = NULL;
    }
}

/* ===== Вспомогательные функции ===== */

static int get_node_id_by_path(const char *path) {
    if (strcmp(path, "/") == 0) return 1;

    char *path_copy = strdup(path);
    char *token, *saveptr;
    int current_id = 1;

    token = strtok_r(path_copy + 1, "/", &saveptr);
    while (token != NULL) {
        sqlite3_stmt *stmt;
        const char *sql = "SELECT id FROM nodes WHERE parent_id = ? AND name = ?";
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        sqlite3_bind_int(stmt, 1, current_id);
        sqlite3_bind_text(stmt, 2, token, -1, SQLITE_STATIC);

        int id = -1;
        if (sqlite3_step(stmt) == SQLITE_ROW)
            id = sqlite3_column_int(stmt, 0);

        sqlite3_finalize(stmt);

        if (id == -1) {
            free(path_copy);
            return -1;
        }
        current_id = id;
        token = strtok_r(NULL, "/", &saveptr);
    }

    free(path_copy);
    return current_id;
}

static int get_parent_id_by_path(const char *path) {
    if (strcmp(path, "/") == 0) return 1;

    char *path_copy = strdup(path);
    char *last_slash = strrchr(path_copy, '/');
    if (last_slash) *last_slash = '\0';

    const char *parent_path = (strlen(path_copy) == 0) ? "/" : path_copy;
    int parent_id = get_node_id_by_path(parent_path);

    free(path_copy);
    return parent_id;
}

static const char *get_name_from_path(const char *path) {
    const char *name = strrchr(path, '/');
    if (name) name++;
    else name = path;
    return name;
}

static void fill_stat(sqlite3_stmt *stmt, struct stat *stbuf) {
    const char *kind = (const char *)sqlite3_column_text(stmt, 0);
    int size = sqlite3_column_int(stmt, 2);
    int ctime = sqlite3_column_int(stmt, 3);
    int mtime = sqlite3_column_int(stmt, 4);
    int atime = sqlite3_column_int(stmt, 5);

    memset(stbuf, 0, sizeof(struct stat));
    stbuf->st_mode = (strcmp(kind, "dir") == 0) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
    stbuf->st_nlink = (strcmp(kind, "dir") == 0) ? 2 : 1;
    stbuf->st_size = size;
    stbuf->st_ctime = ctime;
    stbuf->st_mtime = mtime;
    stbuf->st_atime = atime;
}

/* ===== getattr ===== */

static int sqlitefs_getattr(const char *path, struct stat *stbuf,
                            struct fuse_file_info *fi) {
    (void)fi;

    if (strcmp(path, "/") == 0) {
        memset(stbuf, 0, sizeof(struct stat));
        stbuf->st_mode = S_IFDIR | 0755;
        stbuf->st_nlink = 2;
        return 0;
    }

    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "SELECT kind, mode, size, ctime, mtime, atime FROM nodes WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);

    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        fill_stat(stmt, stbuf);
        sqlite3_finalize(stmt);
        return 0;
    }

    sqlite3_finalize(stmt);
    return -ENOENT;
}

/* ===== readdir ===== */

static int sqlitefs_readdir(const char *path, void *buf, fuse_fill_dir_t filler,
                            off_t offset, struct fuse_file_info *fi,
                            enum fuse_readdir_flags flags) {
    (void)offset; (void)fi; (void)flags;

    filler(buf, ".", NULL, 0, 0);
    filler(buf, "..", NULL, 0, 0);

    int parent_id = get_node_id_by_path(path);
    if (parent_id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "SELECT name FROM nodes WHERE parent_id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, parent_id);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        filler(buf, name, NULL, 0, 0);
    }

    sqlite3_finalize(stmt);
    return 0;
}

/* ===== mkdir ===== */

static int sqlitefs_mkdir(const char *path, mode_t mode) {
    (void)mode;

    const char *name = get_name_from_path(path);
    int pid = get_parent_id_by_path(path);

    sqlite3_stmt *stmt;
    const char *sql = "INSERT INTO nodes (parent_id, name, kind, mode) VALUES (?, ?, 'dir', ?)";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, pid);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, 0755);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc == SQLITE_CONSTRAINT) return -EEXIST;
    if (rc != SQLITE_DONE) return -EIO;
    return 0;
}

/* ===== rmdir ===== */

static int sqlitefs_rmdir(const char *path) {
    if (strcmp(path, "/") == 0) return -EBUSY;

    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "SELECT COUNT(*) FROM nodes WHERE parent_id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);

    int count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        count = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);

    if (count > 0) return -ENOTEMPTY;

    sql = "DELETE FROM nodes WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return 0;
}

/* ===== create ===== */

static int sqlitefs_create(const char *path, mode_t mode,
                           struct fuse_file_info *fi) {
    (void)mode; (void)fi;

    const char *name = get_name_from_path(path);
    int pid = get_parent_id_by_path(path);

    sqlite3_stmt *stmt;
    const char *sql = "INSERT INTO nodes (parent_id, name, kind, mode, size, content) "
                      "VALUES (?, ?, 'file', ?, 0, NULL)";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, pid);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, 0644);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc == SQLITE_CONSTRAINT) return -EEXIST;
    if (rc != SQLITE_DONE) return -EIO;
    return 0;
}

/* ===== open (с обработкой O_TRUNC) ===== */

static int sqlitefs_open(const char *path, struct fuse_file_info *fi) {
    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "SELECT kind FROM nodes WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);

    int rc = sqlite3_step(stmt);
    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return -ENOENT;
    }

    const char *kind = (const char *)sqlite3_column_text(stmt, 0);
    sqlite3_finalize(stmt);

    if (strcmp(kind, "dir") == 0) return -EISDIR;

    // Обработка O_TRUNC: если файл открыт на запись с O_TRUNC — усечь до нуля
    if (fi && (fi->flags & O_TRUNC)) {
        sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL);

        sql = "UPDATE nodes SET content = NULL, size = 0, mtime = strftime('%s', 'now') WHERE id = ?";
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        sqlite3_bind_int(stmt, 1, id);

        rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);

        if (rc == SQLITE_DONE)
            sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL);
        else
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    }

    return 0;
}

/* ===== read ===== */

static int sqlitefs_read(const char *path, char *buf, size_t size,
                         off_t offset, struct fuse_file_info *fi) {
    (void)fi;

    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "SELECT content, size FROM nodes WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return -ENOENT;
    }

    int file_size = sqlite3_column_int(stmt, 1);
    const unsigned char *content = (const unsigned char *)sqlite3_column_blob(stmt, 0);

    if (offset >= file_size) {
        sqlite3_finalize(stmt);
        return 0;
    }

    size_t to_read = size;
    if ((off_t)(offset + to_read) > file_size)
        to_read = file_size - offset;

    if (content && to_read > 0)
        memcpy(buf, content + offset, to_read);
    else
        memset(buf, 0, to_read);

    sqlite3_finalize(stmt);
    return to_read;
}

/* ===== write ===== */

static int sqlitefs_write(const char *path, const char *buf, size_t size,
                          off_t offset, struct fuse_file_info *fi) {
    (void)fi;

    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "SELECT content, size FROM nodes WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);

    int old_size = 0;
    unsigned char *old_content = NULL;
    int old_content_size = 0;

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        old_size = sqlite3_column_int(stmt, 1);
        old_content_size = sqlite3_column_bytes(stmt, 0);
        const unsigned char *blob = (const unsigned char *)sqlite3_column_blob(stmt, 0);

        if (blob && old_content_size > 0) {
            old_content = malloc(old_content_size);
            if (!old_content) {
                sqlite3_finalize(stmt);
                return -ENOMEM;
            }
            memcpy(old_content, blob, old_content_size);
        }
    }
    sqlite3_finalize(stmt);

    int new_size = old_size;
    if ((off_t)(offset + size) > new_size)
        new_size = offset + size;

    unsigned char *new_content = calloc(1, new_size);
    if (!new_content) {
        free(old_content);
        return -ENOMEM;
    }

    if (old_content && old_content_size > 0)
        memcpy(new_content, old_content, old_content_size);

    memcpy(new_content + offset, buf, size);

    sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL);

    sql = "UPDATE nodes SET content = ?, size = ?, mtime = strftime('%s', 'now') WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_blob(stmt, 1, new_content, new_size, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, new_size);
    sqlite3_bind_int(stmt, 3, id);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc == SQLITE_DONE)
        sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL);
    else
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);

    free(new_content);
    free(old_content);

    if (rc != SQLITE_DONE) return -EIO;
    return size;
}

/* ===== truncate ===== */

static int sqlitefs_truncate(const char *path, off_t size,
                             struct fuse_file_info *fi) {
    (void)fi;

    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "SELECT content, size FROM nodes WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);

    const unsigned char *old_content = NULL;
    int old_size = 0;

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        old_size = sqlite3_column_int(stmt, 1);
        old_content = (const unsigned char *)sqlite3_column_blob(stmt, 0);
    }
    sqlite3_finalize(stmt);

    unsigned char *new_content = NULL;
    if (size > 0) {
        new_content = calloc(1, size);
        if (!new_content) return -ENOMEM;
        if (old_content) {
            int to_copy = (old_size < size) ? old_size : size;
            memcpy(new_content, old_content, to_copy);
        }
    }

    sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL);

    sql = "UPDATE nodes SET content = ?, size = ?, mtime = strftime('%s', 'now') WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_blob(stmt, 1, new_content, size > 0 ? size : 0, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, size);
    sqlite3_bind_int(stmt, 3, id);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc == SQLITE_DONE)
        sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL);
    else
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);

    free(new_content);
    if (rc != SQLITE_DONE) return -EIO;
    return 0;
}

/* ===== unlink ===== */

static int sqlitefs_unlink(const char *path) {
    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "DELETE FROM nodes WHERE id = ? AND kind = 'file'";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) return -ENOENT;
    return 0;
}

/* ===== lseek ===== */

static off_t sqlitefs_lseek(const char *path, off_t offset, int whence,
                            struct fuse_file_info *fi) {
    (void)fi;
    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "SELECT size FROM nodes WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);

    int file_size = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        file_size = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);

    off_t new_offset;
    switch (whence) {
        case SEEK_SET: new_offset = offset; break;
        case SEEK_CUR: new_offset = offset; break;
        case SEEK_END: new_offset = file_size + offset; break;
        default: return -EINVAL;
    }
    if (new_offset < 0) return -EINVAL;
    return new_offset;
}

/* ===== release ===== */

static int sqlitefs_release(const char *path, struct fuse_file_info *fi) {
    (void)path; (void)fi;
    return 0;
}

/* ===== flush ===== */

static int sqlitefs_flush(const char *path, struct fuse_file_info *fi) {
    (void)path; (void)fi;
    return 0;
}

/* ===== utimens — убирает предупреждения от touch ===== */

static int sqlitefs_utimens(const char *path, const struct timespec tv[2],
                            struct fuse_file_info *fi) {
    (void)tv; (void)fi;
    int id = get_node_id_by_path(path);
    if (id <= 0) return -ENOENT;

    sqlite3_stmt *stmt;
    const char *sql = "UPDATE nodes SET mtime = strftime('%s', 'now'), atime = strftime('%s', 'now') WHERE id = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return 0;
}

/* ===== Таблица операций ===== */

static struct fuse_operations sqlitefs_oper = {
    .init     = sqlitefs_init,
    .destroy  = sqlitefs_destroy,
    .getattr  = sqlitefs_getattr,
    .readdir  = sqlitefs_readdir,
    .mkdir    = sqlitefs_mkdir,
    .rmdir    = sqlitefs_rmdir,
    .create   = sqlitefs_create,
    .open     = sqlitefs_open,
    .read     = sqlitefs_read,
    .write    = sqlitefs_write,
    .truncate = sqlitefs_truncate,
    .unlink   = sqlitefs_unlink,
    .lseek    = sqlitefs_lseek,
    .release  = sqlitefs_release,
    .flush    = sqlitefs_flush,
    .utimens  = sqlitefs_utimens,
};

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; i++) {
        if (strncmp(argv[i], "-o", 2) == 0 && i + 1 < argc) {
            if (strncmp(argv[i+1], "db=", 3) == 0) {
                db_path = argv[i+1] + 3;
            }
        }
    }
    return fuse_main(argc, argv, &sqlitefs_oper, NULL);
}