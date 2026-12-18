/*
 * stats.h —— 统计计算：描述统计、分数段分布、相关系数、线性回归、班级对比
 */
#ifndef SMS_STATS_H
#define SMS_STATS_H

#include "student.h"

#include <stddef.h>

typedef struct {
    int    n;                /* 有效样本数 */
    double mean, median, std, min, max;
    int    pass_n, excellent_n;
    double pass_rate, excellent_rate;  /* 0~1 */
} Summary;

/* 分数段：[0,及格线) 三个等宽的中间段 [优秀线,满分]；默认即 <60 / 60~70 / 70~80 / 80~90 / ≥90 */
#define BUCKETS 5
/* 生成分数段名称，例如“及格 60~70” */
void stats_bucket_label(const Database *db, int b, char *buf, size_t size);

/* 对任意数组做描述统计；pass_line/excellent_line 用于计算及格率、优秀率 */
void stats_summary(const double *v, int n, double pass_line, double excellent_line, Summary *out);

/* 某门课程的统计（自动忽略缺失成绩） */
void stats_course(const Database *db, int course, Summary *out);
/* 以“每个学生的平均分”为样本的总体统计 */
void stats_overall(const Database *db, Summary *out);

/* 分数段分布：values 为原始分，按及格线与优秀线分桶 */
void stats_distribution(const double *v, int n, double pass_line, double excellent_line, int buckets[BUCKETS]);
void stats_course_distribution(const Database *db, int course, int buckets[BUCKETS]);
void stats_overall_distribution(const Database *db, int buckets[BUCKETS]);

/* 皮尔逊相关系数；样本少于 3 或方差为 0 时返回 0 并把 *ok 置 0 */
double stats_pearson(const double *x, const double *y, int n, int *ok);
/* 课程之间的相关系数（只用两门都有成绩的学生） */
double stats_course_corr(const Database *db, int c1, int c2, int *n_out, int *ok);

/* 最小二乘直线 y = a + b x，返回 0 成功 */
int stats_linreg(const double *x, const double *y, int n, double *a, double *b);

/* 班级对比 */
typedef struct {
    char    name[CLASS_LEN];
    Summary avg;               /* 以学生平均分为样本 */
    double  course_mean[MAX_COURSES];
} ClassStat;

/* 返回班级数 */
int stats_by_class(const Database *db, ClassStat *out, int max);

#endif
