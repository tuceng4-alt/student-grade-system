/*
 * report.c —— HTML 报告生成
 */
#include "report.h"
#include "storage.h"
#include "util.h"

#include <ctype.h>

#include <stdlib.h>
#include <string.h>

#define APP_VERSION_STR "1.0"

static void esc(FILE *f, const char *s) {
    for (; *s; s++) {
        switch (*s) {
        case '<': fputs("&lt;", f); break;
        case '>': fputs("&gt;", f); break;
        case '&': fputs("&amp;", f); break;
        case '"': fputs("&quot;", f); break;
        default: fputc(*s, f);
        }
    }
}

static const char *CSS =
    "*{box-sizing:border-box}body{margin:0;font-family:-apple-system,'Segoe UI','PingFang SC','Microsoft YaHei',sans-serif;"
    "background:#f5f6f8;color:#1f2329;line-height:1.6}"
    ".wrap{max-width:1040px;margin:0 auto;padding:32px 20px 48px}"
    "header h1{margin:0 0 4px;font-size:26px}header p{margin:0;color:#646a73;font-size:14px}"
    ".cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(170px,1fr));gap:12px;margin:24px 0}"
    ".card{background:#fff;border-radius:10px;padding:16px 18px;border:1px solid #e5e6eb}"
    ".card .k{font-size:13px;color:#646a73}.card .v{font-size:28px;font-weight:650;margin-top:2px}"
    ".card .v small{font-size:14px;font-weight:400;color:#8f959e;margin-left:4px}"
    "section{background:#fff;border:1px solid #e5e6eb;border-radius:10px;padding:20px 22px;margin:16px 0}"
    "section h2{font-size:18px;margin:0 0 4px}section .lead{color:#646a73;font-size:14px;margin:0 0 14px}"
    "table{width:100%;border-collapse:collapse;font-size:14px}"
    "th,td{padding:8px 10px;border-bottom:1px solid #eff0f1;text-align:right;white-space:nowrap}"
    "th{color:#646a73;font-weight:500;background:#fafafa}"
    "td.l,th.l{text-align:left}td.why{white-space:normal;text-align:left;min-width:260px}"
    ".scroll{overflow-x:auto}"
    ".row{display:grid;grid-template-columns:150px 1fr 110px;align-items:center;gap:12px;margin:7px 0;font-size:14px}"
    ".track{background:#f0f1f3;border-radius:6px;height:18px;overflow:hidden}"
    ".fill{height:100%;background:#3370ff;border-radius:6px}"
    ".fill.red{background:#f54a45}.fill.amber{background:#ff8800}.fill.green{background:#34c724}"
    ".num{text-align:right;color:#4e5969;font-variant-numeric:tabular-nums}"
    ".tag{display:inline-block;padding:1px 8px;border-radius:10px;font-size:12px;font-weight:500}"
    ".t3{background:#fde2e2;color:#c02d2d}.t2{background:#fff0dc;color:#b35f00}.t1{background:#e8f0ff;color:#245bdb}"
    ".fail{color:#d83931;font-weight:600}.good{color:#2a9d1e;font-weight:600}"
    ".ai{white-space:pre-wrap;background:#f7f8fa;border-radius:8px;padding:14px 16px;font-size:14.5px}"
    ".note{font-size:13px;color:#8f959e}"
    "footer{text-align:center;color:#8f959e;font-size:12px;margin-top:28px}"
    /* 成绩明细：搜索框 + 可展开的行 */
    ".search{display:flex;gap:12px;align-items:center;flex-wrap:wrap;margin:4px 0 12px}"
    ".search input{flex:1;min-width:220px;max-width:380px;padding:9px 12px;border:1px solid #c9cdd4;"
    "border-radius:8px;font-size:14px;outline:none}.search input:focus{border-color:#3370ff}"
    ".srow{cursor:pointer}.srow:hover td{background:#f5f8ff}.srow.open td{background:#eef3ff}"
    ".srow td:first-child::before{content:'\\25B8';color:#8f959e;margin-right:6px;font-size:11px}"
    ".srow.open td:first-child::before{content:'\\25BE'}"
    ".drow>td{background:#fafbfc;white-space:normal;text-align:left;padding:14px 18px}"
    ".dgrid{display:grid;grid-template-columns:minmax(240px,1fr) minmax(280px,1.3fr);gap:22px}"
    "@media(max-width:720px){.dgrid{grid-template-columns:1fr}}"
    ".dsum p{margin:4px 0;font-size:14px}.dsum b{color:#4e5969;font-weight:500;margin-right:6px}"
    ".crow{display:grid;grid-template-columns:120px 1fr 118px;gap:10px;align-items:center;margin:7px 0;font-size:13.5px}"
    ".ctrack{position:relative;background:#eceef1;border-radius:5px;height:14px}"
    ".cfill{height:100%;border-radius:5px;background:#3370ff}.cfill.red{background:#f54a45}.cfill.green{background:#34c724}"
    ".cmean{position:absolute;top:-3px;bottom:-3px;width:2px;background:#1f2329;border-radius:1px}"
    "@media print{.search{display:none}.srow td:first-child::before{content:''}}";

