// Storage: internal FAT partition at /data + small safe-file helpers shared by every app.
// Builds on the device (ESP_PLATFORM) and in the PC simulator, where /data and /sd map to folders.
#include "jx_core.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <sys/stat.h>

#ifdef ESP_PLATFORM
#include <dirent.h>
#include <sys/unistd.h>
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "jx_hal.h"
#include "jx_led.h"
#include "wear_levelling.h"
#include "esp_heap_caps.h"
static const char *TAG = "jx.storage";
#else
#include <direct.h>
#include <io.h>
#include <filesystem>
#include <string>
#endif

namespace jx::storage {

#ifdef ESP_PLATFORM
static bool s_data;
int g_storage_mount_cost;
static wl_handle_t s_wl = WL_INVALID_HANDLE;
static inline const char *P(const char *p) { return p; }

esp_err_t init()
{
    if (s_data) return ESP_OK;
    esp_vfs_fat_mount_config_t mc = {};
    mc.format_if_mount_failed = true;  // only ever the internal "sys" partition (never the microSD card)
    mc.max_files = 4;  // each slot reserves a sector buffer in RAM
    mc.allocation_unit_size = 4096;
    size_t h0 = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    esp_err_t e = esp_vfs_fat_spiflash_mount_rw_wl("/data", "sys", &mc, &s_wl);
    g_storage_mount_cost = (int)(h0 - heap_caps_get_free_size(MALLOC_CAP_8BIT));
    s_data = e == ESP_OK;
    if (!s_data) ESP_LOGE(TAG, "internal storage mount failed: %s", esp_err_to_name(e));
    else ESP_LOGI(TAG, "/data mounted");
    return e;
}
bool data_ok() { return s_data; }
bool sd_ok() { return hal::sd_state() == hal::SdState::Mounted; }

bool space(const char *path, uint64_t *free_b, uint64_t *total_b)
{
    uint64_t tot = 0, fr = 0;
    esp_err_t e;
    if (!strncmp(path, "/data", 5)) e = esp_vfs_fat_info("/data", &tot, &fr);
    else if (!strncmp(path, "/sd", 3)) e = esp_vfs_fat_info("/sd", &tot, &fr);
    else return false;
    if (e != ESP_OK) return false;
    if (free_b) *free_b = fr;
    if (total_b) *total_b = tot;
    return true;
}
#else
// PC simulator: "/data/x" -> "<sim root>/data/x". The root comes from JX_SIM_ROOT (default ./simfs).
static std::string s_buf[4];
static int s_bi;
static const char *P(const char *p)
{
    const char *root = getenv("JX_SIM_ROOT");
    std::string &b = s_buf[s_bi++ & 3];
    b = std::string(root ? root : "simfs") + p;
    return b.c_str();
}
esp_err_t init() { _mkdir(P("")); _mkdir(P("/data")); _mkdir(P("/sd")); return ESP_OK; }
bool data_ok() { return true; }
bool sd_ok() { return getenv("JX_SIM_NOSD") == nullptr; }
bool space(const char *path, uint64_t *free_b, uint64_t *total_b)
{
    // /sd: the PC disk holding the sim folder (so the link simulator accepts big uploads).
    if (!strncmp(path, "/sd", 3)) {
        std::error_code ec;
        std::filesystem::space_info si = std::filesystem::space(P("/sd"), ec);
        if (!ec) {
            if (free_b) *free_b = si.available;
            if (total_b) *total_b = si.capacity;
            return true;
        }
    }
    // /data: as on the device, 872 KB in 4 KB clusters (measured), minus what the sim folder holds, so a script can
    // fill it (mkfile /data/big.bin 860000) and see what the apps do when it is full.
    const uint64_t total = 872 * 1024, cl = 4096;
    uint64_t used = 0;
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(P("/data"), ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_directory(ec)) used += cl;
        else used += (it->file_size(ec) + cl - 1) / cl * cl;
    }
    if (free_b) *free_b = used >= total ? 0 : total - used;
    if (total_b) *total_b = total;
    return true;
}
static int mkdir(const char *p, int) { return _mkdir(p); }
static int rmdir(const char *p) { return _rmdir(p); }
static void fsync(int) {}
#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#endif
#define fileno _fileno
#endif

bool exists(const char *path)
{
    struct stat st;
    return stat(P(path), &st) == 0;
}

long file_size(const char *path)
{
    struct stat st;
    if (stat(P(path), &st) != 0) return -1;
    return (long)st.st_size;
}

