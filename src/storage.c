/*
 * storage.c —— CSV 读写与真实数据导入
 */
#include "storage.h"
#include "util.h"

#include <stdlib.h>
#include <string.h>

/* ---------------- 读整个文件 ---------------- */

static char *read_all(const char *path, size_t *len_out) {
    FILE *f = u8_fopen(path, "rb");
    if (!f) return NULL;
    StrBuf sb;
    sb_init(&sb);
    char chunk[8192];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0) {
        if (sb_append_n(&sb, chunk, n) != 0) {
            fclose(f);
            sb_free(&sb);
            return NULL;
        }
    }
    fclose(f);
    if (len_out) *len_out = sb.len;
    return sb.data;
}

/* 跳过 UTF-8 BOM（Excel 另存为 CSV UTF-8 时会带上） */
static const char *skip_bom(const char *s) {
    if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
        return s + 3;
    return s;
}

/* ---------------- CSV 记录解析 ---------------- */

int csv_parse_record(const char **pp, char delim, char fields[][CSV_FIELD_LEN], int max_fields) {
    const char *p = *pp;
    if (*p == '\0') return -1;
    int nf = 0;
    size_t len = 0;
    int in_quotes = 0;
    if (max_fields > 0) fields[0][0] = '\0';

    for (;;) {
        char c = *p;
        if (in_quotes) {
            if (c == '\0') break; /* 未闭合的引号：容错，按结束处理 */
            if (c == '"') {
                if (p[1] == '"') { /* "" 表示一个引号字符 */
                    if (nf < max_fields && len + 1 < CSV_FIELD_LEN) fields[nf][len++] = '"';
                    p += 2;
                    continue;
                }
                in_quotes = 0;
                p++;
                continue;
            }
            if (nf < max_fields && len + 1 < CSV_FIELD_LEN) fields[nf][len++] = c;
            p++;
            continue;
        }
        if (c == '"') { in_quotes = 1; p++; continue; }
        if (c == delim || c == '\n' || c == '\r' || c == '\0') {
            if (nf < max_fields) {
                fields[nf][len] = '\0';
                str_trim(fields[nf]);
            }
            nf++;
            len = 0;
            if (c == delim) {
                p++;
                if (nf < max_fields) fields[nf][0] = '\0';
                continue;
            }
            /* 行结束：吃掉 \r\n */
            if (c == '\r') p++;
            if (*p == '\n') p++;
            break;
        }
        if (nf < max_fields && len + 1 < CSV_FIELD_LEN) fields[nf][len++] = c;
        p++;
    }
    *pp = p;
    return nf > max_fields ? max_fields : nf;
}

static int is_blank_record(char fields[][CSV_FIELD_LEN], int n) {
    for (int i = 0; i < n; i++)
        if (fields[i][0]) return 0;
    return 1;
}

/* ---------------- 列名映射 ---------------- */

enum { COL_ID, COL_NAME, COL_GENDER, COL_CLASS, COL_ABS, COL_STUDY, COL_FAIL, COL_FIXED_COUNT };

static const char *k_fixed_names[COL_FIXED_COUNT][3] = {
    {"学号", "id", "ID"},
    {"姓名", "name", "Name"},
    {"性别", "gender", "sex"},
    {"班级", "class", "Class"},
    {"缺勤", "absences", "缺勤次数"},
    {"学习时长等级", "studytime", "学习时间"},
    {"历史挂科", "failures", "挂科次数"},
};

static int fixed_column_of(const char *header) {
    for (int k = 0; k < COL_FIXED_COUNT; k++)
        for (int a = 0; a < 3; a++)
            if (strcmp(header, k_fixed_names[k][a]) == 0) return k;
    return -1;
}

static void parse_meta(Database *db, char fields[][CSV_FIELD_LEN], int n) {
    for (int i = 1; i < n; i++) {
        char *eq = strchr(fields[i], '=');
        if (!eq) continue;
        *eq = '\0';
        const char *key = fields[i], *val = eq + 1;
        double d;
        int v;
        if (strcmp(key, "full_mark") == 0 && parse_double(val, &d) == 0 && d > 0) db->full_mark = d;
        else if (strcmp(key, "temporal") == 0 && parse_int(val, &v) == 0) db->temporal = v ? 1 : 0;
        else if (strcmp(key, "pass_ratio") == 0 && parse_double(val, &d) == 0 && d > 0 && d < 1) db->pass_ratio = d;
        else if (strcmp(key, "excellent_ratio") == 0 && parse_double(val, &d) == 0 && d > 0 && d <= 1)
            db->excellent_ratio = d;
        else if (strcmp(key, "source") == 0) str_copy(db->source, SOURCE_LEN, val);
    }
}

