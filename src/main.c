/*
 * main.c —— 程序入口与菜单（界面层）
 *
 * 分层：main.c / ui.c（界面） -> analysis / stats / ai_client / report（业务）
 *       -> student / storage / config（数据）
 */
#include "ai_client.h"
#include "analysis.h"
#include "config.h"
#include "report.h"
#include "stats.h"
#include "storage.h"
#include "student.h"
#include "ui.h"
#include "util.h"
#include "web.h"

#include <stdlib.h>
#include <string.h>

#define APP_NAME    "学生成绩管理系统"
#define APP_VERSION "1.0"
#define PAGE_SIZE   15

static Database  g_db;
static AppConfig g_cfg;
static StrBuf    g_last_ai;   /* 最近一次“整体分析”的 AI 结果，导出报告时附带 */

/* ======================= 通用小工具 ======================= */

static int eof(void) { return g_input_eof; }

static void show_header(const char *page) {
    char sub[PATH_LEN + 128];
    ui_clear();
    if (g_db.course_count || g_db.count)
        snprintf(sub, sizeof(sub), "%s · %d 名学生 · %d %s%s", g_db.path[0] ? g_db.path : "（未保存的新数据）",
                 g_db.count, g_db.course_count, g_db.temporal ? "次考试" : "门课程", g_db.dirty ? " · 有未保存修改" : "");
    else
        snprintf(sub, sizeof(sub), "尚未加载数据");
    char title[128];
    if (page) snprintf(title, sizeof(title), "%s · %s", APP_NAME, page);
    else snprintf(title, sizeof(title), "%s v%s", APP_NAME, APP_VERSION);
    ui_title(title, sub);
}

static int course_col_width(int c) {
    int w = utf8_width(g_db.courses[c]);
    if (w < 6) w = 6;
    if (w > 14) w = 14;
    return w;
}

static void print_risk_tag(RiskLevel lv, int width) {
    const char *color = lv == RISK_HIGH ? C_RED : lv == RISK_MEDIUM ? C_YELLOW : lv == RISK_WATCH ? C_CYAN : C_DIM;
    ui_color(color);
    ui_cell(risk_level_name(lv), width, ALIGN_LEFT);
    ui_color(C_RESET);
}

/* 学生表格：名次 学号 姓名 班级 各科 平均分 风险 */
static void print_table_header(void) {
    ui_color(C_BOLD);
    ui_cell("名次", 5, ALIGN_RIGHT); printf("  ");
    ui_cell("学号", 10, ALIGN_LEFT); printf(" ");
    ui_cell("姓名", 12, ALIGN_LEFT); printf(" ");
    ui_cell("班级", 8, ALIGN_LEFT);
    for (int c = 0; c < g_db.course_count; c++) {
        printf(" ");
        ui_cell(g_db.courses[c], course_col_width(c), ALIGN_RIGHT);
    }
    printf(" ");
    ui_cell("平均分", 7, ALIGN_RIGHT); printf("  ");
    ui_cell("风险", 6, ALIGN_LEFT);
    ui_color(C_RESET);
    printf("\n");
    int w = 5 + 2 + 10 + 1 + 12 + 1 + 8 + 1 + 7 + 2 + 6;
    for (int c = 0; c < g_db.course_count; c++) w += 1 + course_col_width(c);
    ui_hr(w);
}

static void print_table_row(const AnalysisContext *ctx, int i) {
    const Student *s = &g_db.items[i];
    Profile p;
    analysis_profile(ctx, i, &p);
    char buf[16];
    if (p.rank) snprintf(buf, sizeof(buf), "%d", p.rank);
    else str_copy(buf, sizeof(buf), "-");
    ui_cell(buf, 5, ALIGN_RIGHT); printf("  ");
    ui_cell(s->id, 10, ALIGN_LEFT); printf(" ");
    ui_cell(s->name, 12, ALIGN_LEFT); printf(" ");
    ui_cell(s->class_name, 8, ALIGN_LEFT);
    for (int c = 0; c < g_db.course_count; c++) {
        printf(" ");
        ui_score_cell(s->scores[c], db_pass_line(&g_db), db_excellent_line(&g_db), course_col_width(c));
    }
    printf(" ");
    if (p.avg >= 0) {
        snprintf(buf, sizeof(buf), "%.1f", p.avg);
        if (p.avg < db_pass_line(&g_db) - 1e-9) ui_color(C_RED);
        ui_cell(buf, 7, ALIGN_RIGHT);
        ui_color(C_RESET);
    } else {
        ui_cell("--", 7, ALIGN_RIGHT);
    }
    printf("  ");
    print_risk_tag(p.level, 6);
    printf("\n");
}

/* 分页显示一组学生；返回 -1 表示输入结束 */
static int paged_table(const int *idx, int n, const char *caption) {
    if (n == 0) {
        ui_warn("没有符合条件的学生");
        return 0;
    }
    AnalysisContext ctx;
    if (analysis_init(&ctx, &g_db) != 0) return 0;
    int pages = (n + PAGE_SIZE - 1) / PAGE_SIZE, page = 0;
    for (;;) {
        printf("\n");
        if (caption) ui_info("%s（共 %d 人，第 %d/%d 页）", caption, n, page + 1, pages);
        print_table_header();
        for (int k = page * PAGE_SIZE; k < n && k < (page + 1) * PAGE_SIZE; k++) print_table_row(&ctx, idx[k]);
        if (pages == 1) break;
        char buf[16];
        if (ui_read_line("\n[n] 下一页  [p] 上一页  [回车] 返回：", buf, sizeof(buf)) != 0) break;
        if (buf[0] == 'n' || buf[0] == 'N') { if (page < pages - 1) page++; }
        else if (buf[0] == 'p' || buf[0] == 'P') { if (page > 0) page--; }
        else break;
    }
    analysis_free(&ctx);
    return eof() ? -1 : 0;
}

/* 通过学号或姓名找到一个学生，返回下标；找不到返回 -1 */
static int pick_student(const char *prompt) {
    char kw[64];
    if (ui_read_line(prompt, kw, sizeof(kw)) != 0 || !kw[0]) return -1;
    int i = db_find_by_id(&g_db, kw);
    if (i >= 0) return i;
    int found[20];
    int n = db_search(&g_db, kw, found, 20);
    if (n == 0) {
        ui_err("没有找到“%s”", kw);
        return -1;
    }
    if (n == 1) return found[0];
    ui_info("找到多个匹配的学生：");
    for (int k = 0; k < n; k++)
        printf("   [%d] %s  %s  %s\n", k + 1, g_db.items[found[k]].id, g_db.items[found[k]].name,
               g_db.items[found[k]].class_name);
    int choice;
    if (ui_read_int("请选择序号（回车取消）：", 1, n, 0, &choice) != 0) return -1;
    return found[choice - 1];
}

/* 读取分数：回车保持原值；“-”清空；返回 -1 表示输入结束 */
static int read_score(const char *course, double cur, int editing, double *out) {
    char prompt[160], buf[64], curs[32];
    format_score(cur, curs, sizeof(curs));
    if (editing)
        snprintf(prompt, sizeof(prompt), "  %s [%s]（0~%g，回车不变，- 清空）：", course, cur >= 0 ? curs : "缺失",
                 g_db.full_mark);
    else
        snprintf(prompt, sizeof(prompt), "  %s（0~%g，回车跳过）：", course, g_db.full_mark);
    for (;;) {
        if (ui_read_line(prompt, buf, sizeof(buf)) != 0) return -1;
        if (!buf[0]) { *out = cur; return 0; }
        if (strcmp(buf, "-") == 0) { *out = SCORE_NONE; return 0; }
        double v;
        if (parse_double(buf, &v) == 0 && v >= 0 && v <= g_db.full_mark) { *out = v; return 0; }
        ui_err("成绩必须是 0 ~ %g 之间的数字", g_db.full_mark);
    }
}

