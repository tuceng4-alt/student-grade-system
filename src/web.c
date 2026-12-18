/*
 * web.c —— 内置网页界面的 HTTP 服务器与数据接口
 *
 * 接口一览（全部只接受来自本机的请求）：
 *   GET  /              网页界面（web_page.c 中嵌入的单页 HTML）
 *   GET  /api/data      全部数据与统计，JSON
 *   GET  /report        HTML 分析报告（与菜单导出的相同）
 *   POST /api/add       添加学生（表单编码）
 *   POST /api/update    修改学生（orig_id 指定原学号）
 *   POST /api/delete    删除学生
 *   POST /api/course    添加课程
 *   POST /api/ai         测试连接、整体分析或单人分析
 *   POST /api/quit      关闭网页界面，回到命令行菜单
 *
 * 安全措施：
 *   - 只绑定 127.0.0.1；
 *   - 检查 Host 头只能是 127.0.0.1 / localhost（防 DNS 重绑定）；
 *   - 所有 POST 必须带自定义请求头 X-SMS: 1，其他网站的页面无法伪造（防 CSRF）；
 *   - 请求头最多 16 KB，请求体最多 64 KB。
 */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
typedef SOCKET sock_t;
#define CLOSESOCK closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int sock_t;
#define INVALID_SOCKET (-1)
#define CLOSESOCK close
#endif

#include "web.h"
#include "analysis.h"
#include "ai_client.h"
#include "json.h"
#include "report.h"
#include "storage.h"
#include "util.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

extern const char *const WEB_PAGE_PARTS[]; /* web_page.c，由 tools/embed_html.py 从 web/index.html 生成 */

#define MAX_HEADER (16 * 1024)
#define MAX_BODY   (64 * 1024)
#define TMP_REPORT ".sms_web_report.html"

/* 单线程网页会话。数据变化时清除报告中的旧分析。 */
static StrBuf web_analysis;
static AiConfig web_ai;

/* ======================= 表单解析 ======================= */

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int url_decode(const char *in, size_t len, char *out, size_t size) {
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        char c = in[i];
        if (c == '+') c = ' ';
        else if (c == '%') {
            if (i + 2 >= len) return -1; /* % 后面不足两位 */
            int h = hexval(in[i + 1]), l = hexval(in[i + 2]);
            if (h < 0 || l < 0) return -1;
            c = (char)(h * 16 + l);
            i += 2;
        }
        if (o + 1 >= size) return -1; /* 太长 */
        out[o++] = c;
    }
    out[o] = '\0';
    return 0;
}

