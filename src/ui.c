/*
 * ui.c —— 控制台界面工具实现
 */
#include "ui.h"
#include "util.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define ISATTY _isatty
#define FILENO _fileno
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#else
#include <unistd.h>
#define ISATTY isatty
#define FILENO fileno
#endif

static int g_color = 1;
static int g_ascii = 0;
int g_input_eof = 0;

void ui_init(int color, int ascii) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode)) {
        if (!SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) color = 0; /* 老系统不支持 ANSI */
    }
#endif
    /* 输出被重定向到文件时关闭颜色，避免文件里出现控制字符 */
    if (!ISATTY(FILENO(stdout))) color = 0;
    g_color = color;
    g_ascii = ascii;
}

void ui_set_color(int on) { g_color = on && ISATTY(FILENO(stdout)); }
void ui_set_ascii(int on) { g_ascii = on; }
int ui_color_enabled(void) { return g_color; }
int ui_ascii_enabled(void) { return g_ascii; }
int ui_interactive(void) { return ISATTY(FILENO(stdin)); }

void ui_color(const char *code) {
    if (g_color) printf("\033[%sm", code);
}

void ui_clear(void) {
    if (g_color) printf("\033[2J\033[H");
    else printf("\n");
}

static const char *hline(void) { return g_ascii ? "-" : "─"; }
static const char *dline(void) { return g_ascii ? "=" : "═"; }

void ui_hr(int width) {
    ui_color(C_DIM);
    for (int i = 0; i < width; i++) fputs(hline(), stdout);
    ui_color(C_RESET);
    putchar('\n');
}

void ui_title(const char *title, const char *subtitle) {
    int w = 60;
    ui_color(C_CYAN);
    for (int i = 0; i < w; i++) fputs(dline(), stdout);
    printf("\n");
    ui_color(C_RESET);
    int tw = utf8_width(title);
    printf("%*s", tw < w ? (w - tw) / 2 : 0, "");
    ui_color(C_BOLD);
    printf("%s\n", title);
    ui_color(C_RESET);
    if (subtitle && *subtitle) {
        int sw = utf8_width(subtitle);
        printf("%*s", sw < w ? (w - sw) / 2 : 0, "");
        ui_color(C_DIM);
        printf("%s\n", subtitle);
        ui_color(C_RESET);
    }
    ui_color(C_CYAN);
    for (int i = 0; i < w; i++) fputs(dline(), stdout);
    ui_color(C_RESET);
    printf("\n");
}

void ui_section(const char *title) {
    printf("\n");
    ui_color(C_BOLD);
    ui_color(C_CYAN);
    printf("%s %s\n", g_ascii ? ">>" : "▌", title);
    ui_color(C_RESET);
}

void ui_menu_item(const char *key, const char *text, const char *hint) {
    printf("   ");
    ui_color(C_BOLD);
    ui_color(C_YELLOW);
    printf("[%s]", key);
    ui_color(C_RESET);
    printf(" ");
    ui_cell(text, 22, ALIGN_LEFT);
    if (hint && *hint) {
        ui_color(C_DIM);
        printf("%s", hint);
        ui_color(C_RESET);
    }
    printf("\n");
}

static void ui_msg(const char *color, const char *tag, const char *fmt, va_list ap) {
    ui_color(color);
    printf("%s ", tag);
    ui_color(C_RESET);
    vprintf(fmt, ap);
    printf("\n");
}

void ui_ok(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ui_msg(C_GREEN, g_ascii ? "[OK]" : "✔", fmt, ap);
    va_end(ap);
}

void ui_err(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ui_msg(C_RED, g_ascii ? "[X]" : "✘", fmt, ap);
    va_end(ap);
}

void ui_warn(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ui_msg(C_YELLOW, g_ascii ? "[!]" : "!", fmt, ap);
    va_end(ap);
}

void ui_info(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ui_msg(C_CYAN, g_ascii ? "[i]" : "i", fmt, ap);
    va_end(ap);
}

void ui_cell(const char *text, int width, Align align) {
    char buf[256];
    if (utf8_width(text) > width) {
        utf8_truncate(text, width > 2 ? width - 2 : width, buf, sizeof(buf));
        if (width > 2) strcat(buf, "..");
    } else {
        str_copy(buf, sizeof(buf), text);
    }
    int pad = width - utf8_width(buf);
    if (pad < 0) pad = 0;
    int left = align == ALIGN_RIGHT ? pad : align == ALIGN_CENTER ? pad / 2 : 0;
    printf("%*s%s%*s", left, "", buf, pad - left, "");
}