static int read_attr(const char *label, int min, int max, int cur, int editing, int *out) {
    char prompt[160], buf[32];
    if (editing && cur != ATTR_NONE)
        snprintf(prompt, sizeof(prompt), "  %s [%d]（回车不变，- 清空）：", label, cur);
    else
        snprintf(prompt, sizeof(prompt), "  %s（%d~%d，回车跳过）：", label, min, max);
    for (;;) {
        if (ui_read_line(prompt, buf, sizeof(buf)) != 0) return -1;
        if (!buf[0]) { *out = cur; return 0; }
        if (strcmp(buf, "-") == 0) { *out = ATTR_NONE; return 0; }
        int v;
        if (parse_int(buf, &v) == 0 && v >= min && v <= max) { *out = v; return 0; }
        ui_err("请输入 %d ~ %d 之间的整数", min, max);
    }
}

static int read_text(const char *label, const char *cur, int required, char *out, size_t size) {
    char prompt[160], buf[128];
    if (cur && cur[0]) snprintf(prompt, sizeof(prompt), "  %s [%s]：", label, cur);
    else snprintf(prompt, sizeof(prompt), "  %s%s：", label, required ? "" : "（可空）");
    for (;;) {
        if (ui_read_line(prompt, buf, sizeof(buf)) != 0) return -1;
        if (!buf[0] && cur && cur[0]) { str_copy(out, size, cur); return 0; }
        if (!buf[0] && required) { ui_err("%s不能为空", label); continue; }
        if (strchr(buf, ',') || strchr(buf, '"')) { ui_err("请不要使用英文逗号或引号"); continue; }
        str_copy(out, size, buf);
        return 0;
    }
}

/* ======================= 1. 学生管理 ======================= */

static void show_student_card(int i) {
    const Student *s = &g_db.items[i];
    printf("\n  学号：%s    姓名：%s    性别：%s    班级：%s\n", s->id, s->name, s->gender[0] ? s->gender : "-",
           s->class_name[0] ? s->class_name : "-");
    printf("  缺勤：");
    if (s->absences != ATTR_NONE) printf("%d 次", s->absences); else printf("-");
    printf("    每周学习：%s    历史挂科：", studytime_label(s->studytime));
    if (s->failures != ATTR_NONE) printf("%d 次\n", s->failures); else printf("-\n");
    for (int c = 0; c < g_db.course_count; c++) {
        printf("  ");
        ui_cell(g_db.courses[c], 14, ALIGN_LEFT);
        ui_score_cell(s->scores[c], db_pass_line(&g_db), db_excellent_line(&g_db), 6);
        printf("  ");
        if (s->scores[c] >= 0) ui_bar(s->scores[c], g_db.full_mark, 25, s->scores[c] < db_pass_line(&g_db) ? C_RED : C_BLUE);
        printf("\n");
    }
}

static void student_add(void) {
    ui_section("添加学生");
    if (g_db.course_count == 0) ui_warn("当前还没有课程，可以先到“设置 → 课程管理”添加课程。");
    Student s;
    student_init(&s);
    for (;;) {
        if (read_text("学号", NULL, 1, s.id, ID_LEN) != 0) return;
        if (db_find_by_id(&g_db, s.id) >= 0) { ui_err("学号 %s 已存在", s.id); continue; }
        break;
    }
    if (read_text("姓名", NULL, 1, s.name, NAME_LEN) != 0) return;
    for (;;) {
        if (read_text("性别（男/女）", NULL, 0, s.gender, GENDER_LEN) != 0) return;
        if (!s.gender[0] || strcmp(s.gender, "男") == 0 || strcmp(s.gender, "女") == 0) break;
        ui_err("请输入“男”或“女”，或直接回车跳过");
    }
    if (read_text("班级", NULL, 0, s.class_name, CLASS_LEN) != 0) return;
    if (read_attr("缺勤次数", 0, 999, ATTR_NONE, 0, &s.absences) != 0) return;
    if (read_attr("每周学习时长等级（1:<2h 2:2~5h 3:5~10h 4:>10h）", 1, 4, ATTR_NONE, 0, &s.studytime) != 0) return;
    if (read_attr("历史挂科次数", 0, 99, ATTR_NONE, 0, &s.failures) != 0) return;
    if (g_db.course_count) printf("  请输入各科成绩：\n");
    for (int c = 0; c < g_db.course_count; c++)
        if (read_score(g_db.courses[c], SCORE_NONE, 0, &s.scores[c]) != 0) return;
    int r = db_add(&g_db, &s);
    if (r == DB_OK) ui_ok("已添加：%s %s（记得保存）", s.id, s.name);
    else ui_err("添加失败（错误码 %d）", r);
}

static void student_edit(void) {
    ui_section("修改学生信息");
    int i = pick_student("请输入要修改的学号或姓名：");
    if (i < 0) return;
    show_student_card(i);
    printf("\n  逐项修改，直接回车表示保持不变：\n");
    Student s = g_db.items[i];
    if (read_text("姓名", s.name, 1, s.name, NAME_LEN) != 0) return;
    if (read_text("性别", s.gender, 0, s.gender, GENDER_LEN) != 0) return;
    if (read_text("班级", s.class_name, 0, s.class_name, CLASS_LEN) != 0) return;
    if (read_attr("缺勤次数", 0, 999, s.absences, 1, &s.absences) != 0) return;
    if (read_attr("每周学习时长等级", 1, 4, s.studytime, 1, &s.studytime) != 0) return;
    if (read_attr("历史挂科次数", 0, 99, s.failures, 1, &s.failures) != 0) return;
    for (int c = 0; c < g_db.course_count; c++)
        if (read_score(g_db.courses[c], s.scores[c], 1, &s.scores[c]) != 0) return;
    if (memcmp(&s, &g_db.items[i], sizeof(Student)) == 0) {
        ui_info("没有任何修改");
        return;
    }
    g_db.items[i] = s;
    g_db.dirty = 1;
    ui_ok("已更新 %s %s（记得保存）", s.id, s.name);
}

static void student_delete(void) {
    ui_section("删除学生");
    int i = pick_student("请输入要删除的学号或姓名：");
    if (i < 0) return;
    show_student_card(i);
    char id[ID_LEN], name[NAME_LEN];
    str_copy(id, sizeof(id), g_db.items[i].id);
    str_copy(name, sizeof(name), g_db.items[i].name);
    if (!ui_confirm("\n确定删除这名学生吗？此操作保存后不可恢复 (y/n)：")) {
        ui_info("已取消");
        return;
    }
    db_remove_at(&g_db, i);
    ui_ok("已删除 %s %s", id, name);
}

static void student_search(void) {
    ui_section("查询学生");
    ui_menu_item("1", "按学号 / 姓名", "支持部分匹配，例如输入“张”");
    ui_menu_item("2", "按班级", "");
    int ch;
    if (ui_read_int("请选择（回车返回）：", 1, 2, 0, &ch) != 0) return;
    int *idx = (int *)malloc((size_t)(g_db.count ? g_db.count : 1) * sizeof(int));
    if (!idx) return;
    int n = 0;
    if (ch == 1) {
        char kw[64];
        if (ui_read_line("关键字：", kw, sizeof(kw)) == 0 && kw[0]) {
            n = db_search(&g_db, kw, idx, g_db.count);
            paged_table(idx, n, "查询结果");
            if (n == 1) show_student_card(idx[0]);
        }
    } else {
        char names[64][CLASS_LEN];
        int nc = db_class_names(&g_db, names, 64);
        for (int k = 0; k < nc; k++) {
            char key[12];
            snprintf(key, sizeof(key), "%d", k + 1);
            ui_menu_item(key, names[k][0] ? names[k] : "（未填写班级）", "");
        }
        int c;
        if (nc && ui_read_int("选择班级：", 1, nc, 0, &c) == 0) {
            n = db_filter_class(&g_db, names[c - 1], idx, g_db.count);
            paged_table(idx, n, names[c - 1]);
        }
    }
    free(idx);
}