int form_get(const char *body, const char *key, char *out, size_t size) {
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t plen = amp ? (size_t)(amp - p) : strlen(p);
        const char *eq = memchr(p, '=', plen);
        if (eq && (size_t)(eq - p) == klen && strncmp(p, key, klen) == 0) {
            if (url_decode(eq + 1, plen - klen - 1, out, size) != 0) return 0;
            str_trim(out);
            return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    if (size) out[0] = '\0';
    return 0;
}

static int has_ctrl(const char *s) {
    for (; *s; s++)
        if ((unsigned char)*s < 0x20) return 1;
    return 0;
}

/* 读取一个文本字段；超长或含控制字符时报错 */
static int text_field(const char *body, const char *key, const char *label, int required, char *out,
                      size_t size, char *err, size_t errlen) {
    char buf[512];
    if (!form_get(body, key, buf, sizeof(buf))) buf[0] = '\0';
    if (required && !buf[0]) { snprintf(err, errlen, "%s不能为空", label); return -1; }
    if (strlen(buf) >= size) { snprintf(err, errlen, "%s太长了", label); return -1; }
    if (has_ctrl(buf)) { snprintf(err, errlen, "%s包含非法字符", label); return -1; }
    str_copy(out, size, buf);
    return 0;
}

static int int_field(const char *body, const char *key, const char *label, int min, int max, int *out,
                     char *err, size_t errlen) {
    char buf[32];
    if (!form_get(body, key, buf, sizeof(buf)) || !buf[0]) { *out = ATTR_NONE; return 0; }
    int v;
    if (parse_int(buf, &v) != 0 || v < min || v > max) {
        snprintf(err, errlen, "%s必须是 %d ~ %d 之间的整数", label, min, max);
        return -1;
    }
    *out = v;
    return 0;
}

int web_student_from_form(const Database *db, const char *body, Student *s, char *err, size_t errlen) {
    student_init(s);
    if (text_field(body, "id", "学号", 1, s->id, ID_LEN, err, errlen) ||
        text_field(body, "name", "姓名", 1, s->name, NAME_LEN, err, errlen) ||
        text_field(body, "gender", "性别", 0, s->gender, GENDER_LEN, err, errlen) ||
        text_field(body, "class_name", "班级", 0, s->class_name, CLASS_LEN, err, errlen))
        return -1;
    if (s->gender[0] && strcmp(s->gender, "男") != 0 && strcmp(s->gender, "女") != 0) {
        snprintf(err, errlen, "性别只能是“男”或“女”，也可以不填");
        return -1;
    }
    if (int_field(body, "absences", "缺勤次数", 0, 999, &s->absences, err, errlen) ||
        int_field(body, "studytime", "学习时长等级", 1, 4, &s->studytime, err, errlen) ||
        int_field(body, "failures", "历史挂科次数", 0, 99, &s->failures, err, errlen))
        return -1;
    for (int c = 0; c < db->course_count; c++) {
        char key[16], buf[32];
        snprintf(key, sizeof(key), "s%d", c);
        if (!form_get(body, key, buf, sizeof(buf)) || !buf[0]) continue;
        double v;
        if (parse_double(buf, &v) != 0 || v < 0 || v > db->full_mark) {
            snprintf(err, errlen, "%s 的成绩必须是 0 ~ %g 之间的数字", db->courses[c], db->full_mark);
            return -1;
        }
        s->scores[c] = v;
    }
    return 0;
}

/* ======================= HTTP 基础 ======================= */

static int send_all(sock_t s, const char *data, size_t len) {
    while (len > 0) {
        int n = (int)send(s, data, (int)(len > 65536 ? 65536 : len), 0);
        if (n <= 0) return -1;
        data += n;
        len -= (size_t)n;
    }
    return 0;
}

static void respond(sock_t s, int code, const char *type, const char *body, size_t len) {
    const char *text = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 403 ? "Forbidden"
                     : code == 404 ? "Not Found" : code == 413 ? "Payload Too Large" : "Internal Server Error";
    char head[512];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                     code, text, type, (unsigned long)len);
    if (send_all(s, head, (size_t)n) == 0 && len) send_all(s, body, len);
}

static void respond_json(sock_t s, int code, StrBuf *sb) {
    respond(s, code, "application/json; charset=utf-8", sb->data, sb->len);
}

static void respond_msg(sock_t s, int ok, const char *msg, int saved) {
    StrBuf sb;
    sb_init(&sb);
    sb_appendf(&sb, "{\"ok\":%s,\"saved\":%s,\"msg\":", ok ? "true" : "false", saved ? "true" : "false");
    json_append_string(&sb, msg);
    sb_append(&sb, "}");
    respond_json(s, ok ? 200 : 400, &sb);
    sb_free(&sb);
}

/* 从请求头中取某个字段（不区分大小写），写入 out */
static int header_value(const char *headers, const char *name, char *out, size_t size) {
    size_t nlen = strlen(name);
    const char *p = strstr(headers, "\r\n");
    while (p && p[2]) {
        p += 2;
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)name[i])) i++;
        if (i == nlen && p[i] == ':') {
            const char *v = p + i + 1;
            const char *e = strstr(v, "\r\n");
            size_t vlen = e ? (size_t)(e - v) : strlen(v);
            if (vlen >= size) vlen = size - 1;
            memcpy(out, v, vlen);
            out[vlen] = '\0';
            str_trim(out);
            return 1;
        }
        p = strstr(p, "\r\n");
    }
    out[0] = '\0';
    return 0;
}

/* ======================= 数据接口 ======================= */

static void json_number_or_null(StrBuf *sb, double v) {
    if (v < 0) sb_append(sb, "null");
    else sb_appendf(sb, "%.10g", v);
}

static void json_int_or_null(StrBuf *sb, int v) {
    if (v == ATTR_NONE) sb_append(sb, "null");
    else sb_appendf(sb, "%d", v);
}

