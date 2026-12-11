#!/usr/bin/env python3
"""
互动通知端到端测试（tests/test_notifications.py）

覆盖「有人赞了/回复了你的点评 → 你会在旅友私信里收到一条通知」：
  1. 点赞产生通知：正文带 🔔 与游记标题、点评摘要，会话未读 +1；
  2. 取消点赞不产生通知；再次点赞在 1 小时去重窗口内也不重复发；
  3. 点踩不产生通知（负反馈不打扰对方）；
  4. 回复产生通知，正文带回复内容；楼中楼回复通知的仍是「被回复那条」的作者；
  5. 自己赞/回复自己的评论不产生通知（不会有「自己给自己发私信」）；
  6. 打开会话即已读：会话未读归零；
  7. 通知复用 user_messages：sender 是动作发起人，收件人能在会话里直接回话。

启动方式与服务端部署一致（同一份 server/server.py + 临时 SQLite），
不依赖 GUI，可直接在 CI 或本地跑：  python tests/test_notifications.py
"""

import json
import os
import socket
import subprocess
import sys
import tempfile
import time
from urllib.error import HTTPError
from urllib.request import Request, urlopen

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_PY = os.path.join(ROOT, "server", "server.py")

PASSED = 0
FAILED = []


def check(ok: bool, what: str) -> None:
    global PASSED
    print(f"[{'PASS' if ok else 'FAIL'}] {what}")
    if ok:
        PASSED += 1
    else:
        FAILED.append(what)


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def api(base, method, path, body=None, token=None):
    headers = {}
    data = None
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        headers["Content-Type"] = "application/json"
    if token:
        headers["Authorization"] = f"Bearer {token}"
    req = Request(base + path, data=data, headers=headers, method=method)
    try:
        with urlopen(req, timeout=10) as resp:
            raw = resp.read().decode("utf-8")
            return resp.status, (json.loads(raw) if raw else {})
    except HTTPError as err:
        raw = err.read().decode("utf-8", errors="replace")
        try:
            return err.code, json.loads(raw)
        except Exception:
            return err.code, {"raw": raw}


