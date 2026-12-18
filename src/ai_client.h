/*
 * ai_client.h —— 大模型 API 接入（OpenAI 兼容的 Chat Completions 协议）
 *
 * 通过调用系统自带的 curl 命令发送 HTTPS 请求，因此不需要链接 libcurl：
 *   Windows 10/11 自带 C:\Windows\System32\curl.exe，Linux/macOS 通常也自带。
 * Windows 通过管道传递请求头，POSIX 用私有临时文件，
 * API Key 不会出现在命令行参数里，临时文件用完立即删除。
 */
#ifndef SMS_AI_CLIENT_H
#define SMS_AI_CLIENT_H

#include "analysis.h"
#include "config.h"
#include "util.h"

extern const char *const AI_SYSTEM_PROMPT;
#ifdef _WIN32
int ai_setup_deepseek(void);
#endif

/* URL 只允许安全字符，防止拼接进命令行时被注入 */
int ai_url_is_safe(const char *url);

/* 优先从环境变量读取，其次使用配置文件里的 api_key，最后尝试 Windows 专用凭据 */
const char *ai_get_key(const AiConfig *cfg);

/* 发送一次对话请求。成功返回 0，回答写入 answer；失败返回 -1，原因写入 err */
int ai_chat(const AiConfig *cfg, const char *system_prompt, const char *user_prompt, StrBuf *answer,
            char *err, size_t errlen);

/* 构造提示词 */
void ai_build_student_prompt(const AnalysisContext *ctx, int index, int anonymize, StrBuf *out);
void ai_build_class_prompt(const AnalysisContext *ctx, StrBuf *out);
void ai_build_question_prompt(const AnalysisContext *ctx, const char *question, StrBuf *out);

#endif