static void build_data_json(Database *db, StrBuf *sb) {
    AnalysisContext ctx;
    if (analysis_init(&ctx, db) != 0) {
        sb_append(sb, "{}");
        return;
    }
    Summary all;
    stats_overall(db, &all);
    int risk[4];
    analysis_risk_counts(&ctx, risk);

    sb_append(sb, "{\"meta\":{\"courses\":[");
    for (int c = 0; c < db->course_count; c++) {
        if (c) sb_append(sb, ",");
        json_append_string(sb, db->courses[c]);
    }
    sb_append(sb, "],\"course_mean\":[");
    for (int c = 0; c < db->course_count; c++) {
        if (c) sb_append(sb, ",");
        sb_appendf(sb, "%.4g", ctx.course_mean[c]);
    }
    sb_appendf(sb, "],\"full_mark\":%g,\"pass_line\":%g,\"excellent_line\":%g,\"temporal\":%d,\"max_courses\":%d,",
               db->full_mark, db_pass_line(db), db_excellent_line(db), db->temporal, MAX_COURSES);
    sb_append(sb, "\"model\":");
    json_append_string(sb, web_ai.model);
    sb_append(sb, ",\"source\":");
    json_append_string(sb, db->source[0] ? db->source : "本地录入");
    sb_append(sb, ",\"path\":");
    json_append_string(sb, db->path);
    sb_appendf(sb, ",\"count\":%d,\"mean\":%.4g,\"pass_rate\":%.4g,\"excellent_rate\":%.4g,"
                   "\"risk\":[%d,%d,%d,%d]},\"students\":[",
               db->count, all.mean, all.pass_rate, all.excellent_rate, risk[0], risk[1], risk[2], risk[3]);

    for (int i = 0; i < db->count; i++) {
        const Student *s = &db->items[i];
        Profile p;
        analysis_profile(&ctx, i, &p);
        if (i) sb_append(sb, ",");
        sb_append(sb, "{\"id\":");
        json_append_string(sb, s->id);
        sb_append(sb, ",\"name\":");
        json_append_string(sb, s->name);
        sb_append(sb, ",\"gender\":");
        json_append_string(sb, s->gender);
        sb_append(sb, ",\"class_name\":");
        json_append_string(sb, s->class_name);
        sb_append(sb, ",\"absences\":");
        json_int_or_null(sb, s->absences);
        sb_append(sb, ",\"studytime\":");
        json_int_or_null(sb, s->studytime);
        sb_append(sb, ",\"failures\":");
        json_int_or_null(sb, s->failures);
        sb_append(sb, ",\"scores\":[");
        for (int c = 0; c < db->course_count; c++) {
            if (c) sb_append(sb, ",");
            json_number_or_null(sb, s->scores[c]);
        }
        sb_append(sb, "],\"avg\":");
        json_number_or_null(sb, p.avg >= 0 ? (double)(long)(p.avg * 100 + 0.5) / 100 : -1);
        sb_append(sb, ",\"total\":");
        json_number_or_null(sb, p.valid_count ? student_total(db, s) : -1);
        sb_appendf(sb, ",\"rank\":%d,\"beat\":%.0f,\"level\":%d,\"level_name\":", p.rank, p.beat_pct, p.level);
        json_append_string(sb, risk_level_name(p.level));
        sb_append(sb, ",\"reasons\":[");
        for (int r = 0; r < p.reason_count; r++) {
            if (r) sb_append(sb, ",");
            json_append_string(sb, p.reasons[r]);
        }
        sb_append(sb, "]}");
    }
    sb_append(sb, "]}");
    analysis_free(&ctx);
}

/* 每次修改后自动保存；还没有文件路径时保存到 data/students.csv */
static int autosave(Database *db, char *err, size_t errlen) {
    const char *path = db->path[0] ? db->path : "data/students.csv";
    char p[PATH_LEN];
    str_copy(p, sizeof(p), path);
    return storage_save_csv(db, p, err, errlen);
}

