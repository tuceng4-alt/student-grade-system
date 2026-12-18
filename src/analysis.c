/*
 * analysis.c —— 学习分析实现
 *
 * 风险评分规则（分数越高越需要关注）：
 *   平均分低于及格线                 +3
 *   每门（每次）不及格               +1（最多 +3）
 *   成绩下降趋势（每次跌 ≥5 百分制分） +2
 *   末次成绩为 0（可能缺考）          +1
 *   缺勤高于“平均值 + 1 个标准差”     +1
 *   有历史挂科                       +1
 *   每周学习时间 < 2 小时             +1
 * 等级：0 正常；1 需关注；2~4 中风险；≥5 高风险
 */
#include "analysis.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *unit_word(const Database *db) { return db->temporal ? "次考试" : "门课程"; }

const char *studytime_label(int level) {
    switch (level) {
    case 1: return "少于2小时";
    case 2: return "2~5小时";
    case 3: return "5~10小时";
    case 4: return "10小时以上";
    default: return "未知";
    }
}

const char *risk_level_name(RiskLevel lv) {
    switch (lv) {
    case RISK_HIGH: return "高风险";
    case RISK_MEDIUM: return "中风险";
    case RISK_WATCH: return "需关注";
    default: return "正常";
    }
}

int analysis_init(AnalysisContext *ctx, const Database *db) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->db = db;
    ctx->ranks = (int *)calloc((size_t)(db->count ? db->count : 1), sizeof(int));
    if (!ctx->ranks) return -1;
    db_compute_ranks(db, ctx->ranks);
    for (int i = 0; i < db->count; i++)
        if (ctx->ranks[i] > 0) ctx->ranked_n++;

    for (int c = 0; c < db->course_count; c++) {
        Summary s;
        stats_course(db, c, &s);
        ctx->course_mean[c] = s.mean;
        ctx->course_std[c] = s.std;
    }
    double sum = 0, ss = 0;
    for (int i = 0; i < db->count; i++)
        if (db->items[i].absences != ATTR_NONE) { sum += db->items[i].absences; ctx->abs_n++; }
    if (ctx->abs_n) {
        ctx->abs_mean = sum / ctx->abs_n;
        for (int i = 0; i < db->count; i++)
            if (db->items[i].absences != ATTR_NONE) {
                double d = db->items[i].absences - ctx->abs_mean;
                ss += d * d;
            }
        ctx->abs_std = sqrt(ss / ctx->abs_n);
    }
    return 0;
}

void analysis_free(AnalysisContext *ctx) {
    free(ctx->ranks);
    ctx->ranks = NULL;
}

static void add_reason(Profile *p, int score, const char *text) {
    p->risk_score += score;
    if (p->reason_count < MAX_REASONS) str_copy(p->reasons[p->reason_count++], REASON_LEN, text);
}