static int parse_attr(const char *s, int *out, int *bad) {
    if (!s[0]) { *out = ATTR_NONE; return 0; }
    int v;
    if (parse_int(s, &v) != 0 || v < 0) { *out = ATTR_NONE; (*bad)++; return -1; }
    *out = v;
    return 0;
}

static double parse_score_cell(const char *s, double full_mark, int *bad) {
    if (!s[0]) return SCORE_NONE;
    double v;
    if (parse_double(s, &v) != 0 || v < 0 || v > full_mark) { (*bad)++; return SCORE_NONE; }
    return v;
}

/* ---------------- 读取本系统格式 ---------------- */

int storage_load_csv(Database *db, const char *path, LoadReport *rep) {
    memset(rep, 0, sizeof(*rep));
    size_t len;
    char *text = read_all(path, &len);
    if (!text) {
        snprintf(rep->message, sizeof(rep->message), "无法打开文件：%s", path);
        return -1;
    }
    static char fields[CSV_MAX_FIELDS][CSV_FIELD_LEN];
    const char *p = skip_bom(text);

    db_clear(db);
    int colmap[CSV_MAX_FIELDS]; /* 每列对应：固定列编号，或 100+课程下标，或 -1 忽略 */
    int ncols = 0, have_header = 0;

    int n;
    while ((n = csv_parse_record(&p, ',', fields, CSV_MAX_FIELDS)) >= 0) {
        if (is_blank_record(fields, n)) continue;
        if (fields[0][0] == '#') {
            if (strcmp(fields[0], "#meta") == 0) parse_meta(db, fields, n);
            continue;
        }
        if (!have_header) {
            ncols = n;
            int has_id = 0, has_name = 0;
            for (int i = 0; i < n; i++) {
                int k = fixed_column_of(fields[i]);
                if (k >= 0) {
                    colmap[i] = k;
                    if (k == COL_ID) has_id = 1;
                    if (k == COL_NAME) has_name = 1;
                } else if (fields[i][0] && db->course_count < MAX_COURSES) {
                    colmap[i] = 100 + db->course_count;
                    str_copy(db->courses[db->course_count++], COURSE_NAME_LEN, fields[i]);
                } else {
                    colmap[i] = -1;
                }
            }
            if (!has_id || !has_name) {
                snprintf(rep->message, sizeof(rep->message),
                         "表头缺少“学号”或“姓名”列，请检查文件格式");
                free(text);
                return -1;
            }
            have_header = 1;
            continue;
        }
        Student s;
        student_init(&s);
        for (int i = 0; i < n && i < ncols; i++) {
            int m = colmap[i];
            const char *v = fields[i];
            switch (m) {
            case COL_ID: str_copy(s.id, ID_LEN, v); break;
            case COL_NAME: str_copy(s.name, NAME_LEN, v); break;
            case COL_GENDER: str_copy(s.gender, GENDER_LEN, v); break;
            case COL_CLASS: str_copy(s.class_name, CLASS_LEN, v); break;
            case COL_ABS: parse_attr(v, &s.absences, &rep->bad_values); break;
            case COL_STUDY:
                parse_attr(v, &s.studytime, &rep->bad_values);
                if (s.studytime != ATTR_NONE && (s.studytime < 1 || s.studytime > 4)) {
                    s.studytime = ATTR_NONE;
                    rep->bad_values++;
                }
                break;
            case COL_FAIL: parse_attr(v, &s.failures, &rep->bad_values); break;
            default:
                if (m >= 100) s.scores[m - 100] = parse_score_cell(v, db->full_mark, &rep->bad_values);
                break;
            }
        }
        if (!s.id[0] || db_add(db, &s) != DB_OK) {
            rep->skipped++;
            continue;
        }
        rep->loaded++;
    }
    free(text);
    if (!have_header) {
        snprintf(rep->message, sizeof(rep->message), "文件为空或没有表头");
        return -1;
    }
    str_copy(db->path, PATH_LEN, path);
    db->dirty = 0;
    return 0;
}

/* ---------------- 写 CSV ---------------- */

void format_score(double v, char *buf, size_t size) {
    if (v < 0) { str_copy(buf, size, ""); return; }
    snprintf(buf, size, "%.2f", v);
    /* 去掉多余的 0 和小数点 */
    char *dot = strchr(buf, '.');
    if (dot) {
        char *end = buf + strlen(buf) - 1;
        while (end > dot && *end == '0') *end-- = '\0';
        if (end == dot) *end = '\0';
    }
}

static void write_field(FILE *f, const char *s) {
    if (strpbrk(s, ",\"\r\n")) {
        fputc('"', f);
        for (; *s; s++) {
            if (*s == '"') fputc('"', f);
            fputc(*s, f);
        }
        fputc('"', f);
    } else {
        fputs(s, f);
    }
}