static void menu_students(void) {
    for (;;) {
        show_header("学生管理");
        ui_menu_item("1", "添加学生", "");
        ui_menu_item("2", "修改学生信息 / 成绩", "");
        ui_menu_item("3", "删除学生", "");
        ui_menu_item("4", "查询学生", "按学号、姓名或班级");
        ui_menu_item("0", "返回主菜单", "");
        int ch;
        if (ui_read_int("\n请选择：", 0, 4, 0, &ch) < 0) return;
        if (ch == 0) return;
        if (ch == 1) student_add();
        else if (ch == 2) student_edit();
        else if (ch == 3) student_delete();
        else student_search();
        if (eof()) return;
        ui_pause();
    }
}

/* ======================= 2. 成绩浏览 ======================= */

static void menu_browse(void) {
    show_header("成绩浏览与排序");
    if (g_db.count == 0) { ui_warn("当前没有学生数据"); ui_pause(); return; }
    ui_menu_item("1", "按平均分排序", "默认，从高到低");
    ui_menu_item("2", "按某一科成绩排序", "");
    ui_menu_item("3", "按学号排序", "");
    int key = 1, course = 0, desc = 1;
    if (ui_read_int("\n排序方式（回车=按平均分）：", 1, 3, 1, &key) < 0) return;
    if (key == 2) {
        for (int c = 0; c < g_db.course_count; c++) {
            char k[12];
            snprintf(k, sizeof(k), "%d", c + 1);
            ui_menu_item(k, g_db.courses[c], "");
        }
        int c;
        if (ui_read_int("选择课程：", 1, g_db.course_count, 1, &c) < 0) return;
        course = c - 1;
    }
    if (key == 3) desc = 0;
    int order = desc ? 1 : 2;
    if (ui_read_int(desc ? "顺序 [1] 降序 [2] 升序（回车=降序）：" : "顺序 [1] 降序 [2] 升序（回车=升序）：", 1, 2,
                    order, &order) < 0)
        return;
    desc = order == 1;
    int *idx = (int *)malloc((size_t)g_db.count * sizeof(int));
    if (!idx) return;
    db_sorted_indices(&g_db, key == 1 ? SORT_AVERAGE : key == 2 ? SORT_COURSE : SORT_ID, course, desc, idx);
    char cap[128];
    snprintf(cap, sizeof(cap), "%s，%s", key == 1 ? "按平均分" : key == 2 ? g_db.courses[course] : "按学号",
             desc ? "降序" : "升序");
    paged_table(idx, g_db.count, cap);
    free(idx);
    if (!eof()) {
        ui_info("红色 = 低于及格线 %g，绿色 = 达到优秀线 %g，-- = 缺失", db_pass_line(&g_db), db_excellent_line(&g_db));
        ui_pause();
    }
}

/* ======================= 3. 统计分析 ======================= */

static void print_summary_table(void) {
    ui_section(g_db.temporal ? "各次考试统计" : "各科统计");
    ui_color(C_BOLD);
    ui_cell(g_db.temporal ? "考试" : "课程", 14, ALIGN_LEFT);
    const char *heads[] = {"人数", "均值", "中位数", "标准差", "最高", "最低", "及格率", "优秀率"};
    for (int k = 0; k < 8; k++) ui_cell(heads[k], 8, ALIGN_RIGHT);
    ui_color(C_RESET);
    printf("\n");
    ui_hr(14 + 64);
    char buf[32];
    for (int c = 0; c <= g_db.course_count; c++) {
        Summary s;
        if (c < g_db.course_count) { stats_course(&g_db, c, &s); ui_cell(g_db.courses[c], 14, ALIGN_LEFT); }
        else { stats_overall(&g_db, &s); ui_hr(14 + 64); ui_color(C_BOLD); ui_cell("个人平均分", 14, ALIGN_LEFT); }
        snprintf(buf, sizeof(buf), "%d", s.n); ui_cell(buf, 8, ALIGN_RIGHT);
        snprintf(buf, sizeof(buf), "%.2f", s.mean); ui_cell(buf, 8, ALIGN_RIGHT);
        snprintf(buf, sizeof(buf), "%.2f", s.median); ui_cell(buf, 8, ALIGN_RIGHT);
        snprintf(buf, sizeof(buf), "%.2f", s.std); ui_cell(buf, 8, ALIGN_RIGHT);
        snprintf(buf, sizeof(buf), "%.1f", s.max); ui_cell(buf, 8, ALIGN_RIGHT);
        snprintf(buf, sizeof(buf), "%.1f", s.min); ui_cell(buf, 8, ALIGN_RIGHT);
        if (s.pass_rate < 0.6) ui_color(C_RED);
        snprintf(buf, sizeof(buf), "%.1f%%", s.pass_rate * 100); ui_cell(buf, 8, ALIGN_RIGHT);
        ui_color(C_RESET);
        if (c == g_db.course_count) ui_color(C_BOLD);
        snprintf(buf, sizeof(buf), "%.1f%%", s.excellent_rate * 100); ui_cell(buf, 8, ALIGN_RIGHT);
        ui_color(C_RESET);
        printf("\n");
    }
    printf("\n");
    ui_info("满分 %g，及格线 %g，优秀线 %g", g_db.full_mark, db_pass_line(&g_db), db_excellent_line(&g_db));
}

static void print_distribution(int course) {
    int b[BUCKETS], total = 0, maxb = 1;
    if (course < 0) stats_overall_distribution(&g_db, b);
    else stats_course_distribution(&g_db, course, b);
    for (int k = 0; k < BUCKETS; k++) { total += b[k]; if (b[k] > maxb) maxb = b[k]; }
    char title[128];
    snprintf(title, sizeof(title), "分数段分布 · %s", course < 0 ? "个人平均分" : g_db.courses[course]);
    ui_section(title);
    static const char *colors[BUCKETS] = {C_RED, C_YELLOW, C_BLUE, C_BLUE, C_GREEN};
    for (int k = 0; k < BUCKETS; k++) {
        printf("  ");
        char label[64];
        stats_bucket_label(&g_db, k, label, sizeof(label));
        ui_cell(label, 16, ALIGN_LEFT);
        ui_bar(b[k], maxb, 36, colors[k]);
        printf(" %3d 人  %5.1f%%\n", b[k], total ? 100.0 * b[k] / total : 0);
    }
}

static void print_class_compare(void) {
    ClassStat cls[32];
    int nc = stats_by_class(&g_db, cls, 32);
    ui_section("班级对比");
    if (nc < 2) { ui_info("只有一个班级，无需对比"); return; }
    ui_color(C_BOLD);
    ui_cell("班级", 10, ALIGN_LEFT);
    ui_cell("人数", 6, ALIGN_RIGHT);
    ui_cell("平均分", 8, ALIGN_RIGHT);
    ui_cell("及格率", 8, ALIGN_RIGHT);
    for (int c = 0; c < g_db.course_count; c++) { printf(" "); ui_cell(g_db.courses[c], course_col_width(c), ALIGN_RIGHT); }
    ui_color(C_RESET);
    printf("\n");
    char buf[32];
    for (int k = 0; k < nc; k++) {
        ui_cell(cls[k].name[0] ? cls[k].name : "（未填）", 10, ALIGN_LEFT);
        snprintf(buf, sizeof(buf), "%d", cls[k].avg.n); ui_cell(buf, 6, ALIGN_RIGHT);
        snprintf(buf, sizeof(buf), "%.2f", cls[k].avg.mean); ui_cell(buf, 8, ALIGN_RIGHT);
        snprintf(buf, sizeof(buf), "%.1f%%", cls[k].avg.pass_rate * 100); ui_cell(buf, 8, ALIGN_RIGHT);
        for (int c = 0; c < g_db.course_count; c++) {
            printf(" ");
            if (cls[k].course_mean[c] >= 0) snprintf(buf, sizeof(buf), "%.1f", cls[k].course_mean[c]);
            else str_copy(buf, sizeof(buf), "--");
            ui_cell(buf, course_col_width(c), ALIGN_RIGHT);
        }
        printf("\n");
    }
    printf("\n");
    for (int k = 0; k < nc; k++) {
        printf("  ");
        ui_cell(cls[k].name[0] ? cls[k].name : "（未填）", 10, ALIGN_LEFT);
        ui_bar(cls[k].avg.mean, g_db.full_mark, 36, C_BLUE);
        printf(" %.2f\n", cls[k].avg.mean);
    }
}

