/*
 * util.c —— 通用工具实现
 */
#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/* ======================= StrBuf ======================= */

void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
    sb_append(sb, ""); /* 保证 data 非空 */
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = sb->cap = 0;
}

void sb_clear(StrBuf *sb) {
    sb->len = 0;
    if (sb->data) sb->data[0] = '\0';
}

static int sb_reserve(StrBuf *sb, size_t need) {
    if (need + 1 <= sb->cap) return 0;
    size_t ncap = sb->cap ? sb->cap : 64;
    while (ncap < need + 1) ncap *= 2;
    char *p = (char *)realloc(sb->data, ncap);
    if (!p) return -1;
    sb->data = p;
    sb->cap = ncap;
    return 0;
}

int sb_append_n(StrBuf *sb, const char *s, size_t n) {
    if (sb_reserve(sb, sb->len + n) != 0) return -1;
    if (n) memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return 0;
}

int sb_append(StrBuf *sb, const char *s) {
    return sb_append_n(sb, s, strlen(s));
}

int sb_append_char(StrBuf *sb, char c) {
    return sb_append_n(sb, &c, 1);
}

int sb_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return -1; }
    if (sb_reserve(sb, sb->len + (size_t)n) != 0) { va_end(ap2); return -1; }
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    sb->len += (size_t)n;
    return 0;
}

/* ======================= 字符串 ======================= */

void str_copy(char *dst, size_t size, const char *src) {
    if (size == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= size) {
        n = size - 1;
        /* 回退到一个完整 UTF-8 字符的边界：continuation 字节形如 10xxxxxx */
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

char *str_trim(char *s) {
    if (!s) return s;
    char *p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

int str_starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

/* ======================= UTF-8 宽度 ======================= */

/* 解码一个 UTF-8 字符，返回字节数；非法字节按 1 字节处理 */
static int utf8_decode(const unsigned char *s, unsigned int *cp) {
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *cp = ((unsigned)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        return 2;
    }
    if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *cp = ((unsigned)(s[0] & 0x0F) << 12) | ((unsigned)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        return 3;
    }
    if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
        (s[3] & 0xC0) == 0x80) {
        *cp = ((unsigned)(s[0] & 0x07) << 18) | ((unsigned)(s[1] & 0x3F) << 12) |
              ((unsigned)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        return 4;
    }
    *cp = '?';
    return 1;
}

/* 东亚宽字符（中日韩文字、全角符号）占 2 列 */
static int cp_width(unsigned int cp) {
    if (cp == 0) return 0;
    if (cp >= 0x300 && cp <= 0x36F) return 0; /* 组合附加符号 */
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0x303E) ||
        (cp >= 0x3041 && cp <= 0x33FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
        (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xA000 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) ||
        (cp >= 0x20000 && cp <= 0x3FFFD))
        return 2;
    return 1;
}

int utf8_width(const char *s) {
    int w = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned int cp;
        p += utf8_decode(p, &cp);
        w += cp_width(cp);
    }
    return w;
}

void utf8_truncate(const char *src, int max_width, char *dst, size_t size) {
    const unsigned char *p = (const unsigned char *)src;
    size_t out = 0;
    int w = 0;
    while (*p) {
        unsigned int cp;
        int n = utf8_decode(p, &cp);
        int cw = cp_width(cp);
        if (w + cw > max_width || out + (size_t)n + 1 > size) break;
        memcpy(dst + out, p, (size_t)n);
        out += (size_t)n;
        w += cw;
        p += n;
    }
    if (size) dst[out] = '\0';
}

/* ======================= 数值解析 ======================= */

int parse_int(const char *s, int *out) {
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (*s == '\0') return -1;
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    while (isspace((unsigned char)*end)) end++;
    if (*end != '\0' || errno == ERANGE || v < INT_MIN || v > INT_MAX) return -1;
    *out = (int)v;
    return 0;
}

int parse_double(const char *s, double *out) {
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (*s == '\0') return -1;
    char *end;
    errno = 0;
    double v = strtod(s, &end);
    while (isspace((unsigned char)*end)) end++;
    if (*end != '\0' || errno == ERANGE || v != v) return -1; /* v != v 表示 NaN */
    *out = v;
    return 0;
}

/* ======================= 文件 ======================= */

#ifdef _WIN32
/* UTF-8 -> UTF-16，调用者负责 free */
static wchar_t *to_wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}
#endif

FILE *u8_fopen(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t *wp = to_wide(path), *wm = to_wide(mode);
    FILE *f = (wp && wm) ? _wfopen(wp, wm) : NULL;
    free(wp);
    free(wm);
    return f;
#else
    return fopen(path, mode);
#endif
}

int u8_remove(const char *path) {
#ifdef _WIN32
    wchar_t *wp = to_wide(path);
    int r = wp ? _wremove(wp) : -1;
    free(wp);
    return r;
#else
    return remove(path);
#endif
}

int u8_rename(const char *from, const char *to) {
#ifdef _WIN32
    wchar_t *wf = to_wide(from), *wt = to_wide(to);
    int r = -1;
    if (wf && wt) {
        _wremove(wt); /* Windows 的 rename 不会覆盖已有文件 */
        r = _wrename(wf, wt);
    }
    free(wf);
    free(wt);
    return r;
#else
    return rename(from, to);
#endif
}

int file_exists(const char *path) {
    FILE *f = u8_fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

FILE *fopen_private(const char *path) {
#ifdef _WIN32
    return u8_fopen(path, "wb");
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
    if (fd < 0) return NULL;
    FILE *f = fdopen(fd, "wb");
    if (!f) close(fd);
    return f;
#endif
}

void now_string(char *buf, size_t size) {
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    if (!tm || strftime(buf, size, "%Y-%m-%d %H:%M", tm) == 0) str_copy(buf, size, "");
}
