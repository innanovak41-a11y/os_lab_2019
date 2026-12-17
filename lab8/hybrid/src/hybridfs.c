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
#include <curl/curl.h>

static sqlite3 *db = NULL;
static const char *cache_dir = "/tmp/hybrid_cache";
static const char *s3_endpoint = "http://127.0.0.1:4566";
static const char *s3_bucket = "lab-bucket";
static const char *s3_access_key = "test";
static const char *s3_secret_key = "test";
static int ttl_seconds = 60;  // TTL для hot→cold миграции

/* ===== Инициализация ===== */

static void *hybridfs_init(struct fuse_conn_info *conn, struct fuse_config *cfg) {
    (void)conn;
    cfg->kernel_cache = 0;
    cfg->attr_timeout = 0;
    cfg->entry_timeout = 0;

    // Создаём кэш-директорию
    mkdir(cache_dir, 0755);

    // Инициализируем CURL
    curl_global_init(CURL_GLOBAL_ALL);

    // Открываем БД
    int rc = sqlite3_open("/tmp/hybridfs.db", &db);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "Cannot open database: %s\n", sqlite3_errmsg(db));
        return NULL;
    }

    const char *schema =
        "CREATE TABLE IF NOT EXISTS files ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  name TEXT NOT NULL UNIQUE,"
        "  size INTEGER NOT NULL DEFAULT 0,"
        "  tier TEXT NOT NULL CHECK(tier IN ('hot', 'cold')),"
        "  local_path TEXT,"
        "  s3_key TEXT,"
        "  created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),"
        "  accessed_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),"
        "  modified_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"
        ");";
    sqlite3_exec(db, schema, NULL, NULL, NULL);

    return NULL;
}

static void hybridfs_destroy(void *private_data) {
    (void)private_data;
    if (db) sqlite3_close(db);
    curl_global_cleanup();
}

/* ===== Вспомогательные функции ===== */

// Получить запись файла по имени
static int get_file_record(const char *name, int *id, char *tier, char *local_path, char *s3_key, int *size) {
    sqlite3_stmt *stmt;
    const char *sql = "SELECT id, tier, local_path, s3_key, size FROM files WHERE name = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return -1;
    }

    *id = sqlite3_column_int(stmt, 0);
    strncpy(tier, (const char*)sqlite3_column_text(stmt, 1), 10);
    const char *lp = (const char*)sqlite3_column_text(stmt, 2);
    if (lp) strncpy(local_path, lp, 512); else local_path[0] = '\0';
    const char *sk = (const char*)sqlite3_column_text(stmt, 3);
    if (sk) strncpy(s3_key, sk, 512); else s3_key[0] = '\0';
    *size = sqlite3_column_int(stmt, 4);

    sqlite3_finalize(stmt);
    return 0;
}

// Обновить accessed_at
static void touch_access(const char *name) {
    sqlite3_stmt *stmt;
    const char *sql = "UPDATE files SET accessed_at = strftime('%s', 'now') WHERE name = ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

// Переместить файл из hot в cold (загрузить в S3, удалить локально)
static int migrate_to_cold(int id, const char *name, const char *local_path) {
    // Читаем файл
    FILE *f = fopen(local_path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *data = malloc(size);
    fread(data, 1, size, f);
    fclose(f);

    // Загружаем в S3 через CURL
    CURL *curl = curl_easy_init();
    char url[1024];
    snprintf(url, sizeof(url), "%s/%s/%s", s3_endpoint, s3_bucket, name);

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/octet-stream");

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(curl, CURLOPT_READDATA, data);
    curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE, (curl_off_t)size);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_USERPWD, "test:test");
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");

    CURLcode res = curl_easy_perform(curl);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    free(data);

    if (res != CURLE_OK) return -1;

    // Обновляем БД
    sqlite3_stmt *stmt;
    const char *sql = "UPDATE files SET tier='cold', local_path=NULL, s3_key=? WHERE id=?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 2, id);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    // Удаляем локальный файл
    unlink(local_path);

    return 0;
}