static void print_course_corr(void) {
    ui_section(g_db.temporal ? "各次考试之间的相关系数（皮尔逊 r）" : "课程之间的相关系数（皮尔逊 r）");
    if (g_db.course_count < 2) { ui_info("至少需要两门课程"); return; }
    ui_cell("", 14, ALIGN_LEFT);
    for (int c = 0; c < g_db.course_count; c++) { printf(" "); ui_cell(g_db.courses[c], 10, ALIGN_RIGHT); }
    printf("\n");
    char buf[16];
    for (int a = 0; a < g_db.course_count; a++) {
        ui_cell(g_db.courses[a], 14, ALIGN_LEFT);
        for (int b = 0; b < g_db.course_count; b++) {
            printf(" ");
            if (a == b) { ui_color(C_DIM); ui_cell("1", 10, ALIGN_RIGHT); ui_color(C_RESET); continue; }
            int ok, n;
            double r = stats_course_corr(&g_db, a, b, &n, &ok);
            if (!ok) { ui_cell("--", 10, ALIGN_RIGHT); continue; }
            snprintf(buf, sizeof(buf), "%.2f", r);
            if (r >= 0.7) ui_color(C_GREEN);
            else if (r < 0.3) ui_color(C_DIM);
            ui_cell(buf, 10, ALIGN_RIGHT);
            ui_color(C_RESET);
        }
        printf("\n");
    }
    printf("\n");
    ui_info("|r| ≥ 0.7 为强相关（绿色），< 0.3 为弱相关（灰色）");
}

static void menu_stats(void) {
    for (;;) {
        show_header("统计分析");
        if (g_db.count == 0) { ui_warn("当前没有学生数据"); ui_pause(); return; }
        ui_menu_item("1", "统计总表", "均值、中位数、标准差、及格率…");
        ui_menu_item("2", "分数段分布", "整体或单科");
        ui_menu_item("3", "班级对比", "");
        ui_menu_item("4", "相关性矩阵", "哪些科目成绩高度相关");
        ui_menu_item("0", "返回主菜单", "");
        int ch;
        if (ui_read_int("\n请选择：", 0, 4, 0, &ch) < 0 || ch == 0) return;
        if (ch == 1) print_summary_table();
        else if (ch == 2) {
            ui_menu_item("0", "个人平均分", "");
            for (int c = 0; c < g_db.course_count; c++) {
                char k[12];
                snprintf(k, sizeof(k), "%d", c + 1);
                ui_menu_item(k, g_db.courses[c], "");
            }
            int c;
            if (ui_read_int("选择（回车=个人平均分）：", 0, g_db.course_count, 0, &c) < 0) return;
            print_distribution(c - 1);
        } else if (ch == 3) print_class_compare();
        else print_course_corr();
        if (eof()) return;
        ui_pause();
    }
}

/* ======================= 4. 学习分析 ======================= */

static void show_profile(const AnalysisContext *ctx, int i) {
    const Student *s = &g_db.items[i];
    Profile p;
    analysis_profile(ctx, i, &p);
    char title[160];
    snprintf(title, sizeof(title), "学生画像 · %s %s", s->id, s->name);
    ui_section(title);
    printf("  班级：%s    平均分：", s->class_name[0] ? s->class_name : "-");
    if (p.avg >= 0) {
        printf("%.1f", p.avg);
        if (g_db.full_mark != 100) printf("（百分制 %.1f）", p.avg_pct);
        printf("    名次：%d / %d，超过 %.0f%% 的同学\n", p.rank, ctx->ranked_n, p.beat_pct);
    } else {
        printf("--\n");
    }
    printf("  风险等级：");
    print_risk_tag(p.level, 8);
    printf("\n\n");
    printf("  ");
    ui_cell(g_db.temporal ? "考试" : "课程", 14, ALIGN_LEFT);
    ui_cell("成绩", 6, ALIGN_RIGHT);
    ui_cell("全体均值", 10, ALIGN_RIGHT);
    printf("  对比（蓝=本人，灰=均值）\n");
    for (int c = 0; c < g_db.course_count; c++) {
        printf("  ");
        ui_cell(g_db.courses[c], 14, ALIGN_LEFT);
        ui_score_cell(s->scores[c], db_pass_line(&g_db), db_excellent_line(&g_db), 6);
        char buf[16];
        snprintf(buf, sizeof(buf), "%.1f", ctx->course_mean[c]);
        ui_cell(buf, 10, ALIGN_RIGHT);
        printf("  ");
        ui_bar(s->scores[c] >= 0 ? s->scores[c] : 0, g_db.full_mark, 20, C_BLUE);
        printf("\n");
        printf("  ");
        ui_cell("", 30, ALIGN_LEFT);
        printf("  ");
        ui_bar(ctx->course_mean[c], g_db.full_mark, 20, C_DIM);
        printf("\n");
    }
    StrBuf sb;
    sb_init(&sb);
    analysis_student_text(ctx, i, 1, &sb);
    analysis_local_suggestions(ctx, i, &sb);
    printf("\n%s", sb.data);
    sb_free(&sb);
}

static void show_risk_list(const AnalysisContext *ctx) {
    int *idx = (int *)malloc((size_t)(g_db.count ? g_db.count : 1) * sizeof(int));
    if (!idx) return;
    int n = analysis_risk_list(ctx, idx, g_db.count);
    int counts[4];
    analysis_risk_counts(ctx, counts);
    ui_section("风险预警名单");
    printf("  ");
    ui_color(C_RED); printf("高风险 %d 人", counts[RISK_HIGH]); ui_color(C_RESET); printf("   ");
    ui_color(C_YELLOW); printf("中风险 %d 人", counts[RISK_MEDIUM]); ui_color(C_RESET); printf("   ");
    ui_color(C_CYAN); printf("需关注 %d 人", counts[RISK_WATCH]); ui_color(C_RESET); printf("   ");
    printf("正常 %d 人\n\n", counts[RISK_NONE]);
    int shown = 0;
    for (int k = 0; k < n; k++) {
        Profile p;
        analysis_profile(ctx, idx[k], &p);
        const Student *s = &g_db.items[idx[k]];
        printf("  ");
        print_risk_tag(p.level, 7);
        ui_cell(s->id, 10, ALIGN_LEFT);
        ui_cell(s->name, 12, ALIGN_LEFT);
        char buf[32];
        if (p.avg >= 0) snprintf(buf, sizeof(buf), "均分 %.1f", p.avg);
        else str_copy(buf, sizeof(buf), "均分 --");
        ui_cell(buf, 11, ALIGN_LEFT);
        ui_color(C_DIM);
        for (int r = 0; r < p.reason_count; r++) printf("%s%s", r ? "；" : "", p.reasons[r]);
        ui_color(C_RESET);
        printf("\n");
        if (++shown % 20 == 0 && k + 1 < n) {
            char b[8];
            if (ui_read_line("  ……回车继续，q 返回：", b, sizeof(b)) != 0 || b[0] == 'q') break;
        }
    }
    if (n == 0) ui_ok("没有需要预警的学生");
    printf("\n");
    ui_info("规则：平均分不及格 +3；每门/次不及格 +1（最多 +3）；下降趋势 +2；末次为 0 +1；缺勤偏多 +1；");
    ui_info("      有挂科史 +1；每周学习 <2 小时 +1。≥5 高风险，2~4 中风险，1 需关注。");
    free(idx);
}