static void bar_row(FILE *f, const char *label, double value, double max, const char *cls,
                    const char *right) {
    double pct = max > 0 ? value / max * 100.0 : 0;
    if (pct > 100) pct = 100;
    fputs("<div class=\"row\"><div>", f);
    esc(f, label);
    fprintf(f, "</div><div class=\"track\"><div class=\"fill %s\" style=\"width:%.1f%%\"></div></div>"
               "<div class=\"num\">",
            cls, pct);
    esc(f, right);
    fputs("</div></div>\n", f);
}

static void score_td(FILE *f, double v, const Database *db) {
    if (v < 0) { fputs("<td class=\"note\">--</td>", f); return; }
    const char *cls = v < db_pass_line(db) - 1e-9 ? " class=\"fail\""
                    : v >= db_excellent_line(db) - 1e-9 ? " class=\"good\"" : "";
    fprintf(f, "<td%s>%g</td>", cls, v);
}

/* 只把 ASCII 字母转成小写，中文等多字节字符原样输出（供搜索匹配用） */
static void esc_lower(FILE *f, const char *s) {
    char buf[2] = {0, 0};
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        buf[0] = (char)(c < 0x80 ? tolower(c) : c);
        esc(f, buf);
    }
}

/* 单个学生的展开详情：基本信息、风险原因、各科与全体均值对比 */
static void write_student_detail(FILE *f, const AnalysisContext *ctx, int i, int colspan) {
    const Database *db = ctx->db;
    const Student *s = &db->items[i];
    Profile p;
    analysis_profile(ctx, i, &p);
    char num[32];

    fprintf(f, "<tr class=\"drow\" hidden><td colspan=\"%d\"><div class=\"dgrid\"><div class=\"dsum\">", colspan);
    if (p.rank > 0)
        fprintf(f, "<p><b>名次</b>%d / %d，超过了 %.0f%% 的同学</p>", p.rank, ctx->ranked_n, p.beat_pct);
    else
        fputs("<p><b>名次</b>暂无有效成绩</p>", f);
    if (p.avg >= 0) {
        format_score(student_total(db, s), num, sizeof(num));
        fprintf(f, "<p><b>平均分</b>%.2f（满分 %g）<b style=\"margin-left:14px\">总分</b>%s（%d %s）</p>", p.avg,
                db->full_mark, num, p.valid_count, db->temporal ? "次考试" : "门课程");
    }
    fputs("<p><b>基本信息</b>", f);
    esc(f, s->gender[0] ? s->gender : "性别未填");
    fputs(" · ", f);
    esc(f, s->class_name[0] ? s->class_name : "班级未填");
    fputs("</p>", f);
    if (s->absences != ATTR_NONE || s->studytime != ATTR_NONE || s->failures != ATTR_NONE) {
        fputs("<p><b>学习行为</b>", f);
        int first = 1;
        if (s->absences != ATTR_NONE) {
            fprintf(f, "缺勤 %d 次（全体平均 %.1f）", s->absences, ctx->abs_mean);
            first = 0;
        }
        if (s->studytime != ATTR_NONE) {
            fprintf(f, "%s每周学习%s", first ? "" : " · ", studytime_label(s->studytime));
            first = 0;
        }
        if (s->failures != ATTR_NONE) fprintf(f, "%s历史挂科 %d 次", first ? "" : " · ", s->failures);
        fputs("</p>", f);
    }
    if (p.strongest >= 0 && p.z_strong > 0.3) {
        fputs("<p><b>相对优势</b>", f);
        esc(f, db->courses[p.strongest]);
        fprintf(f, "（高于均值 %.1f 个标准差）</p>", p.z_strong);
    }
    if (p.weakest >= 0 && p.z_weak < -0.3) {
        fputs("<p><b>相对薄弱</b>", f);
        esc(f, db->courses[p.weakest]);
        fprintf(f, "（低于均值 %.1f 个标准差）</p>", -p.z_weak);
    }
    if (p.has_trend) fprintf(f, "<p><b>成绩趋势</b>平均每次 %+.1f 分（百分制）</p>", p.trend_pct);
    fprintf(f, "<p><b>风险等级</b><span class=\"tag t%d\">%s</span></p>", p.level, risk_level_name(p.level));
    if (p.reason_count) {
        fputs("<p><b>原因</b>", f);
        for (int r = 0; r < p.reason_count; r++) {
            if (r) fputs("；", f);
            esc(f, p.reasons[r]);
        }
        fputs("</p>", f);
    }
    fputs("</div><div>", f);
    fputs("<p class=\"note\" style=\"margin:0 0 6px\">条形为本人成绩，黑色竖线为全体均值</p>", f);
    for (int c = 0; c < db->course_count; c++) {
        double v = s->scores[c], mean = ctx->course_mean[c];
        double w = v >= 0 ? v / db->full_mark * 100 : 0, m = mean / db->full_mark * 100;
        const char *cls = v < 0 ? "" : v < db_pass_line(db) - 1e-9 ? "red" : v >= db_excellent_line(db) - 1e-9 ? "green" : "";
        fputs("<div class=\"crow\"><span>", f);
        esc(f, db->courses[c]);
        fprintf(f, "</span><div class=\"ctrack\"><div class=\"cfill %s\" style=\"width:%.1f%%\"></div>"
                   "<div class=\"cmean\" style=\"left:%.1f%%\"></div></div><span class=\"num\">",
                cls, w, m);
        if (v >= 0) {
            format_score(v, num, sizeof(num));
            fprintf(f, "%s · 均 %.1f", num, mean);
        } else {
            fprintf(f, "缺失 · 均 %.1f", mean);
        }
        fputs("</span></div>", f);
    }
    fputs("</div></div></td></tr>\n", f);
}

