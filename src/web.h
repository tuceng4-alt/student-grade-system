/*
 * web.h —— 内置网页界面：用 C 实现的小型 HTTP 服务器
 *
 * 运行后在浏览器打开 http://127.0.0.1:端口/ 即可录入、修改、删除、搜索学生。
 * 数据仍保存在内存中的 Database 里，每次修改后自动写回 CSV 文件。
 * 只监听本机地址 127.0.0.1，局域网中的其他电脑无法访问。
 */
#ifndef SMS_WEB_H
#define SMS_WEB_H

#include "student.h"

#include <stddef.h>

#define WEB_DEFAULT_PORT 8080

/* 启动服务器并阻塞，直到网页上点击“退出网页界面”。成功返回 0。
 * open_browser = 1 时尝试自动打开浏览器。 */
int web_run(Database *db, int port, int open_browser);

/* ---- 以下为内部工具，公开出来便于单元测试 ---- */

/* URL 解码：%E4%B8%AD -> 中，+ -> 空格；返回 0 成功 */
int url_decode(const char *in, size_t len, char *out, size_t size);
/* 从 a=1&b=2 形式的表单中取出 key 的值（已解码）；找到返回 1 */
int form_get(const char *body, const char *key, char *out, size_t size);
/* 用表单内容填充学生；失败返回 -1 并写入原因 */
int web_student_from_form(const Database *db, const char *body, Student *s, char *err, size_t errlen);

#endif
