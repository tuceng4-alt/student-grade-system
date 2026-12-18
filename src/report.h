/*
 * report.h —— 导出 HTML 可视化报告（单文件、无外部依赖，浏览器直接打开）
 */
#ifndef SMS_REPORT_H
#define SMS_REPORT_H

#include "analysis.h"

/* ai_text 可为 NULL：为空时报告中提示如何启用 AI 分析 */
int report_export_html(const AnalysisContext *ctx, const char *path, const char *ai_text, char *err,
                       size_t errlen);

#endif