static void show_behavior(const AnalysisContext *ctx) {
    AttrCorr ac[3];
    ui_section("学习行为与成绩");
    if (analysis_attr_correlations(ctx, ac) == 0) {
        ui_info("当前数据没有缺勤 / 学习时长 / 挂科史等行为信息。导入 UCI 真实数据集后可以查看。");
        return;
    }
    for (int w = 0; w < 3; w++) {
        GroupMeans g;
        analysis_group_means(ctx, w, &g);
        int any = 0;
        for (int k = 0; k < g.groups; k++) any += g.count[k];
        if (!any) continue;
        printf("\n  按%s分组的平均分（百分制）：\n", g.title);
        for (int k = 0; k < g.groups; k++) {
            if (!g.count[k]) continue;
            printf("    ");
            ui_cell(g.labels[k], 12, ALIGN_LEFT);
            ui_bar(g.mean_pct[k], 100, 30, g.mean_pct[k] < g_db.pass_ratio * 100 ? C_RED : C_BLUE);
            printf(" %5.1f 分  %4d 人\n", g.mean_pct[k], g.count[k]);
        }
    }
    printf("\n  皮尔逊相关系数（与个人平均分）：\n");
    for (int k = 0; k < 3; k++)
        if (ac[k].ok) {
            const char *desc = ac[k].r <= -0.3 ? "中等以上负相关" : ac[k].r >= 0.3 ? "中等以上正相关"
                             : (ac[k].r <= -0.1 || ac[k].r >= 0.1) ? "弱相关" : "几乎无关";
            printf("    ");
            ui_cell(ac[k].name, 18, ALIGN_LEFT);
            printf("r = %+.2f（n = %d）  %s\n", ac[k].r, ac[k].n, desc);
        }
    printf("\n");
    ui_info("相关不等于因果，这些结果只用于发现需要关注的线索。");
}

static void show_backtest(const AnalysisContext *ctx) {
    Backtest bt;
    analysis_backtest(ctx, &bt);
    ui_section("早期预警回测");
    if (!bt.ok) {
        ui_info("需要“阶段性考试”数据（例如 UCI 数据集的 G1/G2/G3）。可在 设置 → 数据集参数 中标记。");
        return;
    }
    printf("  问题：只看「%s」，能提前发现多少「%s」不及格的学生？\n\n", bt.first_name, bt.last_name);
    printf("                       期末不及格   期末及格\n");
    printf("    首次不及格（预警）   %6d     %6d\n", bt.tp, bt.fp);
    printf("    首次及格             %6d     %6d\n\n", bt.fn, bt.tn);
    printf("  预警命中率（精确率）：%.1f%%    召回率：%.1f%%    准确率：%.1f%%    样本：%d\n", bt.precision * 100,
           bt.recall * 100, bt.accuracy * 100, bt.n);
    printf("  线性回归：%s ≈ %.2f + %.2f × %s    R² = %.2f    平均绝对误差 %.2f 分\n", bt.last_name, bt.reg_a,
           bt.reg_b, bt.first_name, bt.r2, bt.mae);
}

static void menu_analysis(void) {
    for (;;) {
        show_header("学习分析与预警");
        if (g_db.count == 0) { ui_warn("当前没有学生数据"); ui_pause(); return; }
        ui_menu_item("1", "学生个人画像", "排名、强弱项、趋势、建议");
        ui_menu_item("2", "风险预警名单", "按风险分排序");
        ui_menu_item("3", "学习行为与成绩", "缺勤、学习时长、挂科史");
        ui_menu_item("4", "早期预警回测", "阶段性考试数据可用");
        ui_menu_item("0", "返回主菜单", "");
        int ch;
        if (ui_read_int("\n请选择：", 0, 4, 0, &ch) < 0 || ch == 0) return;
        AnalysisContext ctx;
        if (analysis_init(&ctx, &g_db) != 0) return;
        if (ch == 1) {
            int i = pick_student("请输入学号或姓名：");
            if (i >= 0) show_profile(&ctx, i);
        } else if (ch == 2) show_risk_list(&ctx);
        else if (ch == 3) show_behavior(&ctx);
        else show_backtest(&ctx);
        analysis_free(&ctx);
        if (eof()) return;
        ui_pause();
    }
}

/* ======================= 5. AI 智能分析 ======================= */

static void ai_status_line(void) {
    const char *key = ai_get_key(&g_cfg.ai);
    printf("  接口：%s\n  模型：%s\n  Key ：", g_cfg.ai.api_url, g_cfg.ai.model);
    if (key) {
        ui_color(C_GREEN);
        if (getenv(g_cfg.ai.key_env) && *getenv(g_cfg.ai.key_env)) printf("已从环境变量 %s 读取", g_cfg.ai.key_env);
        else if (g_cfg.ai.api_key[0]) printf("已在配置文件中设置");
        else printf("已从 Windows 凭据管理器读取");
        ui_color(C_RESET);
    } else {
        ui_color(C_YELLOW);
        printf("未设置（请设置环境变量 %s），未设置时使用本地规则分析", g_cfg.ai.key_env);
        ui_color(C_RESET);
    }
    printf("\n  隐私：%s\n", g_cfg.ai.anonymize ? "发送前隐去学号和姓名" : "会发送学号和姓名");
}

/* 调用 AI；失败时给出原因，并以本地分析兜底。返回 0 表示 AI 成功 */
static int run_ai(const char *user_prompt, StrBuf *answer) {
    char err[512];
    printf("\n");
    if (!ai_get_key(&g_cfg.ai)) {
        ui_warn("未检测到 API Key（环境变量 %s），本次使用本地规则分析。", g_cfg.ai.key_env);
        ui_info("设置方法见“AI 设置”，或 README 中的“接入大模型”一节。");
        return -1;
    }
    ui_info("正在请求 %s，请稍候（最长 %d 秒）……", g_cfg.ai.model, g_cfg.ai.timeout);
    fflush(stdout);
    if (ai_chat(&g_cfg.ai, AI_SYSTEM_PROMPT, user_prompt, answer, err, sizeof(err)) == 0) {
        ui_ok("分析完成");
        return 0;
    }
    ui_err("%s", err);
    return -1;
}

static void print_ai_answer(const char *text) {
    printf("\n");
    ui_hr(60);
    printf("%s\n", text);
    ui_hr(60);
    ui_color(C_DIM);
    printf("以上内容由大模型生成，仅供参考，请结合实际情况判断。\n");
    ui_color(C_RESET);
}

static void ai_settings(void) {
    ui_section("AI 设置");
    ui_menu_item("1", "DeepSeek", "api.deepseek.com");
    ui_menu_item("2", "OpenAI", "api.openai.com");
    ui_menu_item("3", "Google Gemini", "OpenAI 兼容接口");
    ui_menu_item("4", "自定义", "任何 OpenAI 兼容服务（通义、Kimi、本地 Ollama 等）");
    int ch;
    if (ui_read_int("选择服务商（回车保持当前）：", 1, 4, 0, &ch) < 0) return;
    AiConfig *a = &g_cfg.ai;
    const char *def_model = a->model;
    if (ch == 1) {
        str_copy(a->api_url, sizeof(a->api_url), "https://api.deepseek.com/chat/completions");
        str_copy(a->key_env, sizeof(a->key_env), "DEEPSEEK_API_KEY");
        def_model = "deepseek-flash";
    } else if (ch == 2) {
        str_copy(a->api_url, sizeof(a->api_url), "https://api.openai.com/v1/chat/completions");
        str_copy(a->key_env, sizeof(a->key_env), "OPENAI_API_KEY");
        def_model = "chat-latest";
    } else if (ch == 3) {
        str_copy(a->api_url, sizeof(a->api_url), "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions");
        str_copy(a->key_env, sizeof(a->key_env), "GEMINI_API_KEY");
        def_model = "gemini-3.8-flash";
    } else if (ch == 4) {
        char url[256];
        for (;;) {
            if (read_text("接口地址（完整的 .../chat/completions）", a->api_url, 1, url, sizeof(url)) != 0) return;
            if (ai_url_is_safe(url)) break;
            ui_err("地址必须以 http:// 或 https:// 开头，且不能包含空格、引号、%% 等字符");
        }
        str_copy(a->api_url, sizeof(a->api_url), url);
        if (read_text("API Key 所在的环境变量名", a->key_env, 1, a->key_env, sizeof(a->key_env)) != 0) return;
    }
    char model[96];
    if (read_text("模型名（以官方文档为准）", def_model, 1, model, sizeof(model)) != 0) return;
    str_copy(a->model, sizeof(a->model), model);
    if (read_attr("超时时间（秒）", 5, 600, a->timeout, 1, &a->timeout) != 0) return;
    if (a->timeout == ATTR_NONE) a->timeout = 90;
    a->anonymize = !ui_confirm("发送给 AI 时是否包含学号和姓名？默认不包含 (y/n)：");
    if (config_save(&g_cfg, CONFIG_FILE) == 0) ui_ok("已保存到 %s", CONFIG_FILE);
    else ui_err("配置保存失败");
    if (!ai_get_key(a)) {
        ui_warn("还没有检测到 API Key。设置方法：");
#ifdef _WIN32
        printf("    在命令提示符执行：setx %s \"你的Key\"   （然后重新打开窗口）\n", a->key_env);
#else
        printf("    在终端执行：export %s=\"你的Key\"\n", a->key_env);
#endif
    }
}