void analysis_profile(const AnalysisContext *ctx, int index, Profile *p) {
    const Database *db = ctx->db;
    const Student *s = &db->items[index];
    memset(p, 0, sizeof(*p));
    p->index = index;
    p->strongest = p->weakest = -1;
    p->valid_count = student_valid_count(db, s);
    p->avg = student_average(db, s);
    p->avg_pct = student_average_pct(db, s);
    p->rank = ctx->ranks[index];
    if (p->rank > 0 && ctx->ranked_n > 0) {
        /* 严格低于自己的人数占比 */
        int below = 0;
        for (int i = 0; i < db->count; i++)
            if (ctx->ranks[i] > p->rank) below++;
        p->beat_pct = 100.0 * below / ctx->ranked_n;
    }
    double pass = db_pass_line(db);
    for (int c = 0; c < db->course_count; c++) {
        double v = s->scores[c];
        if (v < 0) continue;
        if (v < pass - 1e-9) p->fail_count++;
        if (ctx->course_std[c] > 1e-9) {
            double z = (v - ctx->course_mean[c]) / ctx->course_std[c];
            if (p->strongest < 0 || z > p->z_strong) { p->strongest = c; p->z_strong = z; }
            if (p->weakest < 0 || z < p->z_weak) { p->weakest = c; p->z_weak = z; }
        }
    }
    if (p->strongest == p->weakest) p->weakest = -1; /* 只有一门有效成绩时不区分强弱 */

    /* 趋势：对 temporal 数据，用“考试序号 -> 百分制成绩”做线性回归，取斜率 */
    if (db->temporal) {
        double x[MAX_COURSES], y[MAX_COURSES], a, b;
        int n = 0, last = -1;
        for (int c = 0; c < db->course_count; c++)
            if (s->scores[c] >= 0) {
                x[n] = c;
                y[n] = s->scores[c] / db->full_mark * 100.0;
                n++;
                last = c;
            }
        if (stats_linreg(x, y, n, &a, &b) == 0) { p->has_trend = 1; p->trend_pct = b; }
        if (last >= 0 && s->scores[last] == 0) p->last_zero = 1;
    }

    /* ----- 风险评分 ----- */
    char buf[REASON_LEN];
    if (p->avg >= 0 && p->avg < pass - 1e-9) {
        snprintf(buf, sizeof(buf), "平均分 %.1f 低于及格线 %g", p->avg, pass);
        add_reason(p, 3, buf);
    }
    if (p->fail_count > 0) {
        snprintf(buf, sizeof(buf), "%d %s不及格", p->fail_count, unit_word(db));
        add_reason(p, p->fail_count > 3 ? 3 : p->fail_count, buf);
    }
    if (p->has_trend && p->trend_pct <= -5.0) {
        snprintf(buf, sizeof(buf), "成绩呈下降趋势（平均每次 %.1f 分，百分制）", p->trend_pct);
        add_reason(p, 2, buf);
    }
    if (p->last_zero) add_reason(p, 1, "末次成绩为 0，可能缺考或中途退出");
    if (s->absences != ATTR_NONE && ctx->abs_n >= 3 && s->absences > 0 &&
        s->absences > ctx->abs_mean + ctx->abs_std) {
        snprintf(buf, sizeof(buf), "缺勤 %d 次，明显高于平均（%.1f 次）", s->absences, ctx->abs_mean);
        add_reason(p, 1, buf);
    }
    if (s->failures != ATTR_NONE && s->failures > 0) {
        snprintf(buf, sizeof(buf), "有 %d 次历史挂科", s->failures);
        add_reason(p, 1, buf);
    }
    if (s->studytime == 1) add_reason(p, 1, "每周学习时间少于 2 小时");

    p->level = p->risk_score >= 5 ? RISK_HIGH : p->risk_score >= 2 ? RISK_MEDIUM
             : p->risk_score >= 1 ? RISK_WATCH : RISK_NONE;
}

/* ---------------- 风险名单 ---------------- */

static const AnalysisContext *g_ctx;
static int *g_scores;

static int cmp_risk(const void *a, const void *b) {
    int ia = *(const int *)a, ib = *(const int *)b;
    if (g_scores[ia] != g_scores[ib]) return g_scores[ib] - g_scores[ia];
    double va = student_average(g_ctx->db, &g_ctx->db->items[ia]);
    double vb = student_average(g_ctx->db, &g_ctx->db->items[ib]);
    return (va > vb) - (va < vb); /* 同分时平均分低的在前 */
}

int analysis_risk_list(const AnalysisContext *ctx, int *out, int max) {
    const Database *db = ctx->db;
    int *scores = (int *)malloc((size_t)(db->count ? db->count : 1) * sizeof(int));
    if (!scores) return 0;
    int n = 0;
    for (int i = 0; i < db->count; i++) {
        Profile p;
        analysis_profile(ctx, i, &p);
        scores[i] = p.risk_score;
        if (p.level >= RISK_WATCH && n < max) out[n++] = i;
    }
    g_ctx = ctx;
    g_scores = scores;
    qsort(out, (size_t)n, sizeof(int), cmp_risk);
    free(scores);
    return n;
}

