/*
 * json.h —— 最小 JSON 工具
 *
 * 只实现本项目需要的两件事：
 *   1. 把 C 字符串安全地写成 JSON 字符串（构造 API 请求）；
 *   2. 按路径取出响应里的某个字符串，例如 "choices.0.message.content"。
 * 解析器会正确跳过嵌套对象、数组和带转义的字符串，不依赖任何第三方库。
 */
#ifndef SMS_JSON_H
#define SMS_JSON_H

#include "util.h"

/* 追加一个带引号、已转义的 JSON 字符串 */
int json_append_string(StrBuf *out, const char *s);

/* 按路径取字符串值：0 = 成功；1 = 路径存在但不是字符串（如 null）；-1 = 不存在或格式错误 */
int json_get_string(const char *json, const char *path, StrBuf *out);

#endif
