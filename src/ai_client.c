/*
 * ai_client.c —— 大模型 API 接入实现
 *
 * 流程：
 *   1. 构造 JSON 请求体 -> 写入 .sms_ai_req.json
 *   2. Windows 下用管道传递请求头，POSIX 下用私有临时文件
 *   3. 调用 curl，响应写入 .sms_ai_resp.json，HTTP 状态码写入 .sms_ai_code.txt
 *   4. 解析 choices[0].message.content；失败时解析 error.message
 *   5. 删除所有临时文件
 */
#include "ai_client.h"
#include "json.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <wincred.h>
#define DEEPSEEK_CREDENTIAL "StudentGradeSystem/DeepSeek"
#else
#include <sys/wait.h>
#endif

#ifdef _WIN32
/* 真实数据和练习程序可以同时启动，各进程使用独立的请求和响应文件。 */
static char TMP_REQ[64], TMP_RESP[64], TMP_CODE[64], TMP_ERR[64];
static void init_tmp_names(void) {
    unsigned long pid = GetCurrentProcessId();
    snprintf(TMP_REQ, sizeof(TMP_REQ), ".sms_ai_%lu_req.json", pid);
    snprintf(TMP_RESP, sizeof(TMP_RESP), ".sms_ai_%lu_resp.json", pid);
    snprintf(TMP_CODE, sizeof(TMP_CODE), ".sms_ai_%lu_code.txt", pid);
    snprintf(TMP_ERR, sizeof(TMP_ERR), ".sms_ai_%lu_err.txt", pid);
}
#else
#define TMP_REQ  ".sms_ai_req.json"
#define TMP_HDR  ".sms_ai_hdr.txt"
#define TMP_RESP ".sms_ai_resp.json"
#define TMP_CODE ".sms_ai_code.txt"
#define TMP_ERR  ".sms_ai_err.txt"
#endif

const char *const AI_SYSTEM_PROMPT =
    "你是一位温和、专业的教育数据分析助手，帮助老师理解学生的学习情况。"
    "请只依据用户提供的数据进行分析，不要编造数据中没有的信息；数据不足以下结论时请直接说明。"
    "相关关系不等于因果关系，推测原因时请使用“可能”等措辞。"
    "用简体中文回答，语气积极、具体、可执行，避免给学生贴标签。输出纯文本，可以使用编号列表，不要使用表格。";

int ai_url_is_safe(const char *url) {
    if (!str_starts_with(url, "https://") && !str_starts_with(url, "http://")) return 0;
    for (const char *p = url; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c)) continue;
        if (strchr(":/._-?=&~+@[],", c)) continue;
        return 0; /* 引号、空格、%、$、`、\ 等一律拒绝 */
    }
    return strlen(url) < 240;
}

const char *ai_get_key(const AiConfig *cfg) {
    if (cfg->key_env[0]) {
        const char *k = getenv(cfg->key_env);
        if (k && *k) return k;
    }
    if (cfg->api_key[0]) return cfg->api_key;
#ifdef _WIN32
    /* 仅官方地址可以使用此凭据，避免切换供应商时误发。 */
    if (!strcmp(cfg->api_url, "https://api.deepseek.com/chat/completions") &&
        !strcmp(cfg->key_env, "DEEPSEEK_API_KEY")) {
        static char key[256];
        PCREDENTIALA cred;
        SecureZeroMemory(key, sizeof(key));
        if (CredReadA(DEEPSEEK_CREDENTIAL, CRED_TYPE_GENERIC, 0, &cred)) {
            if (cred->CredentialBlobSize && cred->CredentialBlobSize < sizeof(key))
                memcpy(key, cred->CredentialBlob, cred->CredentialBlobSize);
            CredFree(cred);
            if (key[0]) return key;
        }
    }
#endif
    return NULL;
}

static int key_is_safe(const char *key) {
    for (const char *p = key; *p; p++)
        if ((unsigned char)*p < 0x21 || (unsigned char)*p > 0x7E) return 0;
    return 1;
}