void analysis_risk_counts(const AnalysisContext *ctx, int counts[4]) {
    for (int k = 0; k < 4; k++) counts[k] = 0;
    for (int i = 0; i < ctx->db->count; i++) {
        Profile p;
        analysis_profile(ctx, i, &p);
        counts[p.level]++;
    }
}

/* ---------------- 相关性与分组 ---------------- */

int analysis_attr_correlations(const AnalysisContext *ctx, AttrCorr out[3]) {
    const Database *db = ctx->db;
    static const char *names[3] = {"缺勤次数", "每周学习时长等级", "历史挂科次数"};
    double *x = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    double *y = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    int valid = 0;
    for (int k = 0; k < 3; k++) {
        out[k].name = names[k];
        out[k].n = 0;
        out[k].r = 0;
        out[k].ok = 0;
        if (!x || !y) continue;
        int n = 0;
        for (int i = 0; i < db->count; i++) {
            const Student *s = &db->items[i];
            int attr = k == 0 ? s->absences : k == 1 ? s->studytime : s->failures;
            double a = student_average_pct(db, s);
            if (attr == ATTR_NONE || a < 0) continue;
            x[n] = attr;
            y[n] = a;
            n++;
        }
        out[k].n = n;
        out[k].r = stats_pearson(x, y, n, &out[k].ok);
        if (out[k].ok) valid++;
    }
    free(x);
    free(y);
    return valid;
}

void analysis_group_means(const AnalysisContext *ctx, int which, GroupMeans *g) {
    const Database *db = ctx->db;
    memset(g, 0, sizeof(*g));
    double sum[GROUPS] = {0};
    if (which == 0) {
        g->title = "每周学习时长";
        g->groups = 4;
        g->labels[0] = "少于2小时"; g->labels[1] = "2~5小时";
        g->labels[2] = "5~10小时";  g->labels[3] = "10小时以上";
    } else if (which == 1) {
        g->title = "历史挂科次数";
        g->groups = 4;
        g->labels[0] = "0 次"; g->labels[1] = "1 次"; g->labels[2] = "2 次"; g->labels[3] = "3 次及以上";
    } else {
        g->title = "缺勤次数";
        g->groups = 5;
        g->labels[0] = "0 次"; g->labels[1] = "1~5 次"; g->labels[2] = "6~10 次";
        g->labels[3] = "11~20 次"; g->labels[4] = "20 次以上";
    }
    for (int i = 0; i < db->count; i++) {
        const Student *s = &db->items[i];
        double a = student_average_pct(db, s);
        if (a < 0) continue;
        int k = -1;
        if (which == 0 && s->studytime >= 1 && s->studytime <= 4) k = s->studytime - 1;
        else if (which == 1 && s->failures != ATTR_NONE) k = s->failures >= 3 ? 3 : s->failures;
        else if (which == 2 && s->absences != ATTR_NONE) {
            int v = s->absences;
            k = v == 0 ? 0 : v <= 5 ? 1 : v <= 10 ? 2 : v <= 20 ? 3 : 4;
        }
        if (k < 0) continue;
        g->count[k]++;
        sum[k] += a;
    }
    for (int k = 0; k < g->groups; k++) g->mean_pct[k] = g->count[k] ? sum[k] / g->count[k] : -1;
}

/* ---------------- 早期预警回测 ----------------
 * 问题：只看第一次考试，能多早、多准地发现期末会不及格的学生？
 * 这在真实数据上可以直接验证，体现“预警”规则的实际价值。 */

