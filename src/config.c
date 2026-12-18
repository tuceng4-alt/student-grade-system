/*
 * config.c —— INI 配置读写
 */
#include "config.h"
#include "util.h"

#include <string.h>

void config_defaults(AppConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->color = 1;
    cfg->ascii = 0;
    str_copy(cfg->data_file, PATH_LEN, "data/demo.csv");
    /* 默认使用 DeepSeek（OpenAI 兼容格式），模型名以官方文档为准 */
    str_copy(cfg->ai.api_url, sizeof(cfg->ai.api_url), "https://api.deepseek.com/chat/completions");
    str_copy(cfg->ai.model, sizeof(cfg->ai.model), "deepseek-flash");
    str_copy(cfg->ai.key_env, sizeof(cfg->ai.key_env), "DEEPSEEK_API_KEY");
    cfg->ai.timeout = 90;
    cfg->ai.temperature = -1;
    cfg->ai.max_tokens = 0;
    cfg->ai.anonymize = 1;
}

int config_load(AppConfig *cfg, const char *path) {
    config_defaults(cfg);
    FILE *f = u8_fopen(path, "rb");
    if (!f) return 1;
    char line[1024], section[32] = "";
    while (fgets(line, sizeof(line), f)) {
        char *s = line;
        if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;
        str_trim(s);
        if (!*s || *s == '#' || *s == ';') continue;
        if (*s == '[') {
            char *end = strchr(s, ']');
            if (end) {
                *end = '\0';
                str_copy(section, sizeof(section), s + 1);
            }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = str_trim(s), *val = str_trim(eq + 1);
        int iv;
        double dv;
        if (strcmp(section, "ui") == 0) {
            if (strcmp(key, "color") == 0 && parse_int(val, &iv) == 0) cfg->color = iv != 0;
            else if (strcmp(key, "ascii") == 0 && parse_int(val, &iv) == 0) cfg->ascii = iv != 0;
            else if (strcmp(key, "data_file") == 0 && *val) str_copy(cfg->data_file, PATH_LEN, val);
        } else if (strcmp(section, "ai") == 0) {
            AiConfig *a = &cfg->ai;
            if (strcmp(key, "api_url") == 0) str_copy(a->api_url, sizeof(a->api_url), val);
            else if (strcmp(key, "model") == 0) str_copy(a->model, sizeof(a->model), val);
            else if (strcmp(key, "key_env") == 0) str_copy(a->key_env, sizeof(a->key_env), val);
            else if (strcmp(key, "api_key") == 0) str_copy(a->api_key, sizeof(a->api_key), val);
            else if (strcmp(key, "timeout") == 0 && parse_int(val, &iv) == 0 && iv > 0) a->timeout = iv;
            else if (strcmp(key, "temperature") == 0 && parse_double(val, &dv) == 0) a->temperature = dv;
            else if (strcmp(key, "max_tokens") == 0 && parse_int(val, &iv) == 0 && iv >= 0) a->max_tokens = iv;
            else if (strcmp(key, "anonymize") == 0 && parse_int(val, &iv) == 0) a->anonymize = iv != 0;
        }
    }
    fclose(f);
    return 0;
}

int config_save(const AppConfig *cfg, const char *path) {
    FILE *f = u8_fopen(path, "wb");
    if (!f) return -1;
    const AiConfig *a = &cfg->ai;
    fprintf(f, "# 学生成绩管理系统配置文件（UTF-8）。可以直接用记事本修改。\n\n");
    fprintf(f, "[ui]\n");
    fprintf(f, "# 1 = 彩色输出；0 = 关闭\ncolor = %d\n", cfg->color);
    fprintf(f, "# 1 = 只用 ASCII 字符画线（表格错位时打开）\nascii = %d\n", cfg->ascii);
    fprintf(f, "# 启动时默认打开的数据文件\ndata_file = %s\n\n", cfg->data_file);
    fprintf(f, "[ai]\n");
    fprintf(f, "# OpenAI 兼容的 chat/completions 完整地址\n");
    fprintf(f, "#   DeepSeek: https://api.deepseek.com/chat/completions\n");
    fprintf(f, "#   OpenAI:   https://api.openai.com/v1/chat/completions\n");
    fprintf(f, "#   Gemini:   https://generativelanguage.googleapis.com/v1beta/openai/chat/completions\n");
    fprintf(f, "api_url = %s\n", a->api_url);
    fprintf(f, "# 模型名（以服务商官方文档为准）\nmodel = %s\n", a->model);
    fprintf(f, "# 推荐：把 API Key 放在这个环境变量里\nkey_env = %s\n", a->key_env);
    fprintf(f, "# 不推荐：直接写在这里（明文保存）。留空则使用上面的环境变量\napi_key = %s\n", a->api_key);
    fprintf(f, "# 请求超时（秒）\ntimeout = %d\n", a->timeout);
    fprintf(f, "# 小于 0 表示不发送 temperature，使用模型默认值\ntemperature = %g\n", a->temperature);
    fprintf(f, "# 0 表示不限制输出长度\nmax_tokens = %d\n", a->max_tokens);
    fprintf(f, "# 1 = 发送给 API 时隐去学号和姓名\nanonymize = %d\n", a->anonymize);
    return fclose(f) == 0 ? 0 : -1;
}