#ifdef _WIN32
int ai_setup_deepseek(void) {
    AppConfig config;
    config_defaults(&config);
    AiConfig *a = &config.ai;
    a->key_env[0] = '\0'; /* 测试新输入的密钥，忽略已有环境变量和凭据 */
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if (!GetConsoleMode(input, &mode) || !SetConsoleMode(input, mode & ~ENABLE_ECHO_INPUT)) {
        puts("请在 Windows 控制台中运行。");
        return 1;
    }
    printf("请粘贴 DeepSeek API Key 并回车（输入隐藏，回车留空取消）：");
    fflush(stdout);
    char *line = fgets(a->api_key, sizeof(a->api_key), stdin);
    SetConsoleMode(input, mode);
    puts("");
    int rc = 1;
    if (!line || !strchr(line, '\n') || !*str_trim(line)) goto done;
    if (!str_starts_with(line, "sk-") || !key_is_safe(line)) {
        puts("密钥格式错误，原凭据未更改。");
        goto done;
    }
    puts("正在测试 DeepSeek 连接，不发送学生数据……");
    fflush(stdout);
    StrBuf answer;
    sb_init(&answer);
    char err[512];
    int result = ai_chat(a, "请简短回答。", "请只回复“连接成功”四个字。", &answer, err, sizeof(err));
    sb_free(&answer);
    if (result != 0) {
        /* 避免显示包含密钥片段的服务端说明 */
        char *detail = strstr(err, "。服务器说明");
        if (detail) *detail = '\0';
        printf("未保存密钥。%s\n", err);
        goto done;
    }
    CREDENTIALA cred = {0};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = DEEPSEEK_CREDENTIAL;
    cred.UserName = "DeepSeek";
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.CredentialBlob = (LPBYTE)line;
    cred.CredentialBlobSize = (DWORD)strlen(line);
    if (CredWriteA(&cred, 0)) {
        puts("连接成功，已保存到当前用户的 Windows 凭据管理器。");
        rc = 0;
    } else printf("凭据保存失败，系统错误码 %lu\n", GetLastError());
done:
    SecureZeroMemory(a->api_key, sizeof(a->api_key));
    return rc;
}
#endif

static char *slurp(const char *path) {
    FILE *f = u8_fopen(path, "rb");
    if (!f) return NULL;
    StrBuf sb;
    sb_init(&sb);
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) sb_append_n(&sb, buf, n);
    fclose(f);
    return sb.data;
}

static void cleanup_tmp(void) {
    u8_remove(TMP_REQ);
#ifndef _WIN32
    u8_remove(TMP_HDR);
#endif
    u8_remove(TMP_RESP);
    u8_remove(TMP_CODE);
    u8_remove(TMP_ERR);
}

static int exit_code_of(int status) {
#ifdef _WIN32
    return status;
#else
    if (status == -1) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
#endif
}

static void curl_error_hint(int code, char *err, size_t errlen, const char *detail) {
    const char *hint;
    switch (code) {
    case 127:
    case 9009: hint = "没有找到 curl 命令。Windows 10/11 自带 curl；其他系统请先安装 curl"; break;
    case 6: hint = "无法解析域名，请检查网络连接或 api_url 是否正确"; break;
    case 7: hint = "无法连接到服务器，请检查网络或代理设置"; break;
    case 28: hint = "请求超时，可以在设置里调大超时时间后重试"; break;
    case 35:
    case 60: hint = "HTTPS/证书握手失败，请检查系统时间与网络代理"; break;
    default: hint = "网络请求失败"; break;
    }
    snprintf(err, errlen, "%s（curl 退出码 %d）%s%s", hint, code, detail && *detail ? "：" : "",
             detail ? detail : "");
}