void analysis_backtest(const AnalysisContext *ctx, Backtest *bt) {
    const Database *db = ctx->db;
    memset(bt, 0, sizeof(*bt));
    if (!db->temporal || db->course_count < 2) return;
    int first = 0, last = db->course_count - 1;
    str_copy(bt->first_name, COURSE_NAME_LEN, db->courses[first]);
    str_copy(bt->last_name, COURSE_NAME_LEN, db->courses[last]);
    double pass = db_pass_line(db);
    double *x = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    double *y = (double *)malloc((size_t)(db->count ? db->count : 1) * sizeof(double));
    if (!x || !y) { free(x); free(y); return; }
    int n = 0;
    for (int i = 0; i < db->count; i++) {
        double f = db->items[i].scores[first], l = db->items[i].scores[last];
        if (f < 0 || l < 0) continue;
        int pred = f < pass - 1e-9, act = l < pass - 1e-9;
        if (pred && act) bt->tp++;
        else if (pred && !act) bt->fp++;
        else if (!pred && act) bt->fn++;
        else bt->tn++;
        x[n] = f;
        y[n] = l;
        n++;
    }
    bt->n = n;
    if (n >= 3) {
        bt->ok = 1;
        bt->precision = (bt->tp + bt->fp) ? (double)bt->tp / (bt->tp + bt->fp) : 0;
        bt->recall = (bt->tp + bt->fn) ? (double)bt->tp / (bt->tp + bt->fn) : 0;
        bt->accuracy = (double)(bt->tp + bt->tn) / n;
        if (stats_linreg(x, y, n, &bt->reg_a, &bt->reg_b) == 0) {
            double my = 0, ss_tot = 0, ss_res = 0, abs_err = 0;
            for (int i = 0; i < n; i++) my += y[i];
            my /= n;
            for (int i = 0; i < n; i++) {
                double pred = bt->reg_a + bt->reg_b * x[i];
                ss_res += (y[i] - pred) * (y[i] - pred);
                ss_tot += (y[i] - my) * (y[i] - my);
                abs_err += fabs(y[i] - pred);
            }
            bt->r2 = ss_tot > 1e-12 ? 1.0 - ss_res / ss_tot : 0;
            bt->mae = abs_err / n;
        }
    }
    free(x);
    free(y);
}

/* ---------------- 文字报告 ---------------- */

void analysis_student_text(const AnalysisContext *ctx, int index, int include_identity, StrBuf *out) {
    const Database *db = ctx->db;
    const Student *s = &db->items[index];
    Profile p;
    analysis_profile(ctx, index, &p);

    if (include_identity)
        sb_appendf(out, "学生：%s（学号 %s），班级：%s\n", s->name, s->id,
                   s->class_name[0] ? s->class_name : "未填写");
    else
        sb_appendf(out, "学生（已匿名），班级：%s\n", s->class_name[0] ? s->class_name : "未填写");

    sb_appendf(out, "成绩满分：%g 分；及格线：%g 分。\n", db->full_mark, db_pass_line(db));
    sb_append(out, "各科成绩（括号内为全体平均分）：\n");
    for (int c = 0; c < db->course_count; c++) {
        if (s->scores[c] >= 0)
            sb_appendf(out, "  - %s：%.1f（平均 %.1f）\n", db->courses[c], s->scores[c], ctx->course_mean[c]);
        else
            sb_appendf(out, "  - %s：缺失\n", db->courses[c]);
    }
    if (p.avg >= 0)
        sb_appendf(out, "平均分 %.1f（满分 %g），全体第 %d / %d 名，超过了 %.0f%% 的同学。\n", p.avg,
                   db->full_mark, p.rank, ctx->ranked_n, p.beat_pct);
    else
        sb_append(out, "暂无有效成绩。\n");

    if (p.strongest >= 0 && p.z_strong > 0.3)
        sb_appendf(out, "相对优势：%s（高于平均 %.1f 个标准差）。\n", db->courses[p.strongest], p.z_strong);
    if (p.weakest >= 0 && p.z_weak < -0.3)
        sb_appendf(out, "相对薄弱：%s（低于平均 %.1f 个标准差）。\n", db->courses[p.weakest], -p.z_weak);
    if (p.has_trend)
        sb_appendf(out, "成绩趋势：平均每次考试变化 %+.1f 分（百分制）。\n", p.trend_pct);

    if (s->absences != ATTR_NONE)
        sb_appendf(out, "缺勤：%d 次（全体平均 %.1f 次）。\n", s->absences, ctx->abs_mean);
    if (s->studytime != ATTR_NONE) sb_appendf(out, "每周学习时长：%s。\n", studytime_label(s->studytime));
    if (s->failures != ATTR_NONE) sb_appendf(out, "历史挂科：%d 次。\n", s->failures);

    sb_appendf(out, "风险等级：%s（风险分 %d）。", risk_level_name(p.level), p.risk_score);
    if (p.reason_count) {
        sb_append(out, "原因：");
        for (int k = 0; k < p.reason_count; k++) sb_appendf(out, "%s%s", k ? "；" : "", p.reasons[k]);
        sb_append(out, "。");
    }
    sb_append(out, "\n");
}

