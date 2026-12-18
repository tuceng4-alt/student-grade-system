/*
 * ui.h —— 控制台界面工具：颜色、标题、菜单、对齐表格、文本条形图、输入
 *
 * 设计原则：
 *   - 所有对齐按“显示宽度”计算，中文占 2 列，表格不会错位；
 *   - 输出不是终端（例如重定向到文件）时自动关闭颜色；
 *   - Windows 下自动切换控制台为 UTF-8 并开启 ANSI 颜色支持。
 */
#ifndef SMS_UI_H
#define SMS_UI_H

#include <stddef.h>

/* 颜色代码 */
#define C_RESET  "0"
#define C_BOLD   "1"
#define C_DIM    "2"
#define C_RED    "31"
#define C_GREEN  "32"
#define C_YELLOW "33"
#define C_BLUE   "34"
#define C_CYAN   "36"

typedef enum { ALIGN_LEFT, ALIGN_RIGHT, ALIGN_CENTER } Align;

void ui_init(int color, int ascii);
void ui_set_color(int on);
void ui_set_ascii(int on);
int  ui_color_enabled(void);
int  ui_ascii_enabled(void);
int  ui_interactive(void);    /* 标准输入是否为终端 */

void ui_color(const char *code);   /* 输出颜色控制序列（关闭颜色时什么也不做） */
void ui_clear(void);

void ui_title(const char *title, const char *subtitle);
void ui_section(const char *title);
void ui_hr(int width);
void ui_menu_item(const char *key, const char *text, const char *hint);

void ui_ok(const char *fmt, ...);
void ui_err(const char *fmt, ...);
void ui_warn(const char *fmt, ...);
void ui_info(const char *fmt, ...);

/* 按显示宽度输出一个单元格（过长自动截断） */
void ui_cell(const char *text, int width, Align align);
/* 输出分数单元格：低于及格线红色、达到优秀线绿色、缺失显示“--” */
void ui_score_cell(double score, double pass_line, double excellent_line, int width);
/* 文本条形图：value/max 的比例画成 width 格 */
void ui_bar(double value, double max, int width, const char *color);

/* 输入：返回 0 成功，-1 表示输入结束（EOF） */
int ui_read_line(const char *prompt, char *buf, size_t size);
/* 读取范围内整数；直接回车返回 1（使用默认值 def），EOF 返回 -1 */
int ui_read_int(const char *prompt, int min, int max, int def, int *out);
int ui_confirm(const char *prompt);   /* y/n，默认 n */
void ui_pause(void);

/* 读到 EOF 后置 1，主循环据此安全退出 */
extern int g_input_eof;

#endif