static void menu_ai(void) {
    for (;;) {
        show_header("AI 智能分析");
        ai_status_line();
        printf("\n");
        ui_menu_item("1", "分析某位学生", "学习诊断与个性化建议");
        ui_menu_item("2", "分析整体情况", "结果会写入 HTML 报告");
        ui_menu_item("3", "自由提问", "例如：哪门课最需要加强？");
        ui_menu_item("4", "AI 设置", "切换服务商、模型、隐私选项");
        ui_menu_item("5", "测试连接", "");
        ui_menu_item("0", "返回主菜单", "");
        int ch;
        if (ui_read_int("\n请选择：", 0, 5, 0, &ch) < 0 || ch == 0) return;
        if (ch == 4) { ai_settings(); if (eof()) return; ui_pause(); continue; }
        if (ch == 5) {
            StrBuf ans;
            sb_init(&ans);
            if (run_ai("这是一次连接测试，请只回复“连接成功”四个字。", &ans) == 0) print_ai_answer(ans.data);
            sb_free(&ans);
            if (eof()) return;
            ui_pause();
            continue;
        }
        if (g_db.count == 0) { ui_warn("当前没有学生数据"); ui_pause(); continue; }

        AnalysisContext ctx;
        if (analysis_init(&ctx, &g_db) != 0) return;
        StrBuf prompt, ans, local;
        sb_init(&prompt);
        sb_init(&ans);
        sb_init(&local);
        int ok = -1;
        if (ch == 1) {
            int i = pick_student("请输入学号或姓名：");
            if (i >= 0) {
                ai_build_student_prompt(&ctx, i, g_cfg.ai.anonymize, &prompt);
                analysis_student_full(&ctx, i, &local);
                ok = run_ai(prompt.data, &ans);
                if (ok == 0) print_ai_answer(ans.data);
            } else {
                ok = 1; /* 未选择学生，不显示兜底内容 */
            }
        } else if (ch == 2) {
            ai_build_class_prompt(&ctx, &prompt);
            analysis_class_text(&ctx, &local);
            ok = run_ai(prompt.data, &ans);
            if (ok == 0) {
                print_ai_answer(ans.data);
                sb_clear(&g_last_ai);
                sb_append(&g_last_ai, ans.data);
                ui_info("已记录本次整体分析，导出 HTML 报告时会自动附上。");
            }
        } else {
            char q[400];
            if (ui_read_line("请输入你的问题：", q, sizeof(q)) == 0 && q[0]) {
                ai_build_question_prompt(&ctx, q, &prompt);
                analysis_class_text(&ctx, &local);
                ok = run_ai(prompt.data, &ans);
                if (ok == 0) print_ai_answer(ans.data);
            } else {
                ok = 1;
            }
        }
        if (ok == -1) {
            ui_info("下面先给出本地规则分析结果：");
            printf("\n%s\n", local.data);
        }
        sb_free(&prompt);
        sb_free(&ans);
        sb_free(&local);
        analysis_free(&ctx);
        if (eof()) return;
        ui_pause();
    }
}

/* ======================= 6. 数据导入导出 ======================= */

static int save_as(const char *suggest) {
    char path[PATH_LEN], err[256];
    char prompt[PATH_LEN + 64];
    snprintf(prompt, sizeof(prompt), "保存路径 [%s]：", suggest);
    if (ui_read_line(prompt, path, sizeof(path)) != 0) return -1;
    if (!path[0]) str_copy(path, sizeof(path), suggest);
    if (storage_save_csv(&g_db, path, err, sizeof(err)) == 0) {
        ui_ok("已保存到 %s（%d 名学生）", path, g_db.count);
        return 0;
    }
    ui_err("%s", err);
    return -1;
}

static int save_current(void) {
    char err[256];
    if (!g_db.path[0]) return save_as("data/students.csv");
    if (storage_save_csv(&g_db, g_db.path, err, sizeof(err)) == 0) {
        ui_ok("已保存到 %s（旧文件备份为 .bak）", g_db.path);
        return 0;
    }
    ui_err("%s", err);
    return -1;
}

/* 有未保存修改时询问；返回 0 可以继续，-1 取消 */
static int confirm_discard(void) {
    if (!g_db.dirty) return 0;
    if (ui_confirm("当前数据有未保存的修改，先保存吗？(y/n)：")) return save_current();
    return 0;
}

static void load_file(const char *path) {
    LoadReport rep;
    Database tmp;
    db_init(&tmp);
    if (storage_load_csv(&tmp, path, &rep) != 0) {
        ui_err("%s", rep.message);
        db_free(&tmp);
        return;
    }
    db_free(&g_db);
    g_db = tmp;
    ui_ok("已读取 %s：%d 名学生，%d %s", path, rep.loaded, g_db.course_count, g_db.temporal ? "次考试" : "门课程");
    if (rep.skipped) ui_warn("跳过 %d 行（缺少学号或学号重复）", rep.skipped);
    if (rep.bad_values) ui_warn("%d 个单元格无法识别或超出范围，已按缺失处理", rep.bad_values);
}

static void import_uci(const char *path) {
    LoadReport rep;
    Database tmp;
    db_init(&tmp);
    if (storage_import_uci(&tmp, path, &rep) != 0) {
        ui_err("%s", rep.message);
        db_free(&tmp);
        return;
    }
    db_free(&g_db);
    g_db = tmp;
    ui_ok("已导入 UCI 数据：%d 名学生（G1/G2/G3 三次考试，满分 20，及格线 10）", rep.loaded);
    if (rep.skipped) ui_warn("跳过 %d 行格式不完整的数据", rep.skipped);
    if (rep.bad_values) ui_warn("%d 个单元格无法识别，已按缺失处理", rep.bad_values);
    ui_info("数据集来源：%s", g_db.source);
}

static void new_dataset(void) {
    if (confirm_discard() != 0) return;
    db_clear(&g_db);
    g_db.path[0] = '\0';
    ui_section("新建数据集");
    int fm;
    if (read_attr("满分", 1, 1000, 100, 1, &fm) != 0) return;
    g_db.full_mark = fm == ATTR_NONE ? 100 : fm;
    printf("  请依次输入课程名，直接回车结束（最多 %d 门）：\n", MAX_COURSES);
    while (g_db.course_count < MAX_COURSES) {
        char name[COURSE_NAME_LEN], prompt[64];
        snprintf(prompt, sizeof(prompt), "  课程 %d：", g_db.course_count + 1);
        if (ui_read_line(prompt, name, sizeof(name)) != 0 || !name[0]) break;
        if (strchr(name, ',') || strchr(name, '"')) { ui_err("课程名不能包含英文逗号或引号"); continue; }
        if (db_add_course(&g_db, name) == DB_ERR_DUP) ui_err("课程已存在");
    }
    g_db.dirty = 1;
    ui_ok("已新建数据集：%d 门课程。可以到“学生管理”中添加学生。", g_db.course_count);
}

