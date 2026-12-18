/*
 * analysis.h —— 学习分析：个人画像、风险预警、学习行为相关性、早期预警回测
 *
 * 这里的分析全部在本地完成、规则透明，既可以单独使用（离线模式），
 * 也会作为“上下文”提供给大模型，让 AI 的建议有数据依据。
 */
#ifndef SMS_ANALYSIS_H
#define SMS_ANALYSIS_H

#include "stats.h"
#include "student.h"
#include "util.h"

typedef enum { RISK_NONE = 0, RISK_WATCH = 1, RISK_MEDIUM = 2, RISK_HIGH = 3 } RiskLevel;

#define MAX_REASONS 8
#define REASON_LEN  128

typedef struct {
    const Database *db;
    int   *ranks;                 /* 每个学生的名次（0 = 无成绩） */
    int    ranked_n;              /* 有成绩、参与排名的人数 */
    double course_mean[MAX_COURSES];
    double course_std[MAX_COURSES];
    double abs_mean, abs_std;     /* 缺勤的均值与标准差 */
    int    abs_n;
} AnalysisContext;

typedef struct {
    int    index;
    int    valid_count;
    double avg, avg_pct;
    int    rank;
    double beat_pct;              /* 超过了百分之多少的同学 */
    int    fail_count;
    int    strongest, weakest;    /* 相对班级的强 / 弱项（-1 表示无） */
    double z_strong, z_weak;      /* 标准分 */
    int    has_trend;             /* temporal 数据才有趋势 */
    double trend_pct;             /* 每次考试平均变化（百分制分） */
    int    last_zero;             /* 末次成绩为 0（可能缺考） */
    int    risk_score;
    RiskLevel level;
    int    reason_count;
    char   reasons[MAX_REASONS][REASON_LEN];
} Profile;

typedef struct {
    const char *name;   /* 属性名 */
    int    n;
    double r;           /* 与平均分（百分制）的相关系数 */
    int    ok;
} AttrCorr;

typedef struct {
    int    ok;                    /* 只有 temporal 且至少两次考试时有效 */
    int    n;
    int    tp, fp, fn, tn;        /* 以“首次考试不及格”预测“末次考试不及格” */
    double precision, recall, accuracy;
    double reg_a, reg_b, r2, mae; /* 末次 ≈ a + b × 首次 */
    char   first_name[COURSE_NAME_LEN], last_name[COURSE_NAME_LEN];
} Backtest;

/* 分组均值：按属性取值分组后，每组学生平均分（百分制）的均值 */
#define GROUPS 5
typedef struct {
    const char *title;
    const char *labels[GROUPS];
    int    count[GROUPS];
    double mean_pct[GROUPS];
    int    groups;
} GroupMeans;

int  analysis_init(AnalysisContext *ctx, const Database *db);
void analysis_free(AnalysisContext *ctx);

void analysis_profile(const AnalysisContext *ctx, int index, Profile *p);
const char *risk_level_name(RiskLevel lv);

/* 风险名单：按风险分降序，返回人数（只含“需关注”及以上） */
int  analysis_risk_list(const AnalysisContext *ctx, int *out, int max);
void analysis_risk_counts(const AnalysisContext *ctx, int counts[4]);

/* 缺勤 / 学习时长 / 历史挂科 与成绩的相关性；返回有效属性个数 */
int  analysis_attr_correlations(const AnalysisContext *ctx, AttrCorr out[3]);
/* which: 0 = 学习时长等级，1 = 历史挂科，2 = 缺勤分段 */
void analysis_group_means(const AnalysisContext *ctx, int which, GroupMeans *g);

void analysis_backtest(const AnalysisContext *ctx, Backtest *bt);

/* 生成文字报告（离线分析结果，也用作 AI 的上下文）
 * include_identity = 0 时不写学号和姓名（发送给外部 API 时使用） */
void analysis_student_text(const AnalysisContext *ctx, int index, int include_identity, StrBuf *out);
void analysis_class_text(const AnalysisContext *ctx, StrBuf *out);
/* 本地规则建议；以及“画像 + 建议”的完整离线报告 */
void analysis_local_suggestions(const AnalysisContext *ctx, int index, StrBuf *out);
void analysis_student_full(const AnalysisContext *ctx, int index, StrBuf *out);

const char *studytime_label(int level);

#endif
