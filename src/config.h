/*
 * config.h —— 程序配置（界面选项 + 大模型 API 设置），保存在 sms.conf（INI 格式）
 */
#ifndef SMS_CONFIG_H
#define SMS_CONFIG_H

#include "student.h"

#define CONFIG_FILE "sms.conf"

typedef struct {
    char   api_url[256];   /* OpenAI 兼容的 chat/completions 完整地址 */
    char   model[96];
    char   key_env[64];    /* 从哪个环境变量读取 API Key（推荐） */
    char   api_key[256];   /* 也可以直接写在配置里（不推荐，明文保存） */
    int    timeout;        /* 秒 */
    double temperature;    /* < 0 表示不发送该参数，使用模型默认值 */
    int    max_tokens;     /* 0 表示不发送该参数 */
    int    anonymize;      /* 1 = 发送给 API 时不包含学号和姓名 */
} AiConfig;

typedef struct {
    int      color;               /* 彩色输出 */
    int      ascii;               /* 纯 ASCII 线条（终端显示错位时使用） */
    char     data_file[PATH_LEN]; /* 启动时默认打开的数据文件 */
    AiConfig ai;
} AppConfig;

void config_defaults(AppConfig *cfg);
/* 返回 0 = 读取成功；1 = 文件不存在（使用默认值）；-1 = 读取出错 */
int  config_load(AppConfig *cfg, const char *path);
int  config_save(const AppConfig *cfg, const char *path);

#endif