static void after_change(sock_t s, Database *db, const char *msg) {
    sb_clear(&web_analysis);
    char err[256], full[1024];
    if (autosave(db, err, sizeof(err)) == 0) {
        snprintf(full, sizeof(full), "%s，已自动保存到 %s", msg, db->path);
        respond_msg(s, 1, full, 1);
    } else {
        snprintf(full, sizeof(full), "%s，但自动保存失败：%s", msg, err);
        respond_msg(s, 1, full, 0);
    }
}

static void api_add(sock_t s, Database *db, const char *body) {
    Student st;
    char err[256];
    if (web_student_from_form(db, body, &st, err, sizeof(err)) != 0) { respond_msg(s, 0, err, 0); return; }
    if (db_find_by_id(db, st.id) >= 0) {
        snprintf(err, sizeof(err), "学号 %s 已经存在", st.id);
        respond_msg(s, 0, err, 0);
        return;
    }
    if (db_add(db, &st) != DB_OK) { respond_msg(s, 0, "添加失败（内存不足？）", 0); return; }
    char msg[160];
    snprintf(msg, sizeof(msg), "已添加 %s %s", st.id, st.name);
    after_change(s, db, msg);
}

static void api_update(sock_t s, Database *db, const char *body) {
    char orig[ID_LEN + 8], err[256];
    form_get(body, "orig_id", orig, sizeof(orig));
    int i = db_find_by_id(db, orig);
    if (i < 0) { respond_msg(s, 0, "要修改的学生不存在（可能已被删除），请刷新页面", 0); return; }
    Student st;
    if (web_student_from_form(db, body, &st, err, sizeof(err)) != 0) { respond_msg(s, 0, err, 0); return; }
    int j = db_find_by_id(db, st.id);
    if (j >= 0 && j != i) {
        snprintf(err, sizeof(err), "学号 %s 已被其他学生使用", st.id);
        respond_msg(s, 0, err, 0);
        return;
    }
    db->items[i] = st;
    db->dirty = 1;
    char msg[160];
    snprintf(msg, sizeof(msg), "已保存 %s %s 的修改", st.id, st.name);
    after_change(s, db, msg);
}

static void api_delete(sock_t s, Database *db, const char *body) {
    char id[ID_LEN + 8];
    form_get(body, "id", id, sizeof(id));
    int i = db_find_by_id(db, id);
    if (i < 0) { respond_msg(s, 0, "该学生不存在，请刷新页面", 0); return; }
    char msg[160];
    snprintf(msg, sizeof(msg), "已删除 %s %s", db->items[i].id, db->items[i].name);
    db_remove_at(db, i);
    after_change(s, db, msg);
}

static void api_course(sock_t s, Database *db, const char *body) {
    char name[COURSE_NAME_LEN], err[256];
    if (text_field(body, "name", "课程名", 1, name, sizeof(name), err, sizeof(err)) != 0) {
        respond_msg(s, 0, err, 0);
        return;
    }
    int r = db_add_course(db, name);
    if (r == DB_ERR_DUP) { respond_msg(s, 0, "课程名重复", 0); return; }
    if (r == DB_ERR_FULL) { respond_msg(s, 0, "课程数已达上限", 0); return; }
    if (r != DB_OK) { respond_msg(s, 0, "添加课程失败", 0); return; }
    char msg[160];
    snprintf(msg, sizeof(msg), "已添加课程 %s", name);
    after_change(s, db, msg);
}

static void api_ai(sock_t s, Database *db, const char *body) {
    char action[16], id[ID_LEN], err[512];
    int index = -1;
    if (!form_get(body, "action", action, sizeof(action))) {
        respond_msg(s, 0, "缺少分析类型", 0);
        return;
    }
    int test = !strcmp(action, "test");
    if (!strcmp(action, "student")) {
        if (!form_get(body, "id", id, sizeof(id)) || (index = db_find_by_id(db, id)) < 0) {
            respond_msg(s, 0, "找不到这名学生，请刷新页面", 0);
            return;
        }
    } else if (!test && strcmp(action, "class")) {
        respond_msg(s, 0, "不支持的分析类型", 0);
        return;
    }
    if (!test && !db->count) {
        respond_msg(s, 0, "请先录入学生数据", 0);
        return;
    }
    StrBuf prompt, answer;
    sb_init(&prompt);
    sb_init(&answer);
    if (test) {
        sb_append(&prompt, "请只回复“连接成功”四个字。");
    } else {
        AnalysisContext ctx;
        if (analysis_init(&ctx, db) != 0) {
            respond_msg(s, 0, "生成成绩摘要失败", 0);
            goto done;
        }
        if (index >= 0) ai_build_student_prompt(&ctx, index, 1, &prompt);
        else ai_build_class_prompt(&ctx, &prompt);
        analysis_free(&ctx);
    }
    if (ai_chat(&web_ai, AI_SYSTEM_PROMPT, prompt.data, &answer, err, sizeof(err)) != 0) {
        char *detail = strstr(err, "。服务器说明");
        if (detail) *detail = '\0';
        respond_msg(s, 0, err, 0);
    } else {
        if (!test && index < 0) {
            sb_clear(&web_analysis);
            sb_append(&web_analysis, answer.data);
        }
        respond_msg(s, 1, test ? "连接成功" : answer.data, 0);
    }
done:
    sb_free(&prompt);
    sb_free(&answer);
}