bool ensure_dir(const char *path)
{
    char tmp[512];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof tmp) return false;
    memcpy(tmp, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == 0) {
            char c = tmp[i];
            tmp[i] = 0;
            struct stat st;
            if (stat(P(tmp), &st) != 0 && mkdir(P(tmp), 0775) != 0 && errno != EEXIST) return false;
            tmp[i] = c;
        }
    }
    return true;
}

bool remove(const char *path) { return ::remove(P(path)) == 0; }

bool remove_dir(const char *path) { return rmdir(P(path)) == 0; }

bool info(const char *path, bool *is_dir, long *size, time_t *mtime)
{
    struct stat st;
    if (stat(P(path), &st) != 0) return false;
    if (is_dir) *is_dir = S_ISDIR(st.st_mode);
    if (size) *size = (long)st.st_size;
    if (mtime) *mtime = st.st_mtime;
    return true;
}

FILE *open(const char *path, const char *mode)
{
#ifdef ESP_PLATFORM
    if (!strncmp(path, "/sd/", 4)) led::pulse(led::Event::Sd);  // status light: card activity
#endif
    return fopen(P(path), mode);
}

bool rename(const char *from, const char *to)
{
    if (exists(to) && strcmp(from, to) != 0) return false;  // FAT cannot rename over a file: caller decides
    return ::rename(P(from), P(to)) == 0;
}

static int s_write_err;
int last_write_error() { return s_write_err; }

// A failed write on a volume with less free space than the data (plus one cluster of slack) was a full volume:
// FAT does not report "disk full" as an error, the write just comes up short with errno untouched.
static int classify(const char *path, size_t len, int err, uint64_t slack)
{
    uint64_t fr;
    if (space(path, &fr, nullptr) && fr < (uint64_t)len + slack) return ENOSPC;
    return err ? err : EIO;
}

bool write_atomic(const char *path, const void *data, size_t len)
{
    s_write_err = 0;
    char tmp[168];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) { s_write_err = ENAMETOOLONG; return false; }
#ifdef ESP_PLATFORM
    if (!strncmp(path, "/sd/", 4)) led::pulse(led::Event::Sd);
#endif
    const bool on_data = !strncmp(path, "/data/", 6);
#ifndef ESP_PLATFORM
    if (!strncmp(path, "/sd/", 4) && !sd_ok()) { s_write_err = EIO; return false; }  // the card was taken out
#endif
    // Internal storage: check the room first (the new copy is written next to the old one, rounded up to 4 KB
    // clusters). Cheap on this small volume; not done on the card, where the first free-space count of a big FAT32
    // card can take seconds.
    if (on_data) {
        uint64_t fr;
        if (space(path, &fr, nullptr) && fr < ((uint64_t)len + 4095) / 4096 * 4096) { s_write_err = ENOSPC; return false; }
    }
    const uint64_t slack = on_data ? 4096 : 65536;
    errno = 0;
    FILE *f = fopen(P(tmp), "wb");
    if (!f) { s_write_err = classify(path, len, errno, slack); return false; }
    bool ok = len == 0 || fwrite(data, 1, len, f) == len;
    ok = fflush(f) == 0 && ok;
    if (ok) fsync(fileno(f));
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        s_write_err = classify(path, len, errno, slack);
        ::remove(P(tmp));
        return false;
    }
    // FAT cannot rename over an existing file. If power dies between these two calls, read_all() finds
    // only the complete .tmp and restores it.
    ::remove(P(path));
    if (::rename(P(tmp), P(path)) != 0) { s_write_err = errno ? errno : EIO; return false; }
    return true;
}

long read_all(const char *path, void *buf, size_t cap)
{
    FILE *f = fopen(P(path), "rb");
    if (!f) {
        char tmp[168];
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        if (::rename(P(tmp), P(path)) != 0) return -1;  // nothing to recover
        f = fopen(P(path), "rb");
        if (!f) return -1;
    }
    size_t n = cap ? fread(buf, 1, cap, f) : 0;
    fclose(f);
    return (long)n;
}