void ui_score_cell(double score, double pass_line, double excellent_line, int width) {
    char buf[32];
    if (score < 0) {
        ui_color(C_DIM);
        ui_cell("--", width, ALIGN_RIGHT);
        ui_color(C_RESET);
        return;
    }
    if (score == (int)score) snprintf(buf, sizeof(buf), "%d", (int)score);
    else snprintf(buf, sizeof(buf), "%.1f", score);
    if (score < pass_line - 1e-9) ui_color(C_RED);
    else if (score >= excellent_line - 1e-9) ui_color(C_GREEN);
    ui_cell(buf, width, ALIGN_RIGHT);
    ui_color(C_RESET);
}

void ui_bar(double value, double max, int width, const char *color) {
    int n = max > 0 ? (int)(value / max * width + 0.5) : 0;
    if (n > width) n = width;
    if (n == 0 && value > 0) n = 1;  /* 非零值至少画一格，避免看不见 */
    ui_color(color);
    for (int i = 0; i < n; i++) fputs(g_ascii ? "#" : "█", stdout);
    ui_color(C_RESET);
    ui_color(C_DIM);
    for (int i = n; i < width; i++) fputs(g_ascii ? "." : "·", stdout);
    ui_color(C_RESET);
}

/* ---------------- 输入 ---------------- */

#ifdef _WIN32
/* Windows 控制台用 ReadConsoleW 读宽字符再转 UTF-8，保证中文输入正确 */
static int win_console_read(char *buf, size_t size) {
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if (h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) return -2; /* 不是控制台，走 fgets */
    wchar_t wbuf[1024];
    DWORD nread = 0;
    if (!ReadConsoleW(h, wbuf, 1023, &nread, NULL) || nread == 0) return -1;
    wbuf[nread] = 0;
    if (wbuf[0] == 0x1A) return -1; /* Ctrl+Z */
    while (nread > 0 && (wbuf[nread - 1] == L'\n' || wbuf[nread - 1] == L'\r')) wbuf[--nread] = 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, (int)size, NULL, NULL);
    if (n <= 0) buf[0] = '\0';
    return 0;
}
#endif

int ui_read_line(const char *prompt, char *buf, size_t size) {
    if (prompt) {
        ui_color(C_BOLD);
        printf("%s", prompt);
        ui_color(C_RESET);
    }
    fflush(stdout);
    if (g_input_eof) { buf[0] = '\0'; return -1; }
#ifdef _WIN32
    int r = win_console_read(buf, size);
    if (r == 0) { str_trim(buf); return 0; }
    if (r == -1) { g_input_eof = 1; buf[0] = '\0'; printf("\n"); return -1; }
#endif
    if (!fgets(buf, (int)size, stdin)) {
        g_input_eof = 1;
        buf[0] = '\0';
        printf("\n");
        return -1;
    }
    /* 行太长时丢弃剩余部分 */
    if (!strchr(buf, '\n')) {
        int c;
        while ((c = getchar()) != '\n' && c != EOF) {}
    }
    str_trim(buf);
    /* 输入来自文件/管道时回显，方便看清楚脚本化测试的过程 */
    if (!ui_interactive()) printf("%s\n", buf);
    return 0;
}

int ui_read_int(const char *prompt, int min, int max, int def, int *out) {
    char buf[64];
    for (;;) {
        if (ui_read_line(prompt, buf, sizeof(buf)) != 0) return -1;
        if (buf[0] == '\0') { *out = def; return 1; }
        int v;
        if (parse_int(buf, &v) == 0 && v >= min && v <= max) { *out = v; return 0; }
        ui_err("请输入 %d ~ %d 之间的整数", min, max);
    }
}

int ui_confirm(const char *prompt) {
    char buf[16];
    if (ui_read_line(prompt, buf, sizeof(buf)) != 0) return 0;
    return buf[0] == 'y' || buf[0] == 'Y';
}

void ui_pause(void) {
    char buf[8];
    if (g_input_eof) return;
    ui_color(C_DIM);
    ui_read_line("\n按回车键继续...", buf, sizeof(buf));
    ui_color(C_RESET);
}