static void serve_report(sock_t s, Database *db) {
    AnalysisContext ctx;
    char err[256];
    if (analysis_init(&ctx, db) != 0 || report_export_html(&ctx, TMP_REPORT, web_analysis.data, err, sizeof(err)) != 0) {
        respond(s, 500, "text/plain; charset=utf-8", "报告生成失败", strlen("报告生成失败"));
        analysis_free(&ctx);
        return;
    }
    analysis_free(&ctx);
    FILE *f = u8_fopen(TMP_REPORT, "rb");
    StrBuf sb;
    sb_init(&sb);
    if (f) {
        char buf[8192];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) sb_append_n(&sb, buf, n);
        fclose(f);
    }
    u8_remove(TMP_REPORT);
    respond(s, 200, "text/html; charset=utf-8", sb.data, sb.len);
    sb_free(&sb);
}

/* ======================= 请求分发 ======================= */

/* 返回 1 表示收到退出请求 */
static int handle_client(sock_t c, Database *db, int port) {
    char *buf = (char *)malloc(MAX_HEADER + MAX_BODY + 1);
    if (!buf) return 0;
    size_t got = 0;
    char *hdr_end = NULL;
    while (got < MAX_HEADER) {
        int n = (int)recv(c, buf + got, (int)(MAX_HEADER - got), 0);
        if (n <= 0) break;
        got += (size_t)n;
        buf[got] = '\0';
        if ((hdr_end = strstr(buf, "\r\n\r\n")) != NULL) break;
    }
    if (!hdr_end) { free(buf); return 0; }
    *hdr_end = '\0';
    char *body = hdr_end + 4;
    size_t have = got - (size_t)(body - buf);

    char method[8] = "", path[256] = "";
    if (sscanf(buf, "%7s %255s", method, path) != 2) {
        respond(c, 400, "text/plain", "bad request", 11);
        free(buf);
        return 0;
    }
    char *q = strchr(path, '?');
    if (q) *q = '\0';

    /* 只接受本机访问的 Host，防止 DNS 重绑定 */
    char host[128];
    header_value(buf, "Host", host, sizeof(host));
    char local_ip[32], local_name[32];
    snprintf(local_ip, sizeof(local_ip), "127.0.0.1:%d", port);
    snprintf(local_name, sizeof(local_name), "localhost:%d", port);
    if (strcmp(host, local_ip) && strcmp(host, local_name)) {
        respond(c, 403, "text/plain", "forbidden", 9);
        free(buf);
        return 0;
    }

    int quit = 0;
    if (strcmp(method, "GET") == 0) {
        if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
            StrBuf page;
            sb_init(&page);
            for (int k = 0; WEB_PAGE_PARTS[k]; k++) sb_append(&page, WEB_PAGE_PARTS[k]);
            respond(c, 200, "text/html; charset=utf-8", page.data, page.len);
            sb_free(&page);
        } else if (strcmp(path, "/api/data") == 0) {
            StrBuf sb;
            sb_init(&sb);
            build_data_json(db, &sb);
            respond_json(c, 200, &sb);
            sb_free(&sb);
        } else if (strcmp(path, "/report") == 0) {
            serve_report(c, db);
        } else {
            respond(c, 404, "text/plain; charset=utf-8", "not found", 9);
        }
    } else if (strcmp(method, "POST") == 0) {
        char token[8], clen_s[24];
        header_value(buf, "X-SMS", token, sizeof(token));
        header_value(buf, "Content-Length", clen_s, sizeof(clen_s));
        int clen = 0;
        if (strcmp(token, "1") != 0) {
            respond(c, 403, "text/plain", "forbidden", 9);
        } else if (parse_int(clen_s, &clen) != 0 || clen < 0 || clen > MAX_BODY) {
            respond(c, 413, "text/plain", "too large", 9);
        } else {
            /* 读完请求体 */
            while (have < (size_t)clen) {
                int n = (int)recv(c, body + have, (int)((size_t)clen - have), 0);
                if (n <= 0) break;
                have += (size_t)n;
            }
            body[have < (size_t)clen ? have : (size_t)clen] = '\0';
            if (strcmp(path, "/api/add") == 0) api_add(c, db, body);
            else if (strcmp(path, "/api/update") == 0) api_update(c, db, body);
            else if (strcmp(path, "/api/delete") == 0) api_delete(c, db, body);
            else if (strcmp(path, "/api/course") == 0) api_course(c, db, body);
            else if (strcmp(path, "/api/ai") == 0) api_ai(c, db, body);
            else if (strcmp(path, "/api/quit") == 0) {
                respond_msg(c, 1, "网页界面已关闭，可以回到命令行窗口继续使用", 0);
                quit = 1;
            } else respond(c, 404, "text/plain", "not found", 9);
        }
    } else {
        respond(c, 400, "text/plain", "bad method", 10);
    }
    free(buf);
    return quit;
}

