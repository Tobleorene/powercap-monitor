#define _GNU_SOURCE

#include "pc_core.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

void pc_paths_init(pc_paths *p)
{
    const char *root = getenv(PC_ENV_SYSFS_ROOT);
    const char *state = getenv(PC_ENV_STATE_DIR);

    if (root != NULL && root[0] != '\0') {
        pc_copy(p->sysfs_root, sizeof(p->sysfs_root), root);
    } else {
        pc_copy(p->sysfs_root, sizeof(p->sysfs_root), PC_DEFAULT_SYSFS_ROOT);
    }
    if (state != NULL && state[0] != '\0') {
        pc_copy(p->state_dir, sizeof(p->state_dir), state);
    } else {
        pc_copy(p->state_dir, sizeof(p->state_dir), PC_DEFAULT_STATE_DIR);
    }
}

bool pc_parse_i64(const char *s, int64_t *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (*s == '\0') {
        return false;
    }
    errno = 0;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || end == s) {
        return false;
    }
    while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') {
        end++;
    }
    if (*end != '\0') {
        return false;
    }
    *out = (int64_t)v;
    return true;
}

bool pc_parse_u64(const char *s, uint64_t *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (*s == '\0' || *s == '-') {
        return false;
    }
    errno = 0;
    char *end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno != 0 || end == s) {
        return false;
    }
    while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') {
        end++;
    }
    if (*end != '\0') {
        return false;
    }
    *out = (uint64_t)v;
    return true;
}

bool pc_parse_double(const char *s, double *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (*s == '\0') {
        return false;
    }
    errno = 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (errno != 0 || end == s) {
        return false;
    }
    while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') {
        end++;
    }
    if (*end != '\0') {
        return false;
    }
    *out = v;
    return true;
}

int64_t pc_clamp_i64(int64_t v, int64_t lo, int64_t hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

double pc_clamp_double(double v, double lo, double hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

bool pc_read_text(const char *path, char *buf, size_t bufsz)
{
    if (path == NULL || buf == NULL || bufsz == 0) {
        return false;
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    ssize_t n = read(fd, buf, bufsz - 1);
    int saved = errno;
    close(fd);
    if (n < 0) {
        errno = saved;
        return false;
    }
    buf[n] = '\0';
    size_t len = (size_t)n;
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' ||
                       buf[len - 1] == ' ' || buf[len - 1] == '\t')) {
        buf[--len] = '\0';
    }
    return true;
}

bool pc_read_i64(const char *path, int64_t *out)
{
    char buf[128];
    if (!pc_read_text(path, buf, sizeof(buf))) {
        return false;
    }
    return pc_parse_i64(buf, out);
}

bool pc_read_u64(const char *path, uint64_t *out)
{
    char buf[128];
    if (!pc_read_text(path, buf, sizeof(buf))) {
        return false;
    }
    return pc_parse_u64(buf, out);
}

bool pc_write_text(const char *path, const char *text)
{
    if (path == NULL || text == NULL) {
        return false;
    }
    int fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    size_t len = strlen(text);
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, text + off, len - off);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            close(fd);
            return false;
        }
        off += (size_t)n;
    }
    close(fd);
    return true;
}

bool pc_atomic_write(const char *path, const char *text, unsigned int mode)
{
    if (path == NULL || text == NULL) {
        return false;
    }
    char tmp[PC_PATH_MAX + 32];
    char suffix[32];
    int sl = snprintf(suffix, sizeof(suffix), ".tmp.%ld", (long)getpid());
    size_t plen = strnlen(path, sizeof(tmp) - 1);
    if (sl < 0 || (size_t)sl >= sizeof(suffix) || plen + (size_t)sl + 1 > sizeof(tmp)) {
        return false;
    }
    memcpy(tmp, path, plen);
    memcpy(tmp + plen, suffix, (size_t)sl + 1);

    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, (mode_t)mode);
    if (fd < 0) {
        return false;
    }
    size_t len = strlen(text);
    size_t off = 0;
    bool ok = true;
    while (off < len) {
        ssize_t n = write(fd, text + off, len - off);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            ok = false;
            break;
        }
        off += (size_t)n;
    }
    if (ok && fsync(fd) != 0) {
        ok = false;
    }
    if (close(fd) != 0) {
        ok = false;
    }
    if (!ok) {
        unlink(tmp);
        return false;
    }
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    char dirbuf[PC_PATH_MAX];
    pc_copy(dirbuf, sizeof(dirbuf), path);
    char *slash = strrchr(dirbuf, '/');
    if (slash != NULL) {
        if (slash == dirbuf) {
            dirbuf[1] = '\0';
        } else {
            *slash = '\0';
        }
        int dfd = open(dirbuf, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (dfd >= 0) {
            fsync(dfd);
            close(dfd);
        }
    }
    return true;
}

int pc_join(char *dst, size_t dstsz, const char *a, const char *b)
{
    if (dst == NULL || a == NULL || b == NULL) {
        return -1;
    }
    size_t alen = strlen(a);
    size_t blen = strlen(b);
    int slash = (alen > 0 && a[alen - 1] != '/') ? 1 : 0;
    if (alen + (size_t)slash + blen + 1 > dstsz) {
        return -1;
    }
    memcpy(dst, a, alen);
    if (slash) {
        dst[alen] = '/';
        alen++;
    }
    memcpy(dst + alen, b, blen + 1);
    return 0;
}

void pc_copy(char *dst, size_t dstsz, const char *src)
{
    if (dst == NULL || src == NULL || dstsz == 0) {
        return;
    }
    size_t n = strnlen(src, dstsz - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

bool pc_path_exists(const char *path)
{
    struct stat st;
    return path != NULL && stat(path, &st) == 0;
}

bool pc_path_is_dir(const char *path)
{
    struct stat st;
    return path != NULL && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