/* 全部学生的成绩明细表：按平均分排序，可按姓名 / 学号搜索，点击一行展开详情 */
static void write_detail_section(FILE *f, const AnalysisContext *ctx, int *idx) {
    const Database *db = ctx->db;
    int colspan = 4 + db->course_count + 3;
    db_sorted_indices(db, SORT_AVERAGE, 0, 1, idx);

    fprintf(f, "<section id=\"detail\"><h2>学生成绩明细</h2><p class=\"lead\">共 %d 名学生，按平均分从高到低排列。"
               "输入姓名或学号即可搜索，点击任意一行可展开该生的详细分析。</p>\n", db->count);
    fprintf(f, "<div class=\"search\"><input id=\"q\" type=\"search\" autocomplete=\"off\" "
               "placeholder=\"输入姓名或学号，例如：%s\" aria-label=\"按姓名或学号搜索\">"
               "<span id=\"cnt\" class=\"note\">共 %d 人</span></div>\n",
            db->count ? db->items[idx[0]].id : "2024001", db->count);
    fputs("<div class=\"scroll\"><table id=\"detail-table\"><thead><tr><th>名次</th><th class=\"l\">学号</th>"
          "<th class=\"l\">姓名</th><th class=\"l\">班级</th>", f);
    for (int c = 0; c < db->course_count; c++) {
        fputs("<th>", f);
        esc(f, db->courses[c]);
        fputs("</th>", f);
    }
    fputs("<th>总分</th><th>平均分</th><th class=\"l\">风险</th></tr></thead><tbody>\n", f);

    char num[32];
    for (int k = 0; k < db->count; k++) {
        int i = idx[k];
        const Student *s = &db->items[i];
        Profile p;
        analysis_profile(ctx, i, &p);
        fputs("<tr class=\"srow\" tabindex=\"0\" data-id=\"", f);
        esc_lower(f, s->id);
        fputs("\" data-k=\"", f);
        esc_lower(f, s->id);
        fputs(" ", f);
        esc_lower(f, s->name);
        fputs("\"><td>", f);
        if (p.rank) fprintf(f, "%d", p.rank);
        else fputs("-", f);
        fputs("</td><td class=\"l\">", f); esc(f, s->id);
        fputs("</td><td class=\"l\">", f); esc(f, s->name);
        fputs("</td><td class=\"l\">", f); esc(f, s->class_name);
        fputs("</td>", f);
        for (int c = 0; c < db->course_count; c++) score_td(f, s->scores[c], db);
        if (p.avg >= 0) {
            format_score(student_total(db, s), num, sizeof(num));
            fprintf(f, "<td>%s</td><td><b>%.2f</b></td>", num, p.avg);
        } else {
            fputs("<td>--</td><td>--</td>", f);
        }
        if (p.level == RISK_NONE) fputs("<td class=\"l note\">正常</td></tr>\n", f);
        else fprintf(f, "<td class=\"l\"><span class=\"tag t%d\">%s</span></td></tr>\n", p.level, risk_level_name(p.level));
        write_student_detail(f, ctx, i, colspan);
    }
    fprintf(f, "<tr id=\"none\" hidden><td colspan=\"%d\" class=\"note\" style=\"text-align:center;padding:18px\">"
               "没有找到匹配的学生，请检查姓名或学号</td></tr>\n", colspan);
    fputs("</tbody></table></div></section>\n", f);

    /* 搜索与展开：纯原生 JavaScript，不依赖网络，离线打开同样可用 */
    fputs("<script>(function(){"
          "var q=document.getElementById('q'),cnt=document.getElementById('cnt'),none=document.getElementById('none');"
          "var rows=[].slice.call(document.querySelectorAll('#detail-table .srow'));"
          "function setOpen(r,open){r.nextElementSibling.hidden=!open;r.classList.toggle('open',open);}"
          "rows.forEach(function(r){"
          "r.addEventListener('click',function(){setOpen(r,r.nextElementSibling.hidden);});"
          "r.addEventListener('keydown',function(e){if(e.key==='Enter'){setOpen(r,r.nextElementSibling.hidden);}});});"
          "function filter(){var v=q.value.trim().toLowerCase(),n=0,only=null,exact=null;"
          "rows.forEach(function(r){var ok=!v||r.getAttribute('data-k').indexOf(v)>=0;r.hidden=!ok;"
          "if(!ok){setOpen(r,false);}else{n++;only=r;if(r.getAttribute('data-id')===v){exact=r;}}});"
          "none.hidden=n>0;cnt.textContent=v?('找到 '+n+' 人'):('共 '+rows.length+' 人');"
          "if(v&&(n===1||exact)){setOpen(exact||only,true);}}"
          "q.addEventListener('input',filter);"
          "})();</script>\n", f);
}

