/*
 * stats.c —— 统计计算实现
 */
#include "stats.h"
#include "util.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static double bucket_edge(double pass, double excellent, int k) {
    /* k = 0..3：及格线、两个中间分界、优秀线 */
    return pass + (excellent - pass) * k / 3.0;
}

void stats_bucket_label(const Database *db, int b, char *buf, size_t size) {
    static const char *names[BUCKETS] = {"不及格", "及格", "中等", "良好", "优秀"};
    double p = db_pass_line(db), e = db_excellent_line(db);
    if (b == 0) snprintf(buf, size, "%s <%g", names[0], p);
    else if (b == BUCKETS - 1) snprintf(buf, size, "%s ≥%g", names[b], e);
    else snprintf(buf, size, "%s %g~%g", names[b], (int)(bucket_edge(p, e, b - 1) * 10 + 0.5) / 10.0,
                  (int)(bucket_edge(p, e, b) * 10 + 0.5) / 10.0);
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

void stats_summary(const double *v, int n, double pass_line, double excellent_line, Summary *out) {
    memset(out, 0, sizeof(*out));
    out->n = n;
    if (n <= 0) return;
    double *sorted = (double *)malloc((size_t)n * sizeof(double));
    double sum = 0;
    out->min = out->max = v[0];
    for (int i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < out->min) out->min = v[i];
        if (v[i] > out->max) out->max = v[i];
        if (v[i] >= pass_line - 1e-9) out->pass_n++;
        if (v[i] >= excellent_line - 1e-9) out->excellent_n++;
        if (sorted) sorted[i] = v[i];
    }
    out->mean = sum / n;
    double ss = 0;
    for (int i = 0; i < n; i++) ss += (v[i] - out->mean) * (v[i] - out->mean);
    /* 总体标准差（描述整个班级，不做样本推断） */
    out->std = sqrt(ss / n);
    if (sorted) {
        qsort(sorted, (size_t)n, sizeof(double), cmp_double);
        out->median = (n % 2) ? sorted[n / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) / 2.0;
        free(sorted);
    } else {
        out->median = out->mean;
    }
    out->pass_rate = (double)out->pass_n / n;
    out->excellent_rate = (double)out->excellent_n / n;
}

/* 收集一门课的有效成绩，调用者 free */
static double *collect_course(const Database *db, int course, int *n_out) {
    double *v = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    int n = 0;
    if (v)
        for (int i = 0; i < db->count; i++) {
            double s = db->items[i].scores[course];
            if (s >= 0) v[n++] = s;
        }
    *n_out = n;
    return v;
}

static double *collect_averages(const Database *db, int *n_out) {
    double *v = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    int n = 0;
    if (v)
        for (int i = 0; i < db->count; i++) {
            double a = student_average(db, &db->items[i]);
            if (a >= 0) v[n++] = a;
        }
    *n_out = n;
    return v;
}

void stats_course(const Database *db, int course, Summary *out) {
    int n;
    double *v = collect_course(db, course, &n);
    stats_summary(v, v ? n : 0, db_pass_line(db), db_excellent_line(db), out);
    free(v);
}

void stats_overall(const Database *db, Summary *out) {
    int n;
    double *v = collect_averages(db, &n);
    stats_summary(v, v ? n : 0, db_pass_line(db), db_excellent_line(db), out);
    free(v);
}

void stats_distribution(const double *v, int n, double pass_line, double excellent_line, int buckets[BUCKETS]) {
    for (int b = 0; b < BUCKETS; b++) buckets[b] = 0;
    double e1 = bucket_edge(pass_line, excellent_line, 1), e2 = bucket_edge(pass_line, excellent_line, 2);
    for (int i = 0; i < n; i++) {
        double x = v[i] + 1e-9;
        int b = x < pass_line ? 0 : x < e1 ? 1 : x < e2 ? 2 : x < excellent_line ? 3 : 4;
        buckets[b]++;
    }
}

void stats_course_distribution(const Database *db, int course, int buckets[BUCKETS]) {
    int n;
    double *v = collect_course(db, course, &n);
    stats_distribution(v, v ? n : 0, db_pass_line(db), db_excellent_line(db), buckets);
    free(v);
}

void stats_overall_distribution(const Database *db, int buckets[BUCKETS]) {
    int n;
    double *v = collect_averages(db, &n);
    stats_distribution(v, v ? n : 0, db_pass_line(db), db_excellent_line(db), buckets);
    free(v);
}

double stats_pearson(const double *x, const double *y, int n, int *ok) {
    *ok = 0;
    if (n < 3) return 0;
    double mx = 0, my = 0;
    for (int i = 0; i < n; i++) { mx += x[i]; my += y[i]; }
    mx /= n;
    my /= n;
    double sxy = 0, sxx = 0, syy = 0;
    for (int i = 0; i < n; i++) {
        sxy += (x[i] - mx) * (y[i] - my);
        sxx += (x[i] - mx) * (x[i] - mx);
        syy += (y[i] - my) * (y[i] - my);
    }
    if (sxx <= 1e-12 || syy <= 1e-12) return 0;
    *ok = 1;
    return sxy / sqrt(sxx * syy);
}

double stats_course_corr(const Database *db, int c1, int c2, int *n_out, int *ok) {
    double *x = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    double *y = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    int n = 0;
    double r = 0;
    *ok = 0;
    if (x && y) {
        for (int i = 0; i < db->count; i++) {
            double a = db->items[i].scores[c1], b = db->items[i].scores[c2];
            if (a >= 0 && b >= 0) { x[n] = a; y[n] = b; n++; }
        }
        r = stats_pearson(x, y, n, ok);
    }
    free(x);
    free(y);
    if (n_out) *n_out = n;
    return r;
}

int stats_linreg(const double *x, const double *y, int n, double *a, double *b) {
    if (n < 2) return -1;
    double mx = 0, my = 0;
    for (int i = 0; i < n; i++) { mx += x[i]; my += y[i]; }
    mx /= n;
    my /= n;
    double sxy = 0, sxx = 0;
    for (int i = 0; i < n; i++) {
        sxy += (x[i] - mx) * (y[i] - my);
        sxx += (x[i] - mx) * (x[i] - mx);
    }
    if (sxx <= 1e-12) return -1;
    *b = sxy / sxx;
    *a = my - *b * mx;
    return 0;
}

int stats_by_class(const Database *db, ClassStat *out, int max) {
    char (*names)[CLASS_LEN] = malloc((size_t)max * CLASS_LEN);
    if (!names) return 0;
    int nc = db_class_names(db, names, max);
    double *v = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    for (int k = 0; k < nc && v; k++) {
        ClassStat *cs = &out[k];
        memset(cs, 0, sizeof(*cs));
        str_copy(cs->name, CLASS_LEN, names[k]);
        int n = 0;
        for (int i = 0; i < db->count; i++) {
            if (strcmp(db->items[i].class_name, names[k]) != 0) continue;
            double a = student_average(db, &db->items[i]);
            if (a >= 0) v[n++] = a;
        }
        stats_summary(v, n, db_pass_line(db), db_excellent_line(db), &cs->avg);
        for (int c = 0; c < db->course_count; c++) {
            double sum = 0;
            int m = 0;
            for (int i = 0; i < db->count; i++) {
                const Student *s = &db->items[i];
                if (strcmp(s->class_name, names[k]) == 0 && s->scores[c] >= 0) {
                    sum += s->scores[c];
                    m++;
                }
            }
            cs->course_mean[c] = m ? sum / m : SCORE_NONE;
        }
    }
    free(v);
    free(names);
    return nc;
}
