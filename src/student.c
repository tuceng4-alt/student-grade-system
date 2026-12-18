/*
 * student.c —— 数据集的增删改查、排序与排名
 */
#include "student.h"
#include "util.h"

#include <stdlib.h>
#include <string.h>

void db_init(Database *db) {
    memset(db, 0, sizeof(*db));
    db->full_mark = 100.0;
    db->pass_ratio = 0.6;
    db->excellent_ratio = 0.9;
}

void db_free(Database *db) {
    free(db->items);
    db->items = NULL;
    db->count = db->capacity = 0;
}

void db_clear(Database *db) {
    db->count = 0;
    db->course_count = 0;
    db->full_mark = 100.0;
    db->pass_ratio = 0.6;
    db->excellent_ratio = 0.9;
    db->temporal = 0;
    db->source[0] = '\0';
}

void student_init(Student *s) {
    memset(s, 0, sizeof(*s));
    s->absences = s->studytime = s->failures = ATTR_NONE;
    for (int i = 0; i < MAX_COURSES; i++) s->scores[i] = SCORE_NONE;
}

static int db_grow(Database *db) {
    if (db->count < db->capacity) return DB_OK;
    int ncap = db->capacity ? db->capacity * 2 : 32;
    Student *p = (Student *)realloc(db->items, (size_t)ncap * sizeof(Student));
    if (!p) return DB_ERR_MEM;
    db->items = p;
    db->capacity = ncap;
    return DB_OK;
}

int db_add(Database *db, const Student *s) {
    if (!s || s->id[0] == '\0') return DB_ERR_ARG;
    if (db_find_by_id(db, s->id) >= 0) return DB_ERR_DUP;
    int r = db_grow(db);
    if (r != DB_OK) return r;
    db->items[db->count++] = *s;
    db->dirty = 1;
    return DB_OK;
}

int db_remove_at(Database *db, int index) {
    if (index < 0 || index >= db->count) return DB_ERR_ARG;
    memmove(&db->items[index], &db->items[index + 1],
            (size_t)(db->count - index - 1) * sizeof(Student));
    db->count--;
    db->dirty = 1;
    return DB_OK;
}

int db_find_by_id(const Database *db, const char *id) {
    for (int i = 0; i < db->count; i++)
        if (strcmp(db->items[i].id, id) == 0) return i;
    return -1;
}

int db_search(const Database *db, const char *keyword, int *out, int max) {
    int n = 0;
    for (int i = 0; i < db->count && n < max; i++) {
        const Student *s = &db->items[i];
        if (strstr(s->name, keyword) || strstr(s->id, keyword)) out[n++] = i;
    }
    return n;
}

int db_filter_class(const Database *db, const char *class_name, int *out, int max) {
    int n = 0;
    for (int i = 0; i < db->count && n < max; i++)
        if (strcmp(db->items[i].class_name, class_name) == 0) out[n++] = i;
    return n;
}

/* ---------------- 课程管理 ---------------- */

int db_add_course(Database *db, const char *name) {
    if (db->course_count >= MAX_COURSES) return DB_ERR_FULL;
    if (!name || !*name) return DB_ERR_ARG;
    for (int c = 0; c < db->course_count; c++)
        if (strcmp(db->courses[c], name) == 0) return DB_ERR_DUP;
    str_copy(db->courses[db->course_count], COURSE_NAME_LEN, name);
    for (int i = 0; i < db->count; i++) db->items[i].scores[db->course_count] = SCORE_NONE;
    db->course_count++;
    db->dirty = 1;
    return DB_OK;
}

int db_rename_course(Database *db, int course, const char *name) {
    if (course < 0 || course >= db->course_count || !name || !*name) return DB_ERR_ARG;
    for (int c = 0; c < db->course_count; c++)
        if (c != course && strcmp(db->courses[c], name) == 0) return DB_ERR_DUP;
    str_copy(db->courses[course], COURSE_NAME_LEN, name);
    db->dirty = 1;
    return DB_OK;
}