/* 本地规则给出的建议（离线时直接展示） */
void analysis_local_suggestions(const AnalysisContext *ctx, int index, StrBuf *out) {
    const Database *db = ctx->db;
    const Student *s = &db->items[index];
    Profile p;
    analysis_profile(ctx, index, &p);
    int k = 0;
    sb_append(out, "\n本地规则建议：\n");
    if (p.fail_count > 0) {
        sb_appendf(out, "  %d. 优先补上不及格的%s：", ++k, db->temporal ? "考试内容" : "科目");
        int first = 1;
        for (int c = 0; c < db->course_count; c++)
            if (s->scores[c] >= 0 && s->scores[c] < db_pass_line(db) - 1e-9) {
                sb_appendf(out, "%s%s", first ? "" : "、", db->courses[c]);
                first = 0;
            }
        sb_append(out, "。建议每周固定时间回顾基础概念，并配套练习巩固。\n");
    }
    if (p.weakest >= 0 && p.z_weak < -0.5)
        sb_appendf(out, "  %d. %s 相对薄弱，可整理错题，找出反复出错的知识点做针对性练习。\n", ++k,
                   db->courses[p.weakest]);
    if (p.has_trend && p.trend_pct <= -5.0)
        sb_appendf(out, "  %d. 成绩在下滑，建议和学生聊一聊，了解学习方法、作息或其他方面的原因。\n", ++k);
    if (p.last_zero) sb_appendf(out, "  %d. 末次成绩为 0，请先核实是否缺考或已退课。\n", ++k);
    if (s->absences != ATTR_NONE && ctx->abs_n >= 3 && s->absences > ctx->abs_mean + ctx->abs_std &&
        s->absences > 0)
        sb_appendf(out, "  %d. 缺勤偏多，建议关注出勤情况，缺课内容要及时补上。\n", ++k);
    if (s->studytime == 1)
        sb_appendf(out, "  %d. 课后学习时间偏少，可以从每天固定 30 分钟开始，逐步养成习惯。\n", ++k);
    if (p.strongest >= 0 && p.z_strong > 0.5)
        sb_appendf(out, "  %d. 继续保持 %s 的优势，可以把这门课里有效的学习方法迁移到其他科目。\n", ++k,
                   db->courses[p.strongest]);
    if (p.level == RISK_NONE && p.avg >= db_excellent_line(db) - (db_excellent_line(db) - db_pass_line(db)) / 6.0)
        sb_appendf(out, "  %d. 整体表现优秀，可以尝试拓展性学习、项目实践或学科竞赛。\n", ++k);
    if (k == 0) sb_append(out, "  整体平稳，保持现有节奏，定期复盘即可。\n");
}