static void write_attr(FILE *f, int v) {
    if (v != ATTR_NONE) fprintf(f, "%d", v);
}

int storage_save_csv(Database *db, const char *path, char *err, size_t errlen) {
    char tmp[PATH_LEN + 8], bak[PATH_LEN + 8];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    snprintf(bak, sizeof(bak), "%s.bak", path);

    FILE *f = u8_fopen(tmp, "wb");
    if (!f) {
        snprintf(err, errlen, "无法写入文件：%s（目录不存在或没有权限？）", path);
        return -1;
    }
    char num[32];
    fputs("\xEF\xBB\xBF", f); /* BOM，让 Excel 正确识别 UTF-8 */
    format_score(db->full_mark, num, sizeof(num));
    fprintf(f, "#meta,full_mark=%s,pass_ratio=%g,excellent_ratio=%g,temporal=%d,source=", num, db->pass_ratio,
            db->excellent_ratio, db->temporal);
    write_field(f, db->source);
    fputs("\r\n", f);

    fputs("学号,姓名,性别,班级,缺勤,学习时长等级,历史挂科", f);
    for (int c = 0; c < db->course_count; c++) {
        fputc(',', f);
        write_field(f, db->courses[c]);
    }
    fputs("\r\n", f);

    for (int i = 0; i < db->count; i++) {
        const Student *s = &db->items[i];
        write_field(f, s->id); fputc(',', f);
        write_field(f, s->name); fputc(',', f);
        write_field(f, s->gender); fputc(',', f);
        write_field(f, s->class_name); fputc(',', f);
        write_attr(f, s->absences); fputc(',', f);
        write_attr(f, s->studytime); fputc(',', f);
        write_attr(f, s->failures);
        for (int c = 0; c < db->course_count; c++) {
            format_score(s->scores[c], num, sizeof(num));
            fputc(',', f);
            fputs(num, f);
        }
        fputs("\r\n", f);
    }
    int bad = ferror(f);
    if (fclose(f) != 0 || bad) {
        u8_remove(tmp);
        snprintf(err, errlen, "写入失败（磁盘已满？）");
        return -1;
    }
    if (file_exists(path)) u8_rename(path, bak);
    if (u8_rename(tmp, path) != 0) {
        snprintf(err, errlen, "替换文件失败，新数据保存在 %s", tmp);
        return -1;
    }
    str_copy(db->path, PATH_LEN, path);
    db->dirty = 0;
    return 0;
}

/* ---------------- UCI Student Performance 导入 ----------------
 * 来源：P. Cortez & A. Silva (2008), UCI Machine Learning Repository, CC BY 4.0
 * 文件：student-mat.csv（数学）/ student-por.csv（葡萄牙语），分号分隔。 */

static int find_col(char header[][CSV_FIELD_LEN], int n, const char *name) {
    for (int i = 0; i < n; i++)
        if (strcmp(header[i], name) == 0) return i;
    return -1;
}