/* ======================= 启动与主循环 ======================= */

static void open_url(const char *url) {
    char cmd[256];
#if defined(_WIN32)
    snprintf(cmd, sizeof(cmd), "start \"\" \"%s\"", url);
#elif defined(__APPLE__)
    snprintf(cmd, sizeof(cmd), "open \"%s\" >/dev/null 2>&1", url);
#else
    snprintf(cmd, sizeof(cmd), "xdg-open \"%s\" >/dev/null 2>&1 &", url);
#endif
    if (system(cmd) != 0) { /* 打不开也没关系，用户可以手动打开 */ }
}

int web_run(Database *db, int port, int open_browser) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        printf("网络初始化失败\n");
        return -1;
    }
#else
    signal(SIGPIPE, SIG_IGN); /* 浏览器提前断开时不让程序退出 */
#endif
    sock_t srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv == INVALID_SOCKET) {
        printf("无法创建网络套接字\n");
        return -1;
    }
    int yes = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* 只监听本机 */
    int bound = 0;
    for (int k = 0; k < 10 && !bound; k++) {  /* 端口被占用时自动尝试后面 9 个 */
        addr.sin_port = htons((unsigned short)(port + k));
        if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) == 0) { bound = 1; port += k; }
    }
    if (!bound || listen(srv, 16) != 0) {
        printf("端口 %d~%d 都被占用，无法启动网页界面\n", port, port + 9);
        CLOSESOCK(srv);
        return -1;
    }
    char url[64];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/", port);
    printf("\n网页界面已启动：%s\n", url);
    printf("请用浏览器打开上面的地址。在网页上点击“退出网页界面”即可回到命令行菜单。\n");
    printf("（每次修改都会自动保存；只有本机能访问。）\n");
    fflush(stdout);
    AppConfig config;
    config_load(&config, CONFIG_FILE);
    web_ai = config.ai;
    sb_init(&web_analysis);
    if (open_browser) open_url(url);

    for (;;) {
        sock_t c = accept(srv, NULL, NULL);
        if (c == INVALID_SOCKET) continue;
        /* 5 秒内没有发完请求就断开，避免一个卡住的连接拖住整个界面 */
#ifdef _WIN32
        DWORD tmo = 5000;
#else
        struct timeval tmo = {5, 0};
#endif
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tmo, sizeof(tmo));
        int quit = handle_client(c, db, port);
        CLOSESOCK(c);
        if (quit) break;
    }
    sb_free(&web_analysis);
    CLOSESOCK(srv);
#ifdef _WIN32
    WSACleanup();
#endif
    printf("网页界面已关闭。\n");
    return 0;
}
