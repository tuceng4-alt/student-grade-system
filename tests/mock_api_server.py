#!/usr/bin/env python3
"""本地模拟的 OpenAI 兼容接口，用于在没有网络 / 没有 API Key 时测试 AI 链路。

用法：python3 tests/mock_api_server.py [端口] [日志文件]
  POST /v1/chat/completions   正常返回（Key 必须是 test-key-123，否则 401）
  POST /slow/chat/completions 5 秒后才返回，用于测试超时
请求体会追加写入日志文件，便于检查程序实际发送了什么（例如是否泄露姓名）。
"""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 18080
LOG = sys.argv[2] if len(sys.argv) > 2 else "mock_requests.log"
KEY = "test-key-123"


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):  # 保持终端安静
        pass

    def reply(self, code, obj):
        data = json.dumps(obj, ensure_ascii=True).encode()  # 中文转成 \\uXXXX，顺便测试解码
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        raw = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(raw.decode("utf-8", "replace") + "\n")
        if self.path.startswith("/slow"):
            time.sleep(5)
        if self.headers.get("Authorization") != f"Bearer {KEY}":
            return self.reply(401, {"error": {"message": "Authentication Fails (mock)", "type": "auth"}})
        try:
            body = json.loads(raw)
            msgs = body["messages"]
            assert msgs[0]["role"] == "system" and msgs[1]["role"] == "user"
        except Exception as e:  # 请求体不是合法 JSON
            return self.reply(400, {"error": {"message": f"bad json: {e}"}})
        user = msgs[1]["content"]
        content = (f"【模拟回答】模型 {body['model']} 收到 {len(user)} 个字符的数据。\n"
                   "1. 总体评价：数据已正确送达。\n2. 建议：引号\"和反斜杠\\也能正确解析。 😀")
        self.reply(200, {
            "id": "mock-1", "object": "chat.completion", "model": body["model"],
            "choices": [{"index": 0, "finish_reason": "stop",
                         "message": {"role": "assistant", "reasoning_content": "（思考过程，不应显示）",
                                     "content": content}}],
            "usage": {"prompt_tokens": 1, "completion_tokens": 1, "total_tokens": 2},
        })


if __name__ == "__main__":
    HTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