static const char *http_hint(int code) {
    switch (code) {
    case 400: return "请求格式有误，可能是模型名不正确";
    case 401: return "API Key 无效或未设置";
    case 402: return "账户余额不足";
    case 403: return "没有权限访问该模型";
    case 404: return "接口地址或模型名不存在";
    case 429: return "请求太频繁或额度已用完，请稍后再试";
    default: return code >= 500 ? "服务器暂时出错，请稍后再试" : "请求失败";
    }
}

int ai_chat(const AiConfig *cfg, const char *system_prompt, const char *user_prompt, StrBuf *answer,
            char *err, size_t errlen) {
    const char *key = ai_get_key(cfg);
    if (!key) {
        snprintf(err, errlen, "未找到 API Key，请设置环境变量 %s。Windows 用户使用 DeepSeek 时可运行 3-SETUP-DEEPSEEK.cmd",
                 cfg->key_env[0] ? cfg->key_env : "（未配置）");
        return -1;
    }
    if (!key_is_safe(key)) {
        snprintf(err, errlen, "API Key 中含有空格或非法字符，请检查");
        return -1;
    }
    if (!ai_url_is_safe(cfg->api_url)) {
        snprintf(err, errlen, "api_url 不合法（必须以 http:// 或 https:// 开头，且不能含空格、引号、%% 等字符）");
        return -1;
    }

#ifdef _WIN32
    init_tmp_names();
#endif
    /* 1. 请求体 */
    StrBuf body;
    sb_init(&body);
    sb_append(&body, "{\"model\":");
    json_append_string(&body, cfg->model);
    sb_append(&body, ",\"messages\":[{\"role\":\"system\",\"content\":");
    json_append_string(&body, system_prompt);
    sb_append(&body, "},{\"role\":\"user\",\"content\":");
    json_append_string(&body, user_prompt);
    sb_append(&body, "}]");
    if (cfg->temperature >= 0) sb_appendf(&body, ",\"temperature\":%.2f", cfg->temperature);
    if (cfg->max_tokens > 0) sb_appendf(&body, ",\"max_tokens\":%d", cfg->max_tokens);
    sb_append(&body, ",\"stream\":false}");

    FILE *f = u8_fopen(TMP_REQ, "wb");
    if (!f) {
        sb_free(&body);
        snprintf(err, errlen, "无法在当前目录创建临时文件（没有写权限？）");
        return -1;
    }
    fwrite(body.data, 1, body.len, f);
    fclose(f);
    sb_free(&body);

#ifdef _WIN32
    /* 请求头由标准输入传给系统 curl，不落盘、不出现在命令行。 */
    char cmd[768];
    snprintf(cmd, sizeof(cmd),
             "%%SystemRoot%%\\System32\\curl.exe -q -sS --max-time %d -X POST \"%s\" -H @- --data-binary @%s -o %s -w \"%%{http_code}\" > %s 2> %s",
             cfg->timeout, cfg->api_url, TMP_REQ, TMP_RESP, TMP_CODE, TMP_ERR);
    FILE *pipe = _popen(cmd, "wb");
    if (!pipe) {
        cleanup_tmp();
        snprintf(err, errlen, "无法启动 curl");
        return -1;
    }
    fprintf(pipe, "Content-Type: application/json\nAuthorization: Bearer %s\n", key);
    int code = exit_code_of(_pclose(pipe));
#else
    f = fopen_private(TMP_HDR);
    if (!f) {
        cleanup_tmp();
        snprintf(err, errlen, "无法创建临时文件");
        return -1;
    }
    fprintf(f, "Content-Type: application/json\nAuthorization: Bearer %s\n", key);
    fclose(f);

    /* 3. 调用 curl */
    char cmd[768];
    snprintf(cmd, sizeof(cmd),
             "curl -sS --max-time %d -X POST \"%s\" -H @%s --data-binary @%s -o %s -w \"%%{http_code}\" > %s 2> %s",
             cfg->timeout, cfg->api_url, TMP_HDR, TMP_REQ, TMP_RESP, TMP_CODE, TMP_ERR);
    int code = exit_code_of(system(cmd));
    u8_remove(TMP_HDR); /* 尽早删除含 Key 的文件 */

#endif
    if (code != 0) {
        char *e = slurp(TMP_ERR);
        if (e) str_trim(e);
        curl_error_hint(code, err, errlen, e);
        free(e);
        cleanup_tmp();
        return -1;
    }

    /* 4. 解析 */
    char *codes = slurp(TMP_CODE);
    int http = 0;
    if (codes) {
        str_trim(codes);
        parse_int(codes, &http);
        free(codes);
    }
    char *resp = slurp(TMP_RESP);
    cleanup_tmp();
    if (!resp) {
        snprintf(err, errlen, "没有收到响应（HTTP %d）", http);
        return -1;
    }

    int rc = -1;
    StrBuf tmp;
    sb_init(&tmp);
    if (http == 200) {
        if (json_get_string(resp, "choices.0.message.content", &tmp) == 0 && tmp.len > 0) {
            sb_clear(answer);
            sb_append(answer, str_trim(tmp.data));
            rc = 0;
        } else {
            snprintf(err, errlen, "响应中没有找到回答内容（choices[0].message.content）");
        }
    } else {
        if (json_get_string(resp, "error.message", &tmp) != 0) {
            sb_clear(&tmp);
            /* 有些服务把错误放在顶层 message 字段 */
            if (json_get_string(resp, "message", &tmp) != 0) sb_clear(&tmp);
        }
        char detail[200];
        utf8_truncate(tmp.data, 150, detail, sizeof(detail));
        if (http == 401 || http == 403) detail[0] = 0;
        snprintf(err, errlen, "HTTP %d：%s%s%s", http, http_hint(http), detail[0] ? "。服务器说明：" : "",
                 detail);
    }
    sb_free(&tmp);
    free(resp);
    return rc;
}

