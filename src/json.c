/*
 * json.c —— 最小 JSON 工具实现
 */
#include "json.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define JSON_MAX_DEPTH 64

int json_append_string(StrBuf *out, const char *s) {
    if (sb_append_char(out, '"') != 0) return -1;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"': sb_append(out, "\\\""); break;
        case '\\': sb_append(out, "\\\\"); break;
        case '\n': sb_append(out, "\\n"); break;
        case '\r': sb_append(out, "\\r"); break;
        case '\t': sb_append(out, "\\t"); break;
        case '\b': sb_append(out, "\\b"); break;
        case '\f': sb_append(out, "\\f"); break;
        default:
            if (*p < 0x20) sb_appendf(out, "\\u%04x", *p);
            else sb_append_char(out, (char)*p); /* UTF-8 多字节原样输出，JSON 允许 */
        }
    }
    return sb_append_char(out, '"');
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

static int hex4(const char *p, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return -1;
    }
    *out = v;
    return 0;
}

static void put_utf8(StrBuf *out, unsigned cp) {
    char b[4];
    if (cp < 0x80) { b[0] = (char)cp; sb_append_n(out, b, 1); }
    else if (cp < 0x800) {
        b[0] = (char)(0xC0 | (cp >> 6));
        b[1] = (char)(0x80 | (cp & 0x3F));
        sb_append_n(out, b, 2);
    } else if (cp < 0x10000) {
        b[0] = (char)(0xE0 | (cp >> 12));
        b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (char)(0x80 | (cp & 0x3F));
        sb_append_n(out, b, 3);
    } else {
        b[0] = (char)(0xF0 | (cp >> 18));
        b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[3] = (char)(0x80 | (cp & 0x3F));
        sb_append_n(out, b, 4);
    }
}

/* p 指向开头的引号；把解码结果写入 out（out 可为 NULL，仅跳过）；返回字符串之后的位置 */
static const char *parse_string(const char *p, StrBuf *out) {
    if (*p != '"') return NULL;
    p++;
    while (*p && *p != '"') {
        if (*p != '\\') {
            if (out) sb_append_n(out, p, 1);
            p++;
            continue;
        }
        p++;
        char e = *p;
        if (!e) return NULL;
        p++;
        switch (e) {
        case '"': if (out) sb_append_char(out, '"'); break;
        case '\\': if (out) sb_append_char(out, '\\'); break;
        case '/': if (out) sb_append_char(out, '/'); break;
        case 'b': if (out) sb_append_char(out, '\b'); break;
        case 'f': if (out) sb_append_char(out, '\f'); break;
        case 'n': if (out) sb_append_char(out, '\n'); break;
        case 'r': if (out) sb_append_char(out, '\r'); break;
        case 't': if (out) sb_append_char(out, '\t'); break;
        case 'u': {
            unsigned cp;
            if (hex4(p, &cp) != 0) return NULL;
            p += 4;
            /* UTF-16 代理对：😀 这样的组合表示一个字符 */
            if (cp >= 0xD800 && cp <= 0xDBFF && p[0] == '\\' && p[1] == 'u') {
                unsigned lo;
                if (hex4(p + 2, &lo) == 0 && lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    p += 6;
                }
            }
            if (cp >= 0xD800 && cp <= 0xDFFF) cp = '?'; /* 孤立代理，替换掉 */
            if (out) put_utf8(out, cp);
            break;
        }
        default: return NULL;
        }
    }
    return *p == '"' ? p + 1 : NULL;
}

static const char *skip_value(const char *p, int depth) {
    if (depth > JSON_MAX_DEPTH) return NULL;
    p = skip_ws(p);
    if (*p == '"') return parse_string(p, NULL);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        int is_obj = *p == '{';
        p = skip_ws(p + 1);
        if (*p == close) return p + 1;
        for (;;) {
            if (is_obj) {
                p = parse_string(skip_ws(p), NULL);
                if (!p) return NULL;
                p = skip_ws(p);
                if (*p != ':') return NULL;
                p++;
            }
            p = skip_value(p, depth + 1);
            if (!p) return NULL;
            p = skip_ws(p);
            if (*p == ',') { p++; continue; }
            if (*p == close) return p + 1;
            return NULL;
        }
    }
    /* 数字、true、false、null */
    const char *start = p;
    while (*p && (isalnum((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.')) p++;
    return p > start ? p : NULL;
}

/* 在对象 p 中找 key，返回其值的位置 */
static const char *find_member(const char *p, const char *key, size_t keylen) {
    p = skip_ws(p);
    if (*p != '{') return NULL;
    p = skip_ws(p + 1);
    if (*p == '}') return NULL;
    StrBuf k;
    sb_init(&k);
    for (;;) {
        sb_clear(&k);
        p = parse_string(skip_ws(p), &k);
        if (!p) break;
        p = skip_ws(p);
        if (*p != ':') break;
        p = skip_ws(p + 1);
        if (k.len == keylen && memcmp(k.data, key, keylen) == 0) {
            sb_free(&k);
            return p;
        }
        p = skip_value(p, 0);
        if (!p) break;
        p = skip_ws(p);
        if (*p == ',') { p++; continue; }
        break;
    }
    sb_free(&k);
    return NULL;
}

static const char *find_element(const char *p, int index) {
    p = skip_ws(p);
    if (*p != '[') return NULL;
    p = skip_ws(p + 1);
    if (*p == ']') return NULL;
    for (int i = 0;; i++) {
        p = skip_ws(p);
        if (i == index) return p;
        p = skip_value(p, 0);
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p != ',') return NULL;
        p++;
    }
}

int json_get_string(const char *json, const char *path, StrBuf *out) {
    const char *p = json;
    const char *seg = path;
    while (*seg) {
        const char *dot = strchr(seg, '.');
        size_t len = dot ? (size_t)(dot - seg) : strlen(seg);
        int is_index = len > 0;
        for (size_t i = 0; i < len; i++)
            if (!isdigit((unsigned char)seg[i])) is_index = 0;
        p = skip_ws(p);
        if (is_index && *p == '[') p = find_element(p, atoi(seg));
        else p = find_member(p, seg, len);
        if (!p) return -1;
        seg = dot ? dot + 1 : seg + len;
    }
    p = skip_ws(p);
    if (*p != '"') return 1;
    sb_clear(out);
    return parse_string(p, out) ? 0 : -1;
}