int storage_import_uci(Database *db, const char *path, LoadReport *rep) {
    memset(rep, 0, sizeof(*rep));
    char *text = read_all(path, NULL);
    if (!text) {
        snprintf(rep->message, sizeof(rep->message), "无法打开文件：%s", path);
        return -1;
    }
    const char *p = skip_bom(text);
    /* 根据第一行判断分隔符：原始文件为分号，有些镜像转成了逗号 */
    const char *eol = strpbrk(p, "\r\n");
    size_t first_len = eol ? (size_t)(eol - p) : strlen(p);
    char delim = (memchr(p, ';', first_len) != NULL) ? ';' : ',';

    static char header[CSV_MAX_FIELDS][CSV_FIELD_LEN];
    static char row[CSV_MAX_FIELDS][CSV_FIELD_LEN];
    int nh = csv_parse_record(&p, delim, header, CSV_MAX_FIELDS);
    int cg[3] = {find_col(header, nh, "G1"), find_col(header, nh, "G2"), find_col(header, nh, "G3")};
    if (nh <= 0 || cg[0] < 0 || cg[1] < 0 || cg[2] < 0) {
        snprintf(rep->message, sizeof(rep->message),
                 "没有找到 G1/G2/G3 列，这似乎不是 UCI Student Performance 数据文件");
        free(text);
        return -1;
    }
    int c_school = find_col(header, nh, "school"), c_sex = find_col(header, nh, "sex");
    int c_abs = find_col(header, nh, "absences"), c_study = find_col(header, nh, "studytime");
    int c_fail = find_col(header, nh, "failures");

    db_clear(db);
    db->full_mark = 20;
    /* 原论文的二分类以 G3 ≥ 10 为及格；五级制中 16~20 为最高等级 */
    db->pass_ratio = 0.5;
    db->excellent_ratio = 0.8;
    db->temporal = 1;
    const char *base = strrchr(path, '/');
    const char *base2 = strrchr(path, '\\');
    if (base2 > base) base = base2;
    base = base ? base + 1 : path;
    snprintf(db->source, SOURCE_LEN, "UCI Student Performance (%s), Cortez & Silva 2008, CC BY 4.0", base);
    str_copy(db->courses[0], COURSE_NAME_LEN, "G1第一阶段");
    str_copy(db->courses[1], COURSE_NAME_LEN, "G2第二阶段");
    str_copy(db->courses[2], COURSE_NAME_LEN, "G3期末");
    db->course_count = 3;

    int seq_gp = 0, seq_ms = 0, seq_other = 0;
    int n;
    while ((n = csv_parse_record(&p, delim, row, CSV_MAX_FIELDS)) >= 0) {
        if (is_blank_record(row, n)) continue;
        if (n < nh) { rep->skipped++; continue; }
        Student s;
        student_init(&s);
        const char *school = c_school >= 0 ? row[c_school] : "";
        int *seq = strcmp(school, "GP") == 0 ? &seq_gp : strcmp(school, "MS") == 0 ? &seq_ms : &seq_other;
        (*seq)++;
        /* 数据集是匿名的：用“学校代码+序号”作为学号，原始行序保持不变 */
        snprintf(s.id, ID_LEN, "%s%03d", school[0] ? school : "S", *seq);
        snprintf(s.name, NAME_LEN, "匿名-%s", s.id);
        str_copy(s.class_name, CLASS_LEN, school[0] ? school : "未知");
        if (c_sex >= 0) str_copy(s.gender, GENDER_LEN, strcmp(row[c_sex], "F") == 0 ? "女" :
                                                     strcmp(row[c_sex], "M") == 0 ? "男" : "");
        if (c_abs >= 0) parse_attr(row[c_abs], &s.absences, &rep->bad_values);
        if (c_study >= 0) parse_attr(row[c_study], &s.studytime, &rep->bad_values);
        if (c_fail >= 0) parse_attr(row[c_fail], &s.failures, &rep->bad_values);
        for (int g = 0; g < 3; g++) s.scores[g] = parse_score_cell(row[cg[g]], 20, &rep->bad_values);
        if (db_add(db, &s) != DB_OK) { rep->skipped++; continue; }
        rep->loaded++;
    }
    free(text);
    db->path[0] = '\0';  /* 导入的数据尚未保存为本系统格式 */
    db->dirty = 1;
    return 0;
}

/* ---------------- 排名导出 ---------------- */

int storage_export_ranking(const Database *db, const char *path, char *err, size_t errlen) {
    FILE *f = u8_fopen(path, "wb");
    if (!f) {
        snprintf(err, errlen, "无法写入文件：%s", path);
        return -1;
    }
    int *idx = (int *)malloc((size_t)(db->count ? db->count : 1) * sizeof(int));
    int *rank = (int *)malloc((size_t)(db->count ? db->count : 1) * sizeof(int));
    if (!idx || !rank) {
        free(idx); free(rank); fclose(f);
        snprintf(err, errlen, "内存不足");
        return -1;
    }
    db_sorted_indices(db, SORT_AVERAGE, 0, 1, idx);
    db_compute_ranks(db, rank);
    fputs("\xEF\xBB\xBF名次,学号,姓名,班级", f);
    for (int c = 0; c < db->course_count; c++) {
        fputc(',', f);
        write_field(f, db->courses[c]);
    }
    fputs(",总分,平均分\r\n", f);
    char num[32];
    for (int k = 0; k < db->count; k++) {
        const Student *s = &db->items[idx[k]];
        if (rank[idx[k]]) fprintf(f, "%d", rank[idx[k]]);
        fputc(',', f); write_field(f, s->id);
        fputc(',', f); write_field(f, s->name);
        fputc(',', f); write_field(f, s->class_name);
        for (int c = 0; c < db->course_count; c++) {
            format_score(s->scores[c], num, sizeof(num));
            fprintf(f, ",%s", num);
        }
        format_score(student_valid_count(db, s) ? student_total(db, s) : SCORE_NONE, num, sizeof(num));
        fprintf(f, ",%s", num);
        double avg = student_average(db, s);
        if (avg >= 0) fprintf(f, ",%.2f\r\n", avg);
        else fputs(",\r\n", f);
    }
    free(idx);
    free(rank);
    if (fclose(f) != 0) {
        snprintf(err, errlen, "写入失败");
        return -1;
    }
    return 0;
}