// Скачать файл из S3 в кэш
static int download_from_s3(const char *name, const char *local_path) {
    CURL *curl = curl_easy_init();
    char url[1024];
    snprintf(url, sizeof(url), "%s/%s/%s", s3_endpoint, s3_bucket, name);

    FILE *f = fopen(local_path, "wb");
    if (!f) { curl_easy_cleanup(curl); return -1; }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, f);
    curl_easy_setopt(curl, CURLOPT_USERPWD, "test:test");

    CURLcode res = curl_easy_perform(curl);
    fclose(f);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) { unlink(local_path); return -1; }
    return 0;
}

// Проверить TTL и мигрировать старые hot-файлы
static void check_ttl_migration() {
    sqlite3_stmt *stmt;
    const char *sql = "SELECT id, name, local_path FROM files WHERE tier='hot' AND accessed_at < strftime('%s', 'now') - ?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, ttl_seconds);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int id = sqlite3_column_int(stmt, 0);
        const char *name = (const char*)sqlite3_column_text(stmt, 1);
        const char *lp = (const char*)sqlite3_column_text(stmt, 2);
        if (name && lp) migrate_to_cold(id, name, lp);
    }
    sqlite3_finalize(stmt);
}

/* ===== getattr ===== */

static int hybridfs_getattr(const char *path, struct stat *stbuf, struct fuse_file_info *fi) {
    (void)fi;
    memset(stbuf, 0, sizeof(struct stat));

    if (strcmp(path, "/") == 0) {
        stbuf->st_mode = S_IFDIR | 0755;
        stbuf->st_nlink = 2;
        return 0;
    }

    const char *name = path + 1;  // убираем leading '/'
    int id, size;
    char tier[10], local_path[512], s3_key[512];

    if (get_file_record(name, &id, tier, local_path, s3_key, &size) != 0)
        return -ENOENT;

    stbuf->st_mode = S_IFREG | 0644;
    stbuf->st_nlink = 1;
    stbuf->st_size = size;
    return 0;
}

/* ===== readdir ===== */

static int hybridfs_readdir(const char *path, void *buf, fuse_fill_dir_t filler,
                            off_t offset, struct fuse_file_info *fi,
                            enum fuse_readdir_flags flags) {
    (void)offset; (void)fi; (void)flags;

    if (strcmp(path, "/") != 0) return -ENOENT;

    filler(buf, ".", NULL, 0, 0);
    filler(buf, "..", NULL, 0, 0);

    sqlite3_stmt *stmt;
    const char *sql = "SELECT name FROM files";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char*)sqlite3_column_text(stmt, 0);
        filler(buf, name, NULL, 0, 0);
    }
    sqlite3_finalize(stmt);
    return 0;
}

/* ===== create ===== */

static int hybridfs_create(const char *path, mode_t mode, struct fuse_file_info *fi) {
    (void)mode; (void)fi;

    const char *name = path + 1;
    char local_path[512];
    snprintf(local_path, sizeof(local_path), "%s/%s", cache_dir, name);

    // Создаём пустой файл в кэше
    FILE *f = fopen(local_path, "wb");
    if (!f) return -EIO;
    fclose(f);

    // Записываем в БД
    sqlite3_stmt *stmt;
    const char *sql = "INSERT INTO files (name, tier, local_path, size) VALUES (?, 'hot', ?, 0)";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, local_path, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return (rc == SQLITE_DONE) ? 0 : -EIO;
}

/* ===== open ===== */