int report_export_html(const AnalysisContext *ctx, const char *path, const char *ai_text, char *err,
                       size_t errlen) {
    const Database *db = ctx->db;
    FILE *f = u8_fopen(path, "wb");
    if (!f) {
        snprintf(err, errlen, "无法写入文件：%s", path);
        return -1;
    }
    char when[32], buf[128];
    now_string(when, sizeof(when));
    Summary all;
    stats_overall(db, &all);
    int risk[4];
    analysis_risk_counts(ctx, risk);
    const char *unit = db->temporal ? "次考试" : "门课程";

    fputs("<!DOCTYPE html>\n<html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
          "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
          "<title>学生成绩分析报告</title><style>", f);
    fputs(CSS, f);
    fputs("</style></head><body><div class=\"wrap\">\n", f);

    /* ---- 标题 ---- */
    fputs("<header><h1>学生成绩分析报告</h1><p>数据来源：", f);
    esc(f, db->source[0] ? db->source : "本地录入");
    fprintf(f, " · %d 名学生 · %d %s · 满分 %g · 生成于 %s</p></header>\n", db->count, db->course_count,
            unit, db->full_mark, when);

    /* ---- 指标卡 ---- */
    fputs("<div class=\"cards\">", f);
    fprintf(f, "<div class=\"card\"><div class=\"k\">学生人数</div><div class=\"v\">%d</div></div>", db->count);
    fprintf(f, "<div class=\"card\"><div class=\"k\">平均分</div><div class=\"v\">%.1f<small>/ %g</small></div></div>",
            all.mean, db->full_mark);
    fprintf(f, "<div class=\"card\"><div class=\"k\">及格率（按平均分）</div><div class=\"v\">%.1f%%</div></div>",
            all.pass_rate * 100);
    fprintf(f, "<div class=\"card\"><div class=\"k\">优秀率（≥%g 分）</div><div class=\"v\">%.1f%%</div></div>",
            db_excellent_line(db), all.excellent_rate * 100);
    fprintf(f, "<div class=\"card\"><div class=\"k\">高 / 中风险</div><div class=\"v\">%d<small>/ %d 人</small></div></div>",
            risk[RISK_HIGH], risk[RISK_MEDIUM]);
    fputs("</div>\n", f);

    /* ---- 分数段 ---- */
    int buckets[BUCKETS], maxb = 1;
    stats_overall_distribution(db, buckets);
    for (int b = 0; b < BUCKETS; b++) if (buckets[b] > maxb) maxb = buckets[b];
    fprintf(f, "<section><h2>平均分分数段分布</h2><p class=\"lead\">每位学生取各科（各次）有效成绩的平均分；及格线 %g，优秀线 %g。</p>\n",
            db_pass_line(db), db_excellent_line(db));
    static const char *bucket_cls[BUCKETS] = {"red", "amber", "", "", "green"};
    for (int b = 0; b < BUCKETS; b++) {
        snprintf(buf, sizeof(buf), "%d 人 · %.1f%%", buckets[b], all.n ? 100.0 * buckets[b] / all.n : 0);
        char label[64];
        stats_bucket_label(db, b, label, sizeof(label));
        bar_row(f, label, buckets[b], maxb, bucket_cls[b], buf);
    }
    fputs("</section>\n", f);

    /* ---- 各科统计 ---- */
    fprintf(f, "<section><h2>各%s统计</h2><p class=\"lead\">条形长度表示平均分占满分的比例。</p>\n",
            db->temporal ? "次考试" : "科");
    for (int c = 0; c < db->course_count; c++) {
        Summary s;
        stats_course(db, c, &s);
        snprintf(buf, sizeof(buf), "均分 %.1f", s.mean);
        bar_row(f, db->courses[c], s.mean, db->full_mark, s.mean < db_pass_line(db) ? "red" : "", buf);
    }
    fputs("<div class=\"scroll\" style=\"margin-top:14px\"><table><tr><th class=\"l\">名称</th><th>人数</th><th>均值</th>"
          "<th>中位数</th><th>标准差</th><th>最高</th><th>最低</th><th>及格率</th><th>优秀率</th></tr>\n", f);
    for (int c = 0; c < db->course_count; c++) {
        Summary s;
        stats_course(db, c, &s);
        fputs("<tr><td class=\"l\">", f);
        esc(f, db->courses[c]);
        fprintf(f, "</td><td>%d</td><td>%.2f</td><td>%.2f</td><td>%.2f</td><td>%g</td><td>%g</td>"
                   "<td>%.1f%%</td><td>%.1f%%</td></tr>\n",
                s.n, s.mean, s.median, s.std, s.max, s.min, s.pass_rate * 100, s.excellent_rate * 100);
    }
    fputs("</table></div></section>\n", f);

    /* ---- 班级对比 ---- */
    ClassStat cls[32];
    int nc = stats_by_class(db, cls, 32);
    if (nc > 1) {
        fputs("<section><h2>班级对比</h2><p class=\"lead\">各班学生平均分的均值与及格率。</p>\n", f);
        for (int k = 0; k < nc; k++) {
            snprintf(buf, sizeof(buf), "%.1f · 及格 %.0f%%", cls[k].avg.mean, cls[k].avg.pass_rate * 100);
            bar_row(f, cls[k].name, cls[k].avg.mean, db->full_mark, "", buf);
        }
        fputs("</section>\n", f);
    }

    /* ---- 学习行为 ---- */
    AttrCorr ac[3];
    if (analysis_attr_correlations(ctx, ac) > 0) {
        fputs("<section><h2>学习行为与成绩</h2><p class=\"lead\">按学习行为分组，比较各组学生的平均分（百分制）。"
              "相关不等于因果，仅作为关注线索。</p>\n", f);
        for (int w = 0; w < 3; w++) {
            GroupMeans g;
            analysis_group_means(ctx, w, &g);
            int any = 0;
            for (int k = 0; k < g.groups; k++) any += g.count[k];
            if (!any) continue;
            fprintf(f, "<h3 style=\"font-size:15px;margin:16px 0 6px\">%s</h3>\n", g.title);
            for (int k = 0; k < g.groups; k++) {
                if (!g.count[k]) continue;
                snprintf(buf, sizeof(buf), "%.1f 分 · %d 人", g.mean_pct[k], g.count[k]);
                bar_row(f, g.labels[k], g.mean_pct[k], 100, g.mean_pct[k] < db->pass_ratio * 100 ? "red" : "", buf);
            }
        }
        fputs("<p class=\"note\" style=\"margin-top:12px\">皮尔逊相关系数：", f);
        int first = 1;
        for (int k = 0; k < 3; k++)
            if (ac[k].ok) {
                fprintf(f, "%s%s r = %.2f（n = %d）", first ? "" : "；", ac[k].name, ac[k].r, ac[k].n);
                first = 0;
            }
        fputs("</p></section>\n", f);
    }

    /* ---- 早期预警回测 ---- */
    Backtest bt;
    analysis_backtest(ctx, &bt);
    if (bt.ok) {
        fputs("<section><h2>早期预警回测</h2><p class=\"lead\">如果只看第一次考试，能多准确地提前发现期末不及格的学生？</p>\n", f);
        fputs("<table><tr><th class=\"l\"></th><th>期末实际不及格</th><th>期末实际及格</th></tr>", f);
        fprintf(f, "<tr><td class=\"l\">首次考试不及格（预警）</td><td>%d</td><td>%d</td></tr>", bt.tp, bt.fp);
        fprintf(f, "<tr><td class=\"l\">首次考试及格</td><td>%d</td><td>%d</td></tr></table>\n", bt.fn, bt.tn);
        fprintf(f, "<p>预警命中率（精确率）<b>%.1f%%</b>，覆盖了 <b>%.1f%%</b> 的期末不及格学生（召回率），"
                   "整体准确率 %.1f%%，样本 %d 人。</p>\n",
                bt.precision * 100, bt.recall * 100, bt.accuracy * 100, bt.n);
        fputs("<p class=\"note\">线性回归：", f);
        esc(f, bt.last_name);
        fprintf(f, " ≈ %.2f + %.2f × ", bt.reg_a, bt.reg_b);
        esc(f, bt.first_name);
        fprintf(f, "，R² = %.2f，平均绝对误差 %.2f 分。</p></section>\n", bt.r2, bt.mae);
    }

    /* ---- 风险名单 ---- */
    int *idx = (int *)malloc((size_t)(db->count ? db->count : 1) * sizeof(int));
    if (idx) {
        int n = analysis_risk_list(ctx, idx, db->count);
        fprintf(f, "<section><h2>风险预警名单</h2><p class=\"lead\">共 %d 人需要关注，以下按风险分从高到低列出前 %d 人。</p>\n",
                n, n < 20 ? n : 20);
        if (n > 0) {
            fputs("<div class=\"scroll\"><table><tr><th class=\"l\">学号</th><th class=\"l\">姓名</th><th class=\"l\">班级</th>"
                  "<th>平均分</th><th class=\"l\">等级</th><th class=\"l\">原因</th></tr>\n", f);
            for (int k = 0; k < n && k < 20; k++) {
                Profile p;
                analysis_profile(ctx, idx[k], &p);
                const Student *s = &db->items[idx[k]];
                fputs("<tr><td class=\"l\">", f); esc(f, s->id);
                fputs("</td><td class=\"l\">", f); esc(f, s->name);
                fputs("</td><td class=\"l\">", f); esc(f, s->class_name);
                fputs("</td>", f);
                score_td(f, p.avg >= 0 ? ((int)(p.avg * 10 + 0.5)) / 10.0 : -1, db);
                fprintf(f, "<td class=\"l\"><span class=\"tag t%d\">%s</span></td><td class=\"why\">", p.level,
                        risk_level_name(p.level));
                for (int r = 0; r < p.reason_count; r++) {
                    if (r) fputs("；", f);
                    esc(f, p.reasons[r]);
                }
                fputs("</td></tr>\n", f);
            }
            fputs("</table></div>\n", f);
        }
        fputs("</section>\n", f);

        /* ---- 全部学生成绩明细（可搜索、可展开） ---- */
        write_detail_section(f, ctx, idx);
        free(idx);
    }

    /* ---- AI ---- */
    fputs("<section><h2>AI 智能分析</h2>", f);
    if (ai_text && *ai_text) {
        fputs("<p class=\"lead\">以下内容由大模型根据上方统计摘要生成（未发送学生姓名与学号），请结合实际情况判断。</p>"
              "<div class=\"ai\">", f);
        esc(f, ai_text);
        fputs("</div>", f);
    } else {
        fputs("<p class=\"note\">尚未生成。在程序中进入“AI 智能分析 → 分析整体情况”，配置好 API Key 后即可生成，"
              "再次导出报告时会显示在这里。</p>", f);
    }
    fputs("</section>\n", f);

    fprintf(f, "<footer>学生成绩管理系统 v%s · C 语言实现 · 报告为单个 HTML 文件，可直接发送或打印</footer>\n",
            APP_VERSION_STR);
    fputs("</div></body></html>\n", f);
    if (fclose(f) != 0) {
        snprintf(err, errlen, "写入失败");
        return -1;
    }
    return 0;
}
