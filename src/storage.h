/*
 * storage.h —— 数据持久化：CSV 读写、UCI 真实数据集导入、排名导出
 *
 * 本系统 CSV 格式（UTF-8，带 BOM 便于 Excel 打开）：
 *   #meta,full_mark=100,temporal=0,source=演示数据
 *   学号,姓名,性别,班级,缺勤,学习时长等级,历史挂科,高等数学,C语言程序设计,...
 *   2024001,张三,男,计科1班,2,3,0,88,92,...
 * 除“学号/姓名/性别/班级/缺勤/学习时长等级/历史挂科”外，其余列都视为课程。
 * 只有“学号”和“姓名”是必需列；空单元格表示缺失。
 */
#ifndef SMS_STORAGE_H
#define SMS_STORAGE_H

#include "student.h"

#include <stddef.h>

typedef struct {
    int  loaded;        /* 成功读入的学生数 */
    int  skipped;       /* 跳过的行（无学号 / 学号重复 / 列数不足） */
    int  bad_values;    /* 无法解析或超出范围、被置为缺失的单元格数 */
    char message[256];  /* 出错时的说明 */
} LoadReport;

/* 读取本系统格式的 CSV，成功返回 0；会先清空 db */
int storage_load_csv(Database *db, const char *path, LoadReport *rep);

/* 保存为本系统格式；先写临时文件再替换，并把旧文件备份为 .bak */
int storage_save_csv(Database *db, const char *path, char *err, size_t errlen);

/* 导入 UCI Student Performance 数据集（student-mat.csv / student-por.csv）
 * 分号分隔，G1/G2/G3 为 0~20 分。导入后 full_mark=20，及格线 10（同原论文），temporal=1。 */
int storage_import_uci(Database *db, const char *path, LoadReport *rep);

/* 导出排名表（按平均分降序） */
int storage_export_ranking(const Database *db, const char *path, char *err, size_t errlen);

/* 把分数格式化成最短形式：90 -> "90"，88.5 -> "88.5"；缺失为空串 */
void format_score(double v, char *buf, size_t size);

/* CSV 单条记录解析（支持双引号、"" 转义、引号内换行）。
 * 返回字段数；到达文本末尾且无内容时返回 -1。*p 会前移到下一条记录。 */
#define CSV_MAX_FIELDS 64
#define CSV_FIELD_LEN  256
int csv_parse_record(const char **p, char delim, char fields[][CSV_FIELD_LEN], int max_fields);

#endif