int db_remove_course(Database *db, int course) {
    if (course < 0 || course >= db->course_count) return DB_ERR_ARG;
    for (int c = course; c < db->course_count - 1; c++)
        memcpy(db->courses[c], db->courses[c + 1], COURSE_NAME_LEN);
    for (int i = 0; i < db->count; i++) {
        double *sc = db->items[i].scores;
        for (int c = course; c < db->course_count - 1; c++) sc[c] = sc[c + 1];
        sc[db->course_count - 1] = SCORE_NONE;
    }
    db->course_count--;
    db->dirty = 1;
    return DB_OK;
}

/* ---------------- 成绩计算 ---------------- */

int student_valid_count(const Database *db, const Student *s) {
    int n = 0;
    for (int c = 0; c < db->course_count; c++)
        if (s->scores[c] >= 0) n++;
    return n;
}

double student_total(const Database *db, const Student *s) {
    double t = 0;
    for (int c = 0; c < db->course_count; c++)
        if (s->scores[c] >= 0) t += s->scores[c];
    return t;
}

double student_average(const Database *db, const Student *s) {
    int n = student_valid_count(db, s);
    return n ? student_total(db, s) / n : SCORE_NONE;
}

double student_average_pct(const Database *db, const Student *s) {
    double a = student_average(db, s);
    if (a < 0 || db->full_mark <= 0) return SCORE_NONE;
    return a / db->full_mark * 100.0;
}

double db_pass_line(const Database *db) { return db->full_mark * db->pass_ratio; }
double db_excellent_line(const Database *db) { return db->full_mark * db->excellent_ratio; }

/* ---------------- 排序 ----------------
 * C 标准库的 qsort 没有用户上下文参数，这里用文件内静态变量传递，
 * 程序是单线程的，因此是安全的。 */

static const Database *g_sort_db;
static SortKey g_sort_key;
static int g_sort_course;
static int g_sort_desc;

static double sort_value(const Student *s) {
    if (g_sort_key == SORT_COURSE) return s->scores[g_sort_course];
    return student_average(g_sort_db, s);
}

static int cmp_indices(const void *a, const void *b) {
    const Student *sa = &g_sort_db->items[*(const int *)a];
    const Student *sb = &g_sort_db->items[*(const int *)b];
    int r = 0;
    if (g_sort_key == SORT_ID) {
        r = strcmp(sa->id, sb->id);
    } else if (g_sort_key == SORT_NAME) {
        r = strcmp(sa->name, sb->name);
    } else {
        double va = sort_value(sa), vb = sort_value(sb);
        /* 缺失成绩无论升降序都排在最后 */
        if (va < 0 && vb < 0) r = 0;
        else if (va < 0) return 1;
        else if (vb < 0) return -1;
        else r = (va > vb) - (va < vb);
    }
    if (g_sort_desc) r = -r;
    if (r == 0) r = strcmp(sa->id, sb->id); /* 稳定的次序：同分按学号 */
    return r;
}

void db_sorted_indices(const Database *db, SortKey key, int course, int desc, int *out) {
    for (int i = 0; i < db->count; i++) out[i] = i;
    g_sort_db = db;
    g_sort_key = key;
    g_sort_course = course;
    g_sort_desc = desc;
    qsort(out, (size_t)db->count, sizeof(int), cmp_indices);
}

void db_compute_ranks(const Database *db, int *out) {
    if (db->count == 0) return;
    int *idx = (int *)malloc((size_t)db->count * sizeof(int));
    if (!idx) {
        for (int i = 0; i < db->count; i++) out[i] = 0;
        return;
    }
    db_sorted_indices(db, SORT_AVERAGE, 0, 1, idx);
    double prev = -1e300;
    int rank = 0;
    for (int k = 0; k < db->count; k++) {
        const Student *s = &db->items[idx[k]];
        double avg = student_average(db, s);
        if (avg < 0) { out[idx[k]] = 0; continue; }
        /* 比较时容忍浮点误差 */
        if (k == 0 || avg < prev - 1e-9) rank = k + 1;
        out[idx[k]] = rank;
        prev = avg;
    }
    free(idx);
}

int db_class_names(const Database *db, char names[][CLASS_LEN], int max) {
    int n = 0;
    for (int i = 0; i < db->count; i++) {
        const char *c = db->items[i].class_name;
        int seen = 0;
        for (int k = 0; k < n; k++)
            if (strcmp(names[k], c) == 0) { seen = 1; break; }
        if (!seen && n < max) str_copy(names[n++], CLASS_LEN, c);
    }
    return n;
}