void analysis_class_text(const AnalysisContext *ctx, StrBuf *out) {
    const Database *db = ctx->db;
    Summary all;
    stats_overall(db, &all);
    sb_appendf(out, "数据来源：%s\n", db->source[0] ? db->source : "本地录入");
    sb_appendf(out, "学生人数：%d；%s数：%d；满分 %g，及格线 %g，优秀线 %g。\n", db->count,
               db->temporal ? "考试" : "课程", db->course_count, db->full_mark, db_pass_line(db),
               db_excellent_line(db));
    if (db->temporal) sb_append(out, "说明：各列是同一门课按时间先后的多次考试。\n");
    sb_appendf(out, "学生平均分的分布：均值 %.2f，中位数 %.2f，标准差 %.2f，及格率 %.1f%%，优秀率 %.1f%%。\n",
               all.mean, all.median, all.std, all.pass_rate * 100, all.excellent_rate * 100);

    sb_append(out, "各科统计：\n");
    for (int c = 0; c < db->course_count; c++) {
        Summary s;
        stats_course(db, c, &s);
        sb_appendf(out, "  - %s：人数 %d，均值 %.2f，中位数 %.2f，标准差 %.2f，最高 %.1f，最低 %.1f，及格率 %.1f%%\n",
                   db->courses[c], s.n, s.mean, s.median, s.std, s.max, s.min, s.pass_rate * 100);
    }

    int buckets[BUCKETS];
    stats_overall_distribution(db, buckets);
    sb_append(out, "平均分分数段：");
    for (int b = 0; b < BUCKETS; b++) {
        char label[64];
        stats_bucket_label(db, b, label, sizeof(label));
        sb_appendf(out, "%s%s %d 人", b ? "，" : "", label, buckets[b]);
    }
    sb_append(out, "。\n");

    ClassStat cls[32];
    int nc = stats_by_class(db, cls, 32);
    if (nc > 1) {
        sb_append(out, "班级对比：\n");
        for (int k = 0; k < nc; k++)
            sb_appendf(out, "  - %s：%d 人，平均 %.2f，及格率 %.1f%%\n", cls[k].name, cls[k].avg.n,
                       cls[k].avg.mean, cls[k].avg.pass_rate * 100);
    }

    int counts[4];
    analysis_risk_counts(ctx, counts);
    sb_appendf(out, "风险分布：高风险 %d 人，中风险 %d 人，需关注 %d 人，正常 %d 人。\n", counts[RISK_HIGH],
               counts[RISK_MEDIUM], counts[RISK_WATCH], counts[RISK_NONE]);

    AttrCorr ac[3];
    if (analysis_attr_correlations(ctx, ac) > 0) {
        sb_append(out, "学习行为与平均分的相关系数（皮尔逊 r）：");
        int first = 1;
        for (int k = 0; k < 3; k++)
            if (ac[k].ok) {
                sb_appendf(out, "%s%s r=%.2f（n=%d）", first ? "" : "，", ac[k].name, ac[k].r, ac[k].n);
                first = 0;
            }
        sb_append(out, "。\n");
        for (int w = 0; w < 3; w++) {
            GroupMeans g;
            analysis_group_means(ctx, w, &g);
            int any = 0;
            for (int k = 0; k < g.groups; k++) any += g.count[k];
            if (!any) continue;
            sb_appendf(out, "  按%s分组的平均分（百分制）：", g.title);
            for (int k = 0; k < g.groups; k++)
                if (g.count[k]) sb_appendf(out, "%s %.1f（%d 人） ", g.labels[k], g.mean_pct[k], g.count[k]);
            sb_append(out, "\n");
        }
    }

    Backtest bt;
    analysis_backtest(ctx, &bt);
    if (bt.ok) {
        sb_appendf(out,
                   "早期预警回测：用“%s 不及格”预测“%s 不及格”，命中率（精确率）%.1f%%，召回率 %.1f%%，"
                   "准确率 %.1f%%（样本 %d）。线性回归：%s ≈ %.2f + %.2f × %s，R²=%.2f，平均绝对误差 %.2f 分。\n",
                   bt.first_name, bt.last_name, bt.precision * 100, bt.recall * 100, bt.accuracy * 100, bt.n,
                   bt.last_name, bt.reg_a, bt.reg_b, bt.first_name, bt.r2, bt.mae);
    }
}

/* 供界面层调用：画像 + 本地建议 */
void analysis_student_full(const AnalysisContext *ctx, int index, StrBuf *out) {
    analysis_student_text(ctx, index, 1, out);
    analysis_local_suggestions(ctx, index, out);
}
