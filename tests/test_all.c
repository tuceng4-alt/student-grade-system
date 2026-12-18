/*
 * test_all.c —— 单元测试（不依赖测试框架，make test 运行）
 */
#include "ai_client.h"
#include "analysis.h"
#include "config.h"
#include "json.h"
#include "stats.h"
#include "storage.h"
#include "student.h"
#include "util.h"
#include "web.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) g_pass++;                                                      \
        else { g_fail++; printf("  失败 %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 1e-6)

static void test_utf8(void) {
    printf("[utf8] 显示宽度与截断\n");
    CHECK(utf8_width("abc") == 3);
    CHECK(utf8_width("中文") == 4);
    CHECK(utf8_width("C语言") == 5);
    CHECK(utf8_width("") == 0);
    char buf[32];
    utf8_truncate("高等数学", 5, buf, sizeof(buf));
    CHECK(strcmp(buf, "高等") == 0); /* 5 列只能放下两个汉字 */
    str_copy(buf, 5, "中文");        /* 6 字节放进 5 字节缓冲：不能截断半个汉字 */
    CHECK(strcmp(buf, "中") == 0);
    char t[] = "  hi \r\n";
    CHECK(strcmp(str_trim(t), "hi") == 0);
}

static void test_parse(void) {
    printf("[parse] 严格数值解析\n");
    int i;
    double d;
    CHECK(parse_int("12", &i) == 0 && i == 12);
    CHECK(parse_int(" 7 ", &i) == 0 && i == 7);
    CHECK(parse_int("12a", &i) != 0);
    CHECK(parse_int("", &i) != 0);
    CHECK(parse_double("88.5", &d) == 0 && NEAR(d, 88.5));
    CHECK(parse_double("abc", &d) != 0);
    CHECK(parse_double("nan", &d) != 0);
    char b[32];
    format_score(90, b, sizeof(b));    CHECK(strcmp(b, "90") == 0);
    format_score(88.5, b, sizeof(b));  CHECK(strcmp(b, "88.5") == 0);
    format_score(88.25, b, sizeof(b)); CHECK(strcmp(b, "88.25") == 0);
    format_score(-1, b, sizeof(b));    CHECK(strcmp(b, "") == 0);
}

static void test_csv(void) {
    printf("[csv] 记录解析\n");
    static char f[CSV_MAX_FIELDS][CSV_FIELD_LEN];
    const char *text = "a,\"b,c\",\"d\"\"e\",\r\n\"多\n行\",2\nlast";
    const char *p = text;
    int n = csv_parse_record(&p, ',', f, CSV_MAX_FIELDS);
    CHECK(n == 4);
    CHECK(strcmp(f[0], "a") == 0);
    CHECK(strcmp(f[1], "b,c") == 0);
    CHECK(strcmp(f[2], "d\"e") == 0);
    CHECK(strcmp(f[3], "") == 0);
    n = csv_parse_record(&p, ',', f, CSV_MAX_FIELDS);
    CHECK(n == 2 && strcmp(f[0], "多\n行") == 0 && strcmp(f[1], "2") == 0);
    n = csv_parse_record(&p, ',', f, CSV_MAX_FIELDS);
    CHECK(n == 1 && strcmp(f[0], "last") == 0);
    CHECK(csv_parse_record(&p, ',', f, CSV_MAX_FIELDS) == -1);
    p = "\"GP\";\"F\";18;\"5\"";
    n = csv_parse_record(&p, ';', f, CSV_MAX_FIELDS);
    CHECK(n == 4 && strcmp(f[0], "GP") == 0 && strcmp(f[3], "5") == 0);
}

static void test_json(void) {
    printf("[json] 转义与路径解析\n");
    StrBuf sb;
    sb_init(&sb);
    json_append_string(&sb, "引号\"反斜杠\\换行\n制表\t\x01");
    CHECK(strcmp(sb.data, "\"引号\\\"反斜杠\\\\换行\\n制表\\t\\u0001\"") == 0);

    const char *resp =
        "{\"id\":\"x\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\","
        "\"reasoning_content\":\"思考\",\"content\":\"\\u4e2d\\u6587 OK \\ud83d\\ude00\\n\\\"q\\\"\"},"
        "\"extra\":[1,2,{\"a\":[true,false,null]}]}],\"usage\":{\"total_tokens\":12}}";
    CHECK(json_get_string(resp, "choices.0.message.content", &sb) == 0);
    CHECK(strcmp(sb.data, "中文 OK \xF0\x9F\x98\x80\n\"q\"") == 0);
    CHECK(json_get_string(resp, "choices.0.message.reasoning_content", &sb) == 0 && strcmp(sb.data, "思考") == 0);
    CHECK(json_get_string(resp, "choices.1.message.content", &sb) == -1);
    CHECK(json_get_string(resp, "usage.total_tokens", &sb) == 1); /* 存在但不是字符串 */
    CHECK(json_get_string(resp, "nope", &sb) == -1);
    const char *err = "{\"error\":{\"message\":\"Authentication Fails\",\"type\":\"auth\"}}";
    CHECK(json_get_string(err, "error.message", &sb) == 0 && strcmp(sb.data, "Authentication Fails") == 0);
    CHECK(json_get_string("{\"a\":null}", "a", &sb) == 1);
    CHECK(json_get_string("{\"a\":\"x", "a", &sb) == -1); /* 截断的 JSON */
    sb_free(&sb);
}

static void test_stats(void) {
    printf("[stats] 描述统计、相关、回归\n");
    double v[] = {60, 70, 80, 90, 100};
    Summary s;
    stats_summary(v, 5, 60, 90, &s);
    CHECK(s.n == 5 && NEAR(s.mean, 80) && NEAR(s.median, 80));
    CHECK(NEAR(s.std, sqrt(200.0)));
    CHECK(NEAR(s.pass_rate, 1.0) && NEAR(s.excellent_rate, 0.4));
    double w[] = {1, 4, 2, 3};
    stats_summary(w, 4, 60, 90, &s);
    CHECK(NEAR(s.median, 2.5));
    double x[] = {1, 2, 3, 4}, y[] = {3, 5, 7, 9}, z[] = {9, 7, 5, 3}, c[] = {5, 5, 5, 5};
    int ok;
    CHECK(NEAR(stats_pearson(x, y, 4, &ok), 1.0) && ok);
    CHECK(NEAR(stats_pearson(x, z, 4, &ok), -1.0) && ok);
    stats_pearson(x, c, 4, &ok);
    CHECK(!ok);
    double a, b;
    CHECK(stats_linreg(x, y, 4, &a, &b) == 0 && NEAR(a, 1) && NEAR(b, 2));
    int bk[BUCKETS];
    double sc[] = {59.9, 60, 69.9, 70, 85, 90, 100};
    stats_distribution(sc, 7, 60, 90, bk);
    CHECK(bk[0] == 1 && bk[1] == 2 && bk[2] == 1 && bk[3] == 1 && bk[4] == 2);
}

static Student mk(const char *id, const char *name, double s0, double s1) {
    Student s;
    student_init(&s);
    str_copy(s.id, ID_LEN, id);
    str_copy(s.name, NAME_LEN, name);
    s.scores[0] = s0;
    s.scores[1] = s1;
    return s;
}

static void test_db(void) {
    printf("[db] 增删改查、排序、排名\n");
    Database db;
    db_init(&db);
    db_add_course(&db, "数学");
    db_add_course(&db, "英语");
    CHECK(db_add_course(&db, "数学") == DB_ERR_DUP);
    Student a = mk("001", "张三", 90, 90), b = mk("002", "李四", 80, 80), c = mk("003", "张小明", 70, 90),
            d = mk("004", "王五", 70, 70), e = mk("005", "缺考", SCORE_NONE, SCORE_NONE);
    CHECK(db_add(&db, &a) == DB_OK && db_add(&db, &b) == DB_OK && db_add(&db, &c) == DB_OK);
    CHECK(db_add(&db, &d) == DB_OK && db_add(&db, &e) == DB_OK);
    CHECK(db_add(&db, &a) == DB_ERR_DUP);
    CHECK(db.count == 5 && db_find_by_id(&db, "003") == 2);
    int out[8];
    CHECK(db_search(&db, "张", out, 8) == 2);
    int rank[8];
    db_compute_ranks(&db, rank);
    CHECK(rank[0] == 1 && rank[1] == 2 && rank[2] == 2 && rank[3] == 4 && rank[4] == 0); /* 并列与无成绩 */
    db_sorted_indices(&db, SORT_AVERAGE, 0, 0, out);                                 /* 升序 */
    CHECK(out[0] == 3 && out[4] == 4);                                                /* 缺失始终最后 */
    db_sorted_indices(&db, SORT_COURSE, 1, 1, out);
    CHECK(out[0] == 0 || out[0] == 2);
    CHECK(NEAR(student_average(&db, &db.items[2]), 80));
    CHECK(student_average(&db, &db.items[4]) < 0);
    db_remove_course(&db, 0);
    CHECK(db.course_count == 1 && NEAR(db.items[2].scores[0], 90));
    CHECK(db_remove_at(&db, 0) == DB_OK && db.count == 4 && db_find_by_id(&db, "001") < 0);
    db_free(&db);
}

static void test_roundtrip(void) {
    printf("[storage] 保存与读取往返\n");
    Database db, back;
    db_init(&db);
    db_init(&back);
    db_add_course(&db, "高等数学");
    db_add_course(&db, "C语言,程序设计"); /* 含逗号，必须加引号 */
    Student s = mk("2024001", "名字\"带引号\"", 88.5, SCORE_NONE);
    str_copy(s.gender, GENDER_LEN, "女");
    str_copy(s.class_name, CLASS_LEN, "计科1班");
    s.absences = 3;
    s.studytime = 2;
    db_add(&db, &s);
    Student t = mk("2024002", "李四", 59, 100);
    db_add(&db, &t);
    str_copy(db.source, SOURCE_LEN, "测试, 来源");
    db.pass_ratio = 0.5;
    char err[256];
    const char *path = "test_roundtrip.csv";
    CHECK(storage_save_csv(&db, path, err, sizeof(err)) == 0);
    LoadReport rep;
    CHECK(storage_load_csv(&back, path, &rep) == 0);
    CHECK(rep.loaded == 2 && rep.skipped == 0 && rep.bad_values == 0);
    CHECK(back.course_count == 2 && strcmp(back.courses[1], "C语言,程序设计") == 0);
    CHECK(strcmp(back.items[0].name, "名字\"带引号\"") == 0);
    CHECK(NEAR(back.items[0].scores[0], 88.5) && back.items[0].scores[1] < 0);
    CHECK(back.items[0].absences == 3 && back.items[0].studytime == 2 && back.items[0].failures == ATTR_NONE);
    CHECK(strcmp(back.source, "测试, 来源") == 0 && NEAR(back.pass_ratio, 0.5));
    CHECK(back.dirty == 0);
    /* 再保存一次，应生成 .bak 备份 */
    CHECK(storage_save_csv(&back, path, err, sizeof(err)) == 0);
    CHECK(file_exists("test_roundtrip.csv.bak"));
    u8_remove(path);
    u8_remove("test_roundtrip.csv.bak");
    CHECK(storage_load_csv(&back, "不存在的文件.csv", &rep) != 0);
    db_free(&db);
    db_free(&back);
}

static void test_uci(void) {
    printf("[uci] UCI 格式导入（tests/uci_format_sample.csv）\n");
    Database db;
    db_init(&db);
    LoadReport rep;
    int r = storage_import_uci(&db, "tests/uci_format_sample.csv", &rep);
    CHECK(r == 0);
    CHECK(rep.loaded == 30 && rep.skipped == 0 && rep.bad_values == 0);
    CHECK(db.temporal == 1 && NEAR(db.full_mark, 20) && NEAR(db_pass_line(&db), 10));
    CHECK(db.course_count == 3);
    /* 第 1 行："GP";"F";…;0;"12";"14";13 */
    CHECK(strcmp(db.items[0].id, "GP001") == 0 && strcmp(db.items[0].gender, "女") == 0);
    CHECK(NEAR(db.items[0].scores[0], 12) && NEAR(db.items[0].scores[1], 14) && NEAR(db.items[0].scores[2], 13));
    CHECK(db.items[0].studytime == 1 && db.items[0].absences == 0);
    CHECK(strcmp(db.items[22].id, "MS001") == 0);
    CHECK(storage_import_uci(&db, "tests/test_all.c", &rep) != 0); /* 不是 UCI 文件 */
    db_free(&db);
}

static void test_analysis(void) {
    printf("[analysis] 风险评分、趋势、回测\n");
    Database db;
    db_init(&db);
    db.temporal = 1;
    db.full_mark = 20;
    db.pass_ratio = 0.5;
    db_add_course(&db, "G1");
    db_add_course(&db, "G2");
    db_add_course(&db, "G3");
    /* 首次不及格且末次不及格 ×2；首次不及格但末次及格 ×1；首次及格末次不及格 ×1；都及格 ×2 */
    double g[6][3] = {{6, 7, 5}, {8, 6, 0}, {9, 11, 12}, {14, 10, 8}, {15, 15, 16}, {12, 13, 13}};
    for (int i = 0; i < 6; i++) {
        Student s;
        student_init(&s);
        snprintf(s.id, ID_LEN, "S%d", i);
        str_copy(s.name, NAME_LEN, "x");
        for (int c = 0; c < 3; c++) s.scores[c] = g[i][c];
        s.failures = i == 1 ? 2 : 0;
        db_add(&db, &s);
    }
    AnalysisContext ctx;
    CHECK(analysis_init(&ctx, &db) == 0);
    Profile p;
    analysis_profile(&ctx, 1, &p); /* 8,6,0：均分不及格、三次不及格、下降、末次 0、挂科史 */
    CHECK(p.has_trend && p.trend_pct < -5 && p.last_zero && p.fail_count == 3);
    CHECK(p.level == RISK_HIGH && p.risk_score == 3 + 3 + 2 + 1 + 1);
    analysis_profile(&ctx, 4, &p);
    CHECK(p.level == RISK_NONE && p.rank == 1);
    analysis_profile(&ctx, 3, &p); /* 14,10,8：下降 + 一次不及格 */
    CHECK(p.has_trend && p.trend_pct < -5 && p.fail_count == 1 && p.level == RISK_MEDIUM);
    Backtest bt;
    analysis_backtest(&ctx, &bt);
    CHECK(bt.ok && bt.tp == 2 && bt.fp == 1 && bt.fn == 1 && bt.tn == 2);
    CHECK(NEAR(bt.precision, 2.0 / 3) && NEAR(bt.recall, 2.0 / 3));
    int list[8];
    int n = analysis_risk_list(&ctx, list, 8);
    CHECK(n >= 2 && list[0] == 1); /* 风险最高的排第一 */
    StrBuf sb;
    sb_init(&sb);
    analysis_student_text(&ctx, 1, 0, &sb);
    CHECK(strstr(sb.data, "S1") == NULL && strstr(sb.data, "已匿名") != NULL); /* 匿名模式不含学号 */
    sb_clear(&sb);
    analysis_class_text(&ctx, &sb);
    CHECK(strstr(sb.data, "早期预警回测") != NULL);
    sb_free(&sb);
    analysis_free(&ctx);
    db_free(&db);
}

static void test_ai_config(void) {
    printf("[ai/config] URL 校验与配置读写\n");
    CHECK(ai_url_is_safe("https://api.deepseek.com/chat/completions"));
    CHECK(ai_url_is_safe("http://127.0.0.1:8080/v1/chat/completions"));
    CHECK(!ai_url_is_safe("ftp://x.com"));
    CHECK(!ai_url_is_safe("https://x.com/a\" && rm -rf ~"));
    CHECK(!ai_url_is_safe("https://x.com/$(whoami)"));
    CHECK(!ai_url_is_safe("https://x.com/%PATH%"));
    CHECK(!ai_url_is_safe("https://x.com/a b"));
    AppConfig c, d;
    config_defaults(&c);
    str_copy(c.ai.model, sizeof(c.ai.model), "test-model");
    c.ai.timeout = 33;
    c.ai.anonymize = 0;
    c.ascii = 1;
    CHECK(config_save(&c, "test_sms.conf") == 0);
    CHECK(config_load(&d, "test_sms.conf") == 0);
    CHECK(strcmp(d.ai.model, "test-model") == 0 && d.ai.timeout == 33 && d.ai.anonymize == 0 && d.ascii == 1);
    CHECK(d.ai.temperature < 0 && d.ai.max_tokens == 0);
    u8_remove("test_sms.conf");
    CHECK(config_load(&d, "no_such.conf") == 1);
}

static void test_web(void) {
    printf("[web] 表单解析与录入校验\n");
    char out[64];
    CHECK(url_decode("a%E4%B8%ADb+c", 13, out, sizeof(out)) == 0 && strcmp(out, "a中b c") == 0);
    CHECK(url_decode("bad%2", 5, out, sizeof(out)) != 0);
    CHECK(url_decode("%zz", 3, out, sizeof(out)) != 0);
    CHECK(form_get("id=2024001&name=%E5%BC%A0%E4%B8%89&s0=88", "name", out, sizeof(out)) == 1 && strcmp(out, "张三") == 0);
    CHECK(form_get("id=1&idx=2", "idx", out, sizeof(out)) == 1 && strcmp(out, "2") == 0);
    CHECK(form_get("id=1", "name", out, sizeof(out)) == 0 && out[0] == '\0');
    Database db;
    db_init(&db);
    db_add_course(&db, "数学");
    db_add_course(&db, "英语");
    Student s;
    char err[256];
    CHECK(web_student_from_form(&db, "id=9&name=a&gender=%E5%A5%B3&studytime=2&s0=88.5&s1=", &s, err, sizeof(err)) == 0);
    CHECK(strcmp(s.gender, "女") == 0 && s.studytime == 2 && NEAR(s.scores[0], 88.5) && s.scores[1] < 0);
    CHECK(web_student_from_form(&db, "id=&name=a", &s, err, sizeof(err)) != 0);           /* 学号必填 */
    CHECK(web_student_from_form(&db, "id=1&name=a&s1=101", &s, err, sizeof(err)) != 0);  /* 超出满分 */
    CHECK(web_student_from_form(&db, "id=1&name=a&studytime=5", &s, err, sizeof(err)) != 0);
    CHECK(web_student_from_form(&db, "id=1&name=a&gender=x", &s, err, sizeof(err)) != 0);
    CHECK(web_student_from_form(&db, "id=1&name=a%0Ab", &s, err, sizeof(err)) != 0);     /* 控制字符 */
    db_free(&db);
}

int main(void) {
    test_utf8();
    test_parse();
    test_csv();
    test_json();
    test_stats();
    test_db();
    test_roundtrip();
    test_uci();
    test_analysis();
    test_ai_config();
    test_web();
    printf("\n通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
