#!/usr/bin/env python3
"""本地假 LLM 服务：用 SSE 逐段吐字，验证流式链路是不是真的「不阻塞、边到边显示」。

用法：
    python tools/fake_llm_server.py 18080          # 每段间隔 60ms，全程约 2.1s
    python tools/fake_llm_server.py 18080 0.005    # 快放，全程约 0.2s（截完成态用）
    stream_probe          # 另一个终端
"""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

# 故意切成很碎的片段（连「，」「。」都单独一段），
# 这样一旦 UI 是等全文再渲染的，测试立刻能看出来。
CHUNKS = [
    "北京", "两日游", "建议", "这样", "安排", "：\n",
    "D1", " ", "故宫", "博物院", "＋", "天坛", "公园", "，",
    "上午", "进", "宫", "，", "下午", "去", "天坛", "。\n",
    "D2", " ", "颐和园", "＋", "圆明园", "，", "傍晚", "返程", "。",
    "祝", "旅途", "愉快", "！",
]

# 出字间隔：调小可以快速跑完全程，用于截「生成完成」后的界面状态。
CHUNK_DELAY_SEC = 0.06


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        raw = self.rfile.read(length)
        try:
            req = json.loads(raw)
            stream = req.get("stream")
        except Exception:
            stream = None

        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream; charset=utf-8")
        self.send_header("Cache-Control", "no-cache")
        # 关键：不设 Content-Length，也不设 chunked，靠 flush 逐段下发。
        # 客户端必须边收边处理，这正是要验证的行为。
        self.end_headers()

        for chunk in CHUNKS:
            ev = {
                "id": "chatcmpl-probe",
                "object": "chat.completion.chunk",
                "choices": [{"index": 0, "delta": {"content": chunk}, "finish_reason": None}],
            }
            self.wfile.write(("data: " + json.dumps(ev, ensure_ascii=False) + "\n\n").encode())
            self.wfile.flush()
            time.sleep(CHUNK_DELAY_SEC)

        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()
        sys.stderr.write("[server] stream sent, stream=%r\n" % (stream,))

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    # 模块级赋值不需要 global；带上反而会 SyntaxError（赋值在前、声明在后）
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 18080
    if len(sys.argv) > 2:
        CHUNK_DELAY_SEC = float(sys.argv[2])
    sys.stderr.write("[server] listening on 127.0.0.1:%d, chunk delay %.3fs\n"
                         % (port, CHUNK_DELAY_SEC))
    HTTPServer(("127.0.0.1", port), Handler).serve_forever()