static int hybridfs_open(const char *path, struct fuse_file_info *fi) {
    (void)fi;

    const char *name = path + 1;
    int id, size;
    char tier[10], local_path[512], s3_key[512];

    if (get_file_record(name, &id, tier, local_path, s3_key, &size) != 0)
        return -ENOENT;

    // Если файл в cold tier — скачиваем в кэш
    if (strcmp(tier, "cold") == 0) {
        char new_local[512];
        snprintf(new_local, sizeof(new_local), "%s/%s", cache_dir, name);
        if (download_from_s3(name, new_local) != 0) return -EIO;

        sqlite3_stmt *stmt;
        const char *sql = "UPDATE files SET tier='hot', local_path=? WHERE id=?";
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        sqlite3_bind_text(stmt, 1, new_local, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 2, id);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }

    touch_access(name);
    return 0;
}

/* ===== read ===== */

static int hybridfs_read(const char *path, char *buf, size_t size,
                         off_t offset, struct fuse_file_info *fi) {
    (void)fi;

    const char *name = path + 1;
    int id, file_size;
    char tier[10], local_path[512], s3_key[512];

    if (get_file_record(name, &id, tier, local_path, s3_key, &file_size) != 0)
        return -ENOENT;

    FILE *f = fopen(local_path, "rb");
    if (!f) return -EIO;

    fseek(f, offset, SEEK_SET);
    size_t to_read = size;
    if ((off_t)(offset + to_read) > file_size)
        to_read = file_size - offset;

    size_t read = fread(buf, 1, to_read, f);
    fclose(f);

    touch_access(name);
    return read;
}

/* ===== write ===== */

static int hybridfs_write(const char *path, const char *buf, size_t size,
                          off_t offset, struct fuse_file_info *fi) {
    (void)fi;

    const char *name = path + 1;
    int id, file_size;
    char tier[10], local_path[512], s3_key[512];

    if (get_file_record(name, &id, tier, local_path, s3_key, &file_size) != 0)
        return -ENOENT;

    FILE *f = fopen(local_path, "r+b");
    if (!f) return -EIO;

    fseek(f, offset, SEEK_SET);
    fwrite(buf, 1, size, f);

    // Обновляем размер
    fseek(f, 0, SEEK_END);
    int new_size = ftell(f);
    fclose(f);

    sqlite3_stmt *stmt;
    const char *sql = "UPDATE files SET size=?, modified_at=strftime('%s', 'now') WHERE id=?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, new_size);
    sqlite3_bind_int(stmt, 2, id);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    touch_access(name);
    return size;
}

/* ===== unlink ===== */

static int hybridfs_unlink(const char *path) {
    const char *name = path + 1;
    int id, size;
    char tier[10], local_path[512], s3_key[512];

    if (get_file_record(name, &id, tier, local_path, s3_key, &size) != 0)
        return -ENOENT;

    // Удаляем локальный файл
    if (local_path[0]) unlink(local_path);

    // Удаляем из S3 если cold
    if (strcmp(tier, "cold") == 0 && s3_key[0]) {
        CURL *curl = curl_easy_init();
        char url[1024];
        snprintf(url, sizeof(url), "%s/%s/%s", s3_endpoint, s3_bucket, s3_key);
        curl_easy_setopt(curl, CURLOPT_URL, url);
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "DELETE");
        curl_easy_setopt(curl, CURLOPT_USERPWD, "test:test");
        curl_easy_perform(curl);
        curl_easy_cleanup(curl);
    }

    // Удаляем из БД
    sqlite3_stmt *stmt;
    const char *sql = "DELETE FROM files WHERE id=?";
    sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, id);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return 0;
}

/* ===== Таблица операций ===== */

static struct fuse_operations hybridfs_oper = {
    .init     = hybridfs_init,
    .destroy  = hybridfs_destroy,
    .getattr  = hybridfs_getattr,
    .readdir  = hybridfs_readdir,
    .create   = hybridfs_create,
    .open     = hybridfs_open,
    .read     = hybridfs_read,
    .write    = hybridfs_write,
    .unlink   = hybridfs_unlink,
};

int main(int argc, char *argv[]) {
    return fuse_main(argc, argv, &hybridfs_oper, NULL);
}