int list_dir(const char *path, ListFn fn, void *ctx)
{
    int n = 0;
#ifdef ESP_PLATFORM
    DIR *d = opendir(path);
    if (!d) return -1;
    char full[520];
    while (struct dirent *e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(full, sizeof full, "%s/%s", path, e->d_name);
        struct stat st = {};
        stat(full, &st);
        n++;
        if (!fn(ctx, e->d_name, e->d_type == DT_DIR, (long)st.st_size, st.st_mtime)) break;
    }
    closedir(d);
#else
    std::string pat = std::string(P(path)) + "/*";
    struct _finddata_t fd;
    intptr_t h = _findfirst(pat.c_str(), &fd);
    if (h == -1) return exists(path) ? 0 : -1;
    do {
        if (!strcmp(fd.name, ".") || !strcmp(fd.name, "..")) continue;
        n++;
        if (!fn(ctx, fd.name, (fd.attrib & _A_SUBDIR) != 0, (long)fd.size, (time_t)fd.time_write)) break;
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
#endif
    return n;
}

#ifdef ESP_PLATFORM
namespace {
constexpr long kCluster = 4096;
long round_up(long n) { return (n + kCluster - 1) / kCluster * kCluster; }
// Bytes the files and folders under `dir` occupy (cluster-rounded; a folder takes one cluster).
long tree_bytes(const char *dir, int depth)
{
    struct Ctx { const char *dir; int depth; long sum; } c = {dir, depth, kCluster};
    list_dir(dir, [](void *vp, const char *name, bool is_dir, long size, time_t) {
        auto *c = (Ctx *)vp;
        if (is_dir) {
            char sub[200];
            snprintf(sub, sizeof sub, "%s/%s", c->dir, name);
            c->sum += c->depth < 6 ? tree_bytes(sub, c->depth + 1) : kCluster;
        } else {
            c->sum += round_up(size);
        }
        return true;
    }, &c);
    return c.sum;
}
// Copies the tree `from` into `to` (created). false on the first error.
bool copy_tree(const char *from, const char *to, char *buf, size_t cap, int depth)
{
    if (depth > 6 || !ensure_dir(to)) return false;
    struct Ctx { const char *from, *to; char *buf; size_t cap; int depth; bool ok; } c = {from, to, buf, cap, depth, true};
    list_dir(from, [](void *vp, const char *name, bool is_dir, long, time_t) {
        auto *c = (Ctx *)vp;
        char a[200], b[200];
        snprintf(a, sizeof a, "%s/%s", c->from, name);
        snprintf(b, sizeof b, "%s/%s", c->to, name);
        if (is_dir) { c->ok = copy_tree(a, b, c->buf, c->cap, c->depth + 1); return c->ok; }
        FILE *in = fopen(a, "rb"), *out = in ? fopen(b, "wb") : nullptr;
        c->ok = in && out;
        while (c->ok) {
            size_t n = fread(c->buf, 1, c->cap, in);
            if (!n) break;
            c->ok = fwrite(c->buf, 1, n, out) == n;
        }
        if (in) fclose(in);
        if (out && fclose(out) != 0) c->ok = false;
        return c->ok;
    }, &c);
    return c.ok;
}
}  // namespace

long data_lost_bytes()
{
    uint64_t fr = 0, tot = 0;
    if (!s_data || !space("/data", &fr, &tot)) return 0;
    long used = (long)(tot - fr), held = tree_bytes("/data", 0);
    return used > held ? used - held : 0;
}

bool repair_data(char *msg, size_t cap)
{
    if (!s_data) { snprintf(msg, cap, "Internal storage is not mounted"); return false; }
    if (!sd_ok()) { snprintf(msg, cap, "Insert the microSD card first (it keeps a backup)"); return false; }
    char bak[64];
    snprintf(bak, sizeof bak, "/sd/janus/backup/data-%lld", (long long)time(nullptr));
    const size_t kBuf = 2048;
    char *buf = (char *)malloc(kBuf);
    if (!buf) { snprintf(msg, cap, "Out of memory"); return false; }
    bool ok = copy_tree("/data", bak, buf, kBuf, 0);
    if (!ok) { free(buf); snprintf(msg, cap, "Backup to the card failed: nothing changed"); return false; }
    ESP_LOGW(TAG, "repair: backup in %s, formatting /data", bak);
    esp_vfs_fat_mount_config_t mc = {};
    mc.format_if_mount_failed = true;
    mc.max_files = 4;
    mc.allocation_unit_size = 4096;
    if (esp_vfs_fat_spiflash_format_cfg_rw_wl("/data", "sys", &mc) != ESP_OK) {
        free(buf);
        snprintf(msg, cap, "Format failed. Your files are in %s", bak);
        return false;
    }
    ok = copy_tree(bak, "/data", buf, kBuf, 0);
    free(buf);
    if (!ok) { snprintf(msg, cap, "Restore failed. Your files are in %s", bak); return false; }
    uint64_t fr = 0, tot = 0;
    space("/data", &fr, &tot);
    snprintf(msg, cap, "Repaired: %u KB free. Backup kept in %s", (unsigned)(fr / 1024), bak);
    return true;
}
#else
long data_lost_bytes() { return 0; }
bool repair_data(char *msg, size_t cap) { snprintf(msg, cap, "Not needed in the simulator"); return true; }
#endif

}  // namespace jx::storage