static void menu_data(void) {
    for (;;) {
        show_header("数据导入导出");
        ui_menu_item("1", "打开 CSV 数据文件", "本系统格式，可用 Excel 编辑");
        ui_menu_item("2", "保存", g_db.path[0] ? g_db.path : "尚未指定路径");
        ui_menu_item("3", "另存为", "");
        ui_menu_item("4", "导入 UCI 真实数据集", "student-mat.csv / student-por.csv");
        ui_menu_item("5", "导出排名表 CSV", "");
        ui_menu_item("6", "导出 HTML 可视化报告", "浏览器打开，可打印");
        ui_menu_item("7", "新建空数据集", "自定义课程");
        ui_menu_item("0", "返回主菜单", "");
        int ch;
        if (ui_read_int("\n请选择：", 0, 7, 0, &ch) < 0 || ch == 0) return;
        char path[PATH_LEN], err[256];
        switch (ch) {
        case 1:
            if (confirm_discard() != 0) break;
            if (ui_read_line("文件路径（例如 data/demo.csv）：", path, sizeof(path)) == 0 && path[0]) load_file(path);
            break;
        case 2: save_current(); break;
        case 3: save_as(g_db.path[0] ? g_db.path : "data/students.csv"); break;
        case 4:
            if (confirm_discard() != 0) break;
            ui_info("数据集下载：https://archive.ics.uci.edu/dataset/320/student+performance");
            ui_info("解压后得到 student-mat.csv（数学，395 人）和 student-por.csv（葡萄牙语，649 人）");
            if (ui_read_line("文件路径：", path, sizeof(path)) == 0 && path[0]) {
                import_uci(path);
                if (g_db.count) ui_info("建议用“另存为”保存成本系统格式，之后可直接打开。");
            }
            break;
        case 5:
            if (ui_read_line("导出路径 [ranking.csv]：", path, sizeof(path)) != 0) break;
            if (!path[0]) str_copy(path, sizeof(path), "ranking.csv");
            if (storage_export_ranking(&g_db, path, err, sizeof(err)) == 0) ui_ok("已导出排名表：%s", path);
            else ui_err("%s", err);
            break;
        case 6: {
            if (ui_read_line("导出路径 [report.html]：", path, sizeof(path)) != 0) break;
            if (!path[0]) str_copy(path, sizeof(path), "report.html");
            AnalysisContext ctx;
            if (analysis_init(&ctx, &g_db) != 0) break;
            if (report_export_html(&ctx, path, g_last_ai.len ? g_last_ai.data : NULL, err, sizeof(err)) == 0)
                ui_ok("已导出报告：%s（用浏览器打开即可）%s", path, g_last_ai.len ? "，已附上 AI 整体分析" : "");
            else
                ui_err("%s", err);
            analysis_free(&ctx);
            break;
        }
        case 7: new_dataset(); break;
        }
        if (eof()) return;
        ui_pause();
    }
}

/* ======================= 7. 设置 ======================= */

static void course_manage(void) {
    for (;;) {
        ui_section("课程管理");
        for (int c = 0; c < g_db.course_count; c++) printf("   %d. %s\n", c + 1, g_db.courses[c]);
        if (!g_db.course_count) printf("   （暂无课程）\n");
        printf("\n");
        ui_menu_item("1", "添加课程", "");
        ui_menu_item("2", "重命名课程", "");
        ui_menu_item("3", "删除课程", "该课程所有成绩一并删除");
        ui_menu_item("0", "返回", "");
        int ch;
        if (ui_read_int("请选择：", 0, 3, 0, &ch) < 0 || ch == 0) return;
        char name[COURSE_NAME_LEN];
        int c;
        if (ch == 1) {
            if (read_text("新课程名", NULL, 1, name, sizeof(name)) != 0) return;
            int r = db_add_course(&g_db, name);
            if (r == DB_OK) ui_ok("已添加课程 %s", name);
            else if (r == DB_ERR_FULL) ui_err("课程数已达上限 %d", MAX_COURSES);
            else ui_err("课程名重复");
        } else if (g_db.course_count == 0) {
            ui_warn("暂无课程");
        } else if (ui_read_int("课程序号：", 1, g_db.course_count, 0, &c) == 0) {
            if (ch == 2) {
                if (read_text("新名称", g_db.courses[c - 1], 1, name, sizeof(name)) != 0) return;
                if (db_rename_course(&g_db, c - 1, name) == DB_OK) ui_ok("已重命名");
                else ui_err("名称重复");
            } else {
                char prompt[128];
                snprintf(prompt, sizeof(prompt), "确定删除课程“%s”及其全部成绩吗？(y/n)：", g_db.courses[c - 1]);
                if (ui_confirm(prompt)) { db_remove_course(&g_db, c - 1); ui_ok("已删除"); }
            }
        }
        if (eof()) return;
    }
}

static void dataset_params(void) {
    ui_section("数据集参数");
    int fm = (int)g_db.full_mark;
    if (read_attr("满分", 1, 1000, fm, 1, &fm) != 0) return;
    if (fm != ATTR_NONE && fm != (int)g_db.full_mark) {
        int over = 0;
        for (int i = 0; i < g_db.count; i++)
            for (int c = 0; c < g_db.course_count; c++)
                if (g_db.items[i].scores[c] > fm) over++;
        if (over) ui_err("有 %d 个成绩超过 %d 分，不能这样修改满分", over, fm);
        else { g_db.full_mark = fm; g_db.dirty = 1; }
    }
    /* 及格线 / 优秀线以“分”输入，内部按比例保存，满分变化时自动跟随 */
    double pass = db_pass_line(&g_db), exc = db_excellent_line(&g_db);
    if (read_score("及格线（分）", pass, 1, &pass) != 0) return;
    if (read_score("优秀线（分）", exc, 1, &exc) != 0) return;
    if (pass > 0 && exc > pass) {
        g_db.pass_ratio = pass / g_db.full_mark;
        g_db.excellent_ratio = exc / g_db.full_mark;
    } else {
        ui_err("需要 0 < 及格线 < 优秀线 ≤ 满分，保持原设置");
    }
    char yn[8], prompt[160];
    snprintf(prompt, sizeof(prompt), "各列是否为同一门课按时间先后的多次考试（用于趋势和回测）？[%s] (y/n)：",
             g_db.temporal ? "y" : "n");
    if (ui_read_line(prompt, yn, sizeof(yn)) != 0) return;
    if (yn[0] == 'y' || yn[0] == 'Y') g_db.temporal = 1;
    else if (yn[0] == 'n' || yn[0] == 'N') g_db.temporal = 0;
    char src[SOURCE_LEN];
    if (read_text("数据来源说明", g_db.source, 0, src, sizeof(src)) != 0) return;
    str_copy(g_db.source, SOURCE_LEN, src);
    g_db.dirty = 1;
    ui_ok("已更新");
}

static void menu_settings(void) {
    for (;;) {
        show_header("设置");
        char hint[PATH_LEN + 32];
        ui_menu_item("1", "课程管理", "添加 / 重命名 / 删除课程");
        snprintf(hint, sizeof(hint), "满分 %g，及格 %g，%s", g_db.full_mark, db_pass_line(&g_db),
                 g_db.temporal ? "阶段性考试" : "多门课程");
        ui_menu_item("2", "数据集参数", hint);
        ui_menu_item("3", "彩色显示", g_cfg.color ? "当前：开" : "当前：关");
        ui_menu_item("4", "ASCII 线条模式", g_cfg.ascii ? "当前：开" : "当前：关（表格错位时打开）");
        snprintf(hint, sizeof(hint), "当前：%s", g_cfg.data_file);
        ui_menu_item("5", "把当前文件设为默认", hint);
        ui_menu_item("0", "返回主菜单", "");
        int ch;
        if (ui_read_int("\n请选择：", 0, 5, 0, &ch) < 0 || ch == 0) return;
        if (ch == 1) course_manage();
        else if (ch == 2) dataset_params();
        else if (ch == 3) { g_cfg.color = !g_cfg.color; ui_set_color(g_cfg.color); config_save(&g_cfg, CONFIG_FILE); }
        else if (ch == 4) { g_cfg.ascii = !g_cfg.ascii; ui_set_ascii(g_cfg.ascii); config_save(&g_cfg, CONFIG_FILE); }
        else if (ch == 5) {
            if (!g_db.path[0]) ui_warn("当前数据还没有保存成文件");
            else {
                str_copy(g_cfg.data_file, PATH_LEN, g_db.path);
                if (config_save(&g_cfg, CONFIG_FILE) == 0) ui_ok("下次启动将自动打开 %s", g_db.path);
            }
            ui_pause();
        }
        if (eof()) return;
    }
}

