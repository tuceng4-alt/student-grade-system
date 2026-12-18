/*
 * util.h —— 通用工具：动态字符串、UTF-8 显示宽度、安全文件操作、数值解析
 *
 * 本模块不依赖其他任何业务模块，可被所有模块引用。
 */
#ifndef SMS_UTIL_H
#define SMS_UTIL_H

#include <stddef.h>
#include <stdio.h>

/* ---------- 动态字符串（自动扩容） ---------- */
typedef struct {
    char  *data;   /* 始终以 '\0' 结尾（init 后至少为空串） */
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *sb);
void sb_free(StrBuf *sb);
void sb_clear(StrBuf *sb);
int  sb_append(StrBuf *sb, const char *s);
int  sb_append_n(StrBuf *sb, const char *s, size_t n);
int  sb_append_char(StrBuf *sb, char c);
int  sb_appendf(StrBuf *sb, const char *fmt, ...);

/* ---------- 字符串 ---------- */
/* 安全复制：不会越界，也不会把一个 UTF-8 多字节字符截成两半 */
void  str_copy(char *dst, size_t size, const char *src);
/* 原地去掉首尾空白（含 \r \n） */
char *str_trim(char *s);
/* 判断 s 是否以 prefix 开头 */
int   str_starts_with(const char *s, const char *prefix);

/* ---------- UTF-8 显示宽度（中文等宽字符算 2 列） ---------- */
int  utf8_width(const char *s);
/* 按显示宽度截断复制，最多占 max_width 列 */
void utf8_truncate(const char *src, int max_width, char *dst, size_t size);

/* ---------- 数值解析（严格：整串必须是合法数字） ---------- */
int parse_int(const char *s, int *out);
int parse_double(const char *s, double *out);

/* ---------- 文件操作（Windows 下支持中文路径） ---------- */
FILE *u8_fopen(const char *path, const char *mode);
int   u8_remove(const char *path);
int   u8_rename(const char *from, const char *to);
int   file_exists(const char *path);
/* 以仅本人可读写的权限创建文件（POSIX 下 0600），用于存放 API Key 的临时文件 */
FILE *fopen_private(const char *path);

/* 当前本地时间，格式 YYYY-MM-DD HH:MM */
void now_string(char *buf, size_t size);

#endif