def wait_ready(base, timeout=15.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            status, _ = api(base, "GET", "/api/health")
            if status == 200:
                return True
        except Exception:
            pass
        time.sleep(0.2)
    return False


def register(base, name, password="test123456"):
    status, payload = api(base, "POST", "/api/register", {"name": name, "password": password})
    assert status == 200, f"注册失败 {name}: {status} {payload}"
    return int(payload["uid"]), payload["token"]


def conversations(base, token):
    status, payload = api(base, "GET", "/api/messages/conversations", token=token)
    assert status == 200, f"会话列表失败: {status} {payload}"
    return payload["conversations"]


def messages_with(base, token, peer_uid):
    status, payload = api(base, "GET", f"/api/messages?peerUid={peer_uid}", token=token)
    assert status == 200, f"消息列表失败: {status} {payload}"
    return payload["messages"]


def main() -> int:
    tmpdir = tempfile.mkdtemp(prefix="ts_notify_")
    db_path = os.path.join(tmpdir, "travel.db")
    port = free_port()
    web_port = free_port()
    base = f"http://127.0.0.1:{port}"

    proc = subprocess.Popen(
        [sys.executable, SERVER_PY, "--host", "127.0.0.1", "--port", str(port),
         "--web-port", str(web_port), "--db", db_path],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    try:
        if not wait_ready(base):
            print("[FAIL] 服务端未在超时内就绪")
            return 1

        author_uid, author_tok = register(base, "通知作者")
        fan_uid, fan_tok = register(base, "点赞旅友")
        other_uid, other_tok = register(base, "沉默路人")

        status, payload = api(base, "POST", "/api/diaries", {
            "title": "杭州西湖深度慢游", "content": "清晨七点前的断桥最美。",
            "destination": "杭州西湖", "authorId": str(author_uid), "authorName": "通知作者",
        }, token=author_tok)
        check(status == 200, f"作者发布游记（HTTP {status}）")
        diary_id = int(payload.get("id", 0))
        check(diary_id > 0, "拿到游记 id")

        status, payload = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
            "author": "通知作者", "rating": 5.0,
            "content": "手划船一定要体验，避开节假日的人桥。", "parentId": 0,
        }, token=author_tok)
        check(status == 200, f"作者发表点评（HTTP {status}）")
        cid = int(payload.get("id", 0))
        check(cid > 0, "拿到评论 id")

        # ---- 1. 点赞 → 通知 -------------------------------------------------
        status, payload = api(base, "POST", f"/api/diaries/{diary_id}/comments/{cid}/react",
                              {"kind": "like"}, token=fan_tok)
        check(status == 200 and payload.get("myReaction") == 1, "旅友点赞成功")

        convs = conversations(base, author_tok)
        conv = next((c for c in convs if int(c["peerUid"]) == fan_uid), None)
        check(conv is not None, "作者收到来自点赞者的会话")
        check(conv is not None and int(conv["unreadCount"]) >= 1, "会话未读 >= 1")
        msgs = messages_with(base, author_tok, fan_uid)
        like_msg = msgs[-1] if msgs else {}
        check("赞了你在" in like_msg.get("content", ""), "通知正文写明「赞了你在…」")
        check("杭州西湖深度慢游" in like_msg.get("content", ""), "通知带游记标题")
        check("手划船" in like_msg.get("content", ""), "通知带点评摘要")
        check(like_msg.get("senderUid") == fan_uid, "通知的发送者是点赞人（可回话）")
        check(not like_msg.get("isMine"), "对作者而言这条通知不是我发的")
        like_count = len(msgs)

        # 打开会话即已读
        convs = conversations(base, author_tok)
        conv = next(c for c in convs if int(c["peerUid"]) == fan_uid)
        check(int(conv["unreadCount"]) == 0, "打开会话后未读归零")

        # ---- 2. 取消 / 重复点赞不重复通知 -----------------------------------
        api(base, "POST", f"/api/diaries/{diary_id}/comments/{cid}/react",
            {"kind": "like"}, token=fan_tok)  # 再点同向 = 取消
        api(base, "POST", f"/api/diaries/{diary_id}/comments/{cid}/react",
            {"kind": "like"}, token=fan_tok)  # 再次点赞（1h 去重窗口内）
        check(len(messages_with(base, author_tok, fan_uid)) == like_count,
              "取消再赞不产生第二条通知（去重生效）")

        # ---- 3. 点踩不通知 ---------------------------------------------------
        api(base, "POST", f"/api/diaries/{diary_id}/comments/{cid}/react",
            {"kind": "dislike"}, token=other_tok)
        check(all(int(c["peerUid"]) != other_uid for c in conversations(base, author_tok)),
              "点踩不产生通知")
        check(len(messages_with(base, author_tok, fan_uid)) == like_count,
              "点踩没有污染点赞通知会话")

        # ---- 4. 回复 → 通知 ---------------------------------------------------
        status, payload = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
            "author": "点赞旅友", "rating": 0.0,
            "content": "请问工作日早上人真的少吗？", "parentId": cid,
        }, token=fan_tok)
        check(status == 200, f"旅友回复点评（HTTP {status}）")
        reply_cid = int(payload.get("id", 0))
        msgs = messages_with(base, author_tok, fan_uid)
        reply_msg = msgs[-1]
        check("回复了你在" in reply_msg.get("content", ""), "通知正文写明「回复了你在…」")
        check("工作日早上人真的少吗" in reply_msg.get("content", ""), "通知带回复内容")

        # 楼中楼：回复「回复」时，通知的是被直接回复的那个人（而非原始点评作者），
        # 与界面「正在回复 @某人」保持一致；不给她增加无关的打扰。
        author_msgs_before = len(messages_with(base, author_tok, other_uid))
        status, _ = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
            "author": "沉默路人", "rating": 0.0,
            "content": "+1，同问", "parentId": reply_cid,
        }, token=other_tok)
        fan_msgs = messages_with(base, fan_tok, other_uid)
        check(status == 200 and fan_msgs and "回复了你在" in fan_msgs[-1].get("content", ""),
              "楼中楼回复通知给被直接回复的人")
        check("同问" in (fan_msgs[-1].get("content", "") if fan_msgs else ""),
              "楼中楼通知带回复内容")
        check(len(messages_with(base, author_tok, other_uid)) == author_msgs_before,
              "楼中楼回复不再打扰原始点评作者")

        # ---- 5. 自己赞 / 自己回复不通知 ---------------------------------------
        before = len(messages_with(base, author_tok, author_uid)) if author_uid else 0
        api(base, "POST", f"/api/diaries/{diary_id}/comments/{cid}/react",
            {"kind": "like"}, token=author_tok)
        api(base, "POST", f"/api/diaries/{diary_id}/comments", {
            "author": "通知作者", "rating": 0.0, "content": "自己补充一句", "parentId": cid,
        }, token=author_tok)
        self_conv = [c for c in conversations(base, author_tok) if int(c["peerUid"]) == author_uid]
        check(not self_conv, "自己赞/回复自己不产生通知会话")

        total = len(messages_with(base, author_tok, author_uid)) if author_uid else 0
        check(total == before, "自己给自己发不出消息（数量未变）")

    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()

    print()
    print(f"=== 汇总：{PASSED} 项通过，{len(FAILED)} 项失败 ===")
    for f in FAILED:
        print(f"  ✗ {f}")
    return 0 if not FAILED else 1


if __name__ == "__main__":
    sys.exit(main())