/* ======================= 主菜单 ======================= */

static void main_menu(void) {
    for (;;) {
        show_header(NULL);
        ui_menu_item("1", "学生管理", "添加 / 修改 / 删除 / 查询");
        ui_menu_item("2", "成绩浏览与排序", "按平均分、单科、学号排序");
        ui_menu_item("3", "统计分析", "统计总表、分数段、班级对比");
        ui_menu_item("4", "学习分析与预警", "个人画像、风险名单、行为分析");
        ui_menu_item("5", "AI 智能分析", "接入大模型生成诊断与建议");
        ui_menu_item("6", "数据导入导出", "CSV、真实数据集、HTML 报告");
        ui_menu_item("7", "设置", "课程、显示、数据集参数");
        ui_menu_item("8", "打开网页界面", "在浏览器中录入、修改、搜索");
        ui_menu_item("0", "退出", g_db.dirty ? "有未保存的修改" : "");
        int ch;
        if (ui_read_int("\n请选择功能：", 0, 8, -1, &ch) < 0) break;
        if (ch == -1) continue;
        if (ch == 0) {
            if (g_db.dirty && ui_confirm("有未保存的修改，退出前保存吗？(y/n)：")) {
                if (save_current() != 0 && !ui_confirm("保存失败，仍然退出吗？(y/n)：")) continue;
            }
            break;
        }
        switch (ch) {
        case 1: menu_students(); break;
        case 2: menu_browse(); break;
        case 3: menu_stats(); break;
        case 4: menu_analysis(); break;
        case 5: menu_ai(); break;
        case 6: menu_data(); break;
        case 7: menu_settings(); break;
        case 8:
            web_run(&g_db, WEB_DEFAULT_PORT, 1);
            ui_pause();
            break;
        }
        if (eof()) break;
    }
    if (eof() && g_db.dirty) ui_warn("输入已结束，未保存的修改没有写入文件。");
    ui_info("再见！");
}

/* ======================= 命令行（批处理模式） ======================= */

static void usage(void) {
    printf("用法：sms [选项] [数据文件.csv]\n\n"
           "不带选项时进入交互菜单。批处理选项：\n"
           "  --import-uci FILE   导入 UCI Student Performance 真实数据（student-mat.csv 等）\n"
           "  --save FILE         保存为本系统 CSV 格式\n"
           "  --summary           在终端输出统计与分析摘要\n"
           "  --report FILE       导出 HTML 可视化报告\n"
           "  --ranking FILE      导出排名表 CSV\n"
#ifdef _WIN32
           "  --setup-deepseek    隐藏输入并测试 DeepSeek 密钥，成功后保存到 Windows 凭据管理器\n"
#endif
           "  --ai                导出报告前调用大模型生成整体分析（需要 API Key）\n"
           "  --web [端口]        直接启动网页界面（默认端口 8080），在浏览器中录入和修改数据\n"
           "  --no-browser        启动网页界面时不自动打开浏览器\n"
           "  --no-color          关闭彩色输出\n"
           "  --ascii             只用 ASCII 字符画线\n"
           "  -h, --help          显示本帮助\n\n"
           "示例：\n"
           "  sms data/demo.csv\n"
           "  sms --web\n"
           "  sms --import-uci student-mat.csv --save data/uci_mat.csv --summary --report uci_report.html\n");
}

int main(int argc, char **argv) {
#ifdef _WIN32
    if (argc == 2 && !strcmp(argv[1], "--setup-deepseek")) {
        ui_init(0, 0);
        return ai_setup_deepseek();
    }
#endif
    const char *data_file = NULL, *uci = NULL, *save = NULL, *report = NULL, *ranking = NULL;
    int summary = 0, use_ai = 0, no_color = 0, ascii = 0, web = 0, web_port = WEB_DEFAULT_PORT, browser = 1;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int has_next = i + 1 < argc;
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        else if (!strcmp(a, "--import-uci") && has_next) uci = argv[++i];
        else if (!strcmp(a, "--save") && has_next) save = argv[++i];
        else if (!strcmp(a, "--report") && has_next) report = argv[++i];
        else if (!strcmp(a, "--ranking") && has_next) ranking = argv[++i];
        else if (!strcmp(a, "--summary")) summary = 1;
        else if (!strcmp(a, "--ai")) use_ai = 1;
        else if (!strcmp(a, "--no-color")) no_color = 1;
        else if (!strcmp(a, "--ascii")) ascii = 1;
        else if (!strcmp(a, "--no-browser")) browser = 0;
        else if (!strcmp(a, "--web")) {
            web = 1;
            int pnum;
            if (has_next && parse_int(argv[i + 1], &pnum) == 0) {
                if (pnum < 1024 || pnum > 65535) { fprintf(stderr, "端口必须在 1024~65535 之间\n"); return 2; }
                web_port = pnum;
                i++;
            }
        }
        else if (a[0] == '-') { fprintf(stderr, "未知选项：%s\n\n", a); usage(); return 2; }
        else data_file = a;
    }

    config_load(&g_cfg, CONFIG_FILE);
    if (no_color) g_cfg.color = 0;
    if (ascii) g_cfg.ascii = 1;
    ui_init(g_cfg.color, g_cfg.ascii);
    db_init(&g_db);
    sb_init(&g_last_ai);

    int batch = save || report || ranking || summary;
    int rc = 0;

    if (uci) import_uci(uci);
    else {
        const char *f = data_file ? data_file : g_cfg.data_file;
        if (file_exists(f)) load_file(f);
        else if (data_file) { ui_err("找不到数据文件：%s", f); if (batch) return 1; }
        else ui_info("未找到默认数据文件 %s，可以在“数据导入导出”中打开或新建。", f);
    }

    if (web && !batch) {
        rc = web_run(&g_db, web_port, browser) == 0 ? 0 : 1;
    } else if (batch) {
        char err[512];
        AnalysisContext ctx;
        if (g_db.count == 0) { ui_err("没有可处理的数据"); rc = 1; goto done; }
        if (analysis_init(&ctx, &g_db) != 0) { rc = 1; goto done; }
        if (save) {
            if (storage_save_csv(&g_db, save, err, sizeof(err)) == 0) ui_ok("已保存：%s", save);
            else { ui_err("%s", err); rc = 1; }
        }
        if (summary) {
            StrBuf sb;
            sb_init(&sb);
            analysis_class_text(&ctx, &sb);
            printf("\n%s", sb.data);
            sb_free(&sb);
        }
        if (ranking) {
            if (storage_export_ranking(&g_db, ranking, err, sizeof(err)) == 0) ui_ok("已导出排名表：%s", ranking);
            else { ui_err("%s", err); rc = 1; }
        }
        if (report) {
            if (use_ai) {
                StrBuf prompt;
                sb_init(&prompt);
                ai_build_class_prompt(&ctx, &prompt);
                if (run_ai(prompt.data, &g_last_ai) != 0) sb_clear(&g_last_ai);
                sb_free(&prompt);
            }
            if (report_export_html(&ctx, report, g_last_ai.len ? g_last_ai.data : NULL, err, sizeof(err)) == 0)
                ui_ok("已导出报告：%s", report);
            else { ui_err("%s", err); rc = 1; }
        }
        analysis_free(&ctx);
    } else {
        main_menu();
    }
done:
    sb_free(&g_last_ai);
    db_free(&g_db);
    return rc;
}