/* ---------------- 提示词 ---------------- */

void ai_build_student_prompt(const AnalysisContext *ctx, int index, int anonymize, StrBuf *out) {
    sb_append(out, "请根据下面这位学生的成绩数据，给出学习诊断和建议。\n\n【数据】\n");
    analysis_student_text(ctx, index, !anonymize, out);
    sb_append(out,
              "\n【输出要求】按以下结构输出，总字数 400 字以内：\n"
              "1. 总体评价（1~2 句）\n"
              "2. 优势\n"
              "3. 需要改进的地方及可能原因（基于数据推测时请注明“可能”）\n"
              "4. 具体可执行的学习建议（3~5 条，尽量包含时间安排或方法）\n"
              "5. 给老师的关注建议（1~2 条）\n");
}

void ai_build_class_prompt(const AnalysisContext *ctx, StrBuf *out) {
    sb_append(out, "下面是一批学生成绩数据的统计摘要（不含任何学生个人信息）。请分析整体学习情况。\n\n【数据】\n");
    analysis_class_text(ctx, out);
    sb_append(out,
              "\n【输出要求】按以下结构输出，总字数 500 字以内：\n"
              "1. 整体概况（用数据说话）\n"
              "2. 突出问题（例如薄弱科目、两极分化、成绩下滑）\n"
              "3. 学习行为与成绩关系的解读（如有相关数据；注意相关不等于因果）\n"
              "4. 教学改进建议（3~5 条，具体可执行）\n"
              "5. 需要重点关注的学生群体\n");
}

void ai_build_question_prompt(const AnalysisContext *ctx, const char *question, StrBuf *out) {
    sb_append(out, "下面是一批学生成绩数据的统计摘要（不含学生个人信息）：\n\n");
    analysis_class_text(ctx, out);
    sb_append(out, "\n请依据以上数据回答老师的问题。数据里没有的信息请直接说明，不要编造。\n问题：");
    sb_append(out, question);
    sb_append(out, "\n");
}
