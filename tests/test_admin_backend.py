#!/usr/bin/env python3
"""
端到端自动化测试：管理员前后端全部功能验收（tests/test_admin_backend.py）

覆盖：
  1. 专属管理员登录（默认 admin / admin123456）、普通用户越权访问 403 拦截；
  2. 管理员深度读取任意用户完整数据（兴趣画像 / 收藏 / 足迹 / 游记 / 评论）；
  3. 账号封禁（立刻踢掉已有 Token + 阻止重新登录）与解封；
  4. 账号禁言（允许登录和读取，拦截评论与发布游记）与解除禁言；
  5. 违禁词库 CRUD、实时检测、插空格绕过识别、block 禁止发布 / mask 自动替换为 ***；
  6. 评论封禁屏蔽（前台占位、后台保留原文）、恢复展示、全站违禁词扫描与一键屏蔽、彻底删除（含楼中楼）；
  7. 角色变更、重置密码、删除用户、审计日志、JSON 导出快照、独立 Web 管理后台（/admin）资源可达。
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


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def api(base: str, method: str, path: str, body=None, token: str | None = None):
    headers = {}
    data = None
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        headers["Content-Type"] = "application/json"
    if token:
        headers["Authorization"] = f"Bearer {token}"
    req = Request(base + path, data=data, headers=headers, method=method)
    try:
        with urlopen(req, timeout=8) as resp:
            raw = resp.read().decode("utf-8")
            ctype = resp.headers.get("Content-Type", "")
            return resp.status, (json.loads(raw) if "application/json" in ctype else raw)
    except HTTPError as err:
        raw = err.read().decode("utf-8", errors="replace")
        try:
            payload = json.loads(raw)
        except Exception:
            payload = {"raw": raw}
        return err.code, payload


def wait_ready(base: str, timeout: float = 10.0) -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            st, data = api(base, "GET", "/api/health")
            if st == 200 and data.get("ok"):
                return
        except Exception:
            pass
        time.sleep(0.15)
    raise RuntimeError("server did not become ready in time")


def run_tests() -> None:
    port = free_port()
    base = f"http://127.0.0.1:{port}"
    with tempfile.TemporaryDirectory(prefix="ts_admin_test_") as tmp:
        db_path = os.path.join(tmp, "test.db")
        proc = subprocess.Popen(
            [
                sys.executable,
                SERVER_PY,
                "--host", "127.0.0.1",
                "--port", str(port),
                "--web-port", "0",
                "--db", db_path,
                "--admin-user", "admin",
                "--admin-password", "admin123456",
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        try:
            wait_ready(base)
            print(f"[PASS] Server started at {base}")

            # 1. 独立 Web 管理后台与用户社区平台页面与静态资源可达
            for asset, marker in [
                ("/admin", "管理员"),
                ("/admin.css", "--primary"),
                ("/admin.js", "/api/admin/login"),
                ("/community", "旅友社区平台"),
                ("/community.css", ".traveler-grid"),
                ("/community.js", "/api/sync/version"),
                ("/", "/community"),
            ]:
                st, text = api(base, "GET", asset)
                assert st == 200, f"{asset} returned {st}"
                assert marker in text, f"{asset} missing marker {marker}"
            print("[PASS] 1. Web Admin Console (/admin, /admin.css, /admin.js) served cleanly")

            # 2. 专属管理员账号密码登录 + 错误口令拒绝
            st, _ = api(base, "POST", "/api/admin/login", {"name": "admin", "password": "wrong"})
            assert st == 401, f"expected 401 for wrong pwd, got {st}"

            st, admin_auth = api(base, "POST", "/api/admin/login",
                                 {"name": "admin", "password": "admin123456"})
            assert st == 200 and admin_auth["user"]["role"] == "admin", admin_auth
            admin_token = admin_auth["token"]

            st, me = api(base, "GET", "/api/admin/me", token=admin_token)
            assert st == 200 and me["user"]["name"] == "admin"

            # 自动导入的演示账号 xiaoyu / demo1234 也可正常普通登录，且无权进管理后台
            st, demo_login = api(base, "POST", "/api/login", {"name": "xiaoyu", "password": "demo1234"})
            assert st == 200 and demo_login["user"]["name"] == "xiaoyu", demo_login
            st, _ = api(base, "POST", "/api/admin/login", {"name": "xiaoyu", "password": "demo1234"})
            assert st == 403, f"demo user xiaoyu must not enter admin mode, got {st}"
            print("[PASS] 2. Dedicated Admin login, /api/admin/me & auto-seeded demo user login verified")

            # 3. 注册普通用户 alice，写入兴趣/收藏/足迹/游记/评论，并校验普通用户不能进管理后台
            st, reg = api(base, "POST", "/api/register", {"name": "alice", "password": "alice1234"})
            assert st == 200, reg
            alice_uid = reg["uid"]
            alice_token = reg["token"]

            st, _ = api(base, "POST", "/api/admin/login", {"name": "alice", "password": "alice1234"})
            assert st == 403, f"regular user must get 403 on /api/admin/login, got {st}"
            st, _ = api(base, "GET", "/api/admin/users", token=alice_token)
            assert st == 403, f"regular user must get 403 on /api/admin/users, got {st}"

            assert api(base, "POST", f"/api/users/{alice_uid}/interests",
                       {"tags": ["古建", "摄影"]}, token=alice_token)[0] == 200
            assert api(base, "POST", f"/api/users/{alice_uid}/favorites",
                       {"poiUid": 12, "on": True}, token=alice_token)[0] == 200
            assert api(base, "POST", f"/api/users/{alice_uid}/history",
                       {"poiUid": 34}, token=alice_token)[0] == 200

            st, d_res = api(base, "POST", "/api/diaries", {
                "title": "故宫秋日实拍攻略",
                "authorId": "alice",
                "authorName": "alice",
                "destination": "故宫博物院",
                "content": "角楼日落非常震撼，推荐下午四点前往拍摄。",
                "tags": ["故宫", "摄影"],
            }, token=alice_token)
            assert st == 200, d_res
            diary_id = d_res["id"]

            st, c1 = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
                "author": "alice",
                "rating": 5.0,
                "content": "这篇攻略特别实用，省了好多排队时间！",
            }, token=alice_token)
            assert st == 200 and c1["id"] > 0, c1
            cid1 = c1["id"]
            print("[PASS] 3. Regular user isolation (403) + user activity creation verified")

            # 4. 管理员深度读取 alice 完整数据
            st, detail_res = api(base, "GET", f"/api/admin/users/{alice_uid}", token=admin_token)
            assert st == 200, detail_res
            u = detail_res["user"]
            assert u["name"] == "alice"
            assert set(u["interests"]) == {"古建", "摄影"}
            assert 12 in u["favorites"]
            assert 34 in u["history"]
            assert len(u["diaries"]) == 1 and u["diaries"][0]["id"] == diary_id
            assert len(u["comments"]) == 1 and u["comments"][0]["id"] == cid1
            print("[PASS] 4. Admin deep read of user profile/interests/favorites/history/diaries/comments")

            # 5. 封禁用户：已有 Token 立刻失效 + 阻止新登录；解封后恢复
            st, ban_res = api(base, "POST", f"/api/admin/users/{alice_uid}/ban", {
                "status": "banned",
                "reason": "发布恶意推广广告",
                "durationHours": 24,
            }, token=admin_token)
            assert st == 200 and ban_res["user"]["status"] == "banned", ban_res

            st, err_tok = api(base, "GET", f"/api/users/{alice_uid}", token=alice_token)
            assert st == 403 and "封禁" in err_tok.get("error", ""), err_tok

            st, err_login = api(base, "POST", "/api/login",
                                {"name": "alice", "password": "alice1234"})
            assert st == 403 and "发布恶意推广广告" in err_login.get("error", ""), err_login

            st, unban_res = api(base, "POST", f"/api/admin/users/{alice_uid}/ban", {
                "status": "active", "reason": "申诉通过", "durationHours": 0,
            }, token=admin_token)
            assert st == 200 and unban_res["user"]["status"] == "active"

            st, relogin = api(base, "POST", "/api/login",
                              {"name": "alice", "password": "alice1234"})
            assert st == 200, relogin
            alice_token = relogin["token"]
            print("[PASS] 5. User ban (immediate token + login block) & unban verified")

            # 6. 禁言用户：允许登录与读取，拦截发表评论/游记；解除后恢复
            st, _ = api(base, "POST", f"/api/admin/users/{alice_uid}/ban", {
                "status": "muted", "reason": "刷屏灌水", "durationHours": 1,
            }, token=admin_token)
            assert st == 200

            assert api(base, "GET", f"/api/users/{alice_uid}", token=alice_token)[0] == 200
            st, muted_err = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
                "author": "alice", "rating": 4.0, "content": "测试禁言期间发评",
            }, token=alice_token)
            assert st == 403 and "禁言" in muted_err.get("error", ""), muted_err

            st, muted_diary = api(base, "POST", "/api/diaries", {
                "title": "禁言游记", "destination": "北京", "content": "test",
            }, token=alice_token)
            assert st == 403 and "禁言" in muted_diary.get("error", ""), muted_diary

            assert api(base, "POST", f"/api/admin/users/{alice_uid}/ban",
                       {"status": "active"}, token=admin_token)[0] == 200
            print("[PASS] 6. User mute (allows read, blocks comments & diaries) verified")

            # 7. 评论区违禁词配置：block 拒绝（含插空格绕过）、mask 自动打码 ***
            st, bw_add = api(base, "POST", "/api/admin/banned-words", {
                "words": ["刷单返现"], "mode": "block", "category": "诈骗风险",
            }, token=admin_token)
            assert st == 200 and bw_add["added"] == 1, bw_add

            st, bw_mask = api(base, "POST", "/api/admin/banned-words", {
                "words": ["坑爹"], "mode": "mask", "category": "辱骂攻击",
            }, token=admin_token)
            assert st == 200 and bw_mask["added"] == 1, bw_mask
            mask_word_id = bw_mask["items"][0]["id"]

            # 实时检测模拟器
            st, test_mod = api(base, "POST", "/api/admin/banned-words/test",
                               {"text": "加我 刷 单 返 现 兼职"}, token=admin_token)
            assert st == 200 and test_mod["blocked"] and "刷单返现" in test_mod["blockedWords"], test_mod

            # 实际评论提交被 block 拦截（含空格绕过）
            st, blk = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
                "author": "alice", "rating": 5.0, "content": "欢迎 刷 单 返 现 日赚五百",
            }, token=alice_token)
            assert st == 400 and "违禁词" in blk.get("error", ""), blk

            # 实际评论提交触发 mask 自动打码为 ***
            st, msk = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
                "author": "alice", "rating": 3.0, "content": "这个排队设计真的太坑爹了",
            }, token=alice_token)
            assert st == 200 and msk["filtered"] is True and msk["content"] == "这个排队设计真的太***了", msk
            cid_masked = msk["id"]

            # 修改违禁词策略并删除测试
            st, _ = api(base, "PUT", f"/api/admin/banned-words/{mask_word_id}",
                        {"mode": "block", "category": "自定义"}, token=admin_token)
            assert st == 200
            print("[PASS] 7. Banned words block (anti-space-evasion), mask (***), update & live test verified")

            # 8. 评论封禁屏蔽 / 恢复 / 全站扫描 / 彻底删除（含楼中楼）
            st, _ = api(base, "POST", f"/api/admin/comments/{cid1}/status", {
                "status": "hidden", "reason": "广告嫌疑",
            }, token=admin_token)
            assert st == 200

            st, pub_diaries = api(base, "GET", "/api/diaries")
            pub_comments = pub_diaries["diaries"][0]["comments"]
            c1_pub = next(c for c in pub_comments if c["id"] == cid1)
            assert c1_pub["hidden"] is True and "已被管理员屏蔽" in c1_pub["content"], c1_pub

            # 管理员视角仍可看到原文
            st, adm_comments = api(base, "GET", "/api/admin/comments?status=hidden", token=admin_token)
            c1_adm = next(c for c in adm_comments["comments"] if c["id"] == cid1)
            assert "省了好多排队时间" in c1_adm["content"], c1_adm

            # 恢复展示
            st, _ = api(base, "POST", f"/api/admin/comments/{cid1}/status", {
                "status": "normal", "reason": "",
            }, token=admin_token)
            assert st == 200
            st, pub_diaries2 = api(base, "GET", "/api/diaries")
            c1_pub2 = next(c for c in pub_diaries2["diaries"][0]["comments"] if c["id"] == cid1)
            assert c1_pub2["hidden"] is False and "省了好多排队时间" in c1_pub2["content"]

            # 存量评论全站违禁词扫描 + 一键屏蔽
            st, c_scan = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
                "author": "alice", "rating": 4.0, "content": "这是一条历史存量评论包含特殊标记XYZ99",
            }, token=alice_token)
            assert st == 200
            cid_scan = c_scan["id"]
            assert api(base, "POST", "/api/admin/banned-words", {
                "words": ["特殊标记XYZ99"], "mode": "block", "category": "自定义",
            }, token=admin_token)[0] == 200
            st, scan_prev = api(base, "POST", "/api/admin/comments/scan",
                                {"action": "preview"}, token=admin_token)
            assert st == 200 and scan_prev["matchedCount"] >= 1, scan_prev
            st, scan_hide = api(base, "POST", "/api/admin/comments/scan",
                                {"action": "hide"}, token=admin_token)
            assert st == 200 and scan_hide["affectedCount"] >= 1, scan_hide

            # 创建楼中楼回复并彻底删除主评 -> 级联删除两条
            st, c_reply = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
                "author": "alice", "parentId": cid_masked, "content": "回复自己一条",
            }, token=alice_token)
            assert st == 200
            st, del_c = api(base, "DELETE", f"/api/admin/comments/{cid_masked}", token=admin_token)
            assert st == 200 and del_c["deletedCount"] == 2, del_c
            print("[PASS] 8. Comment hide/restore, full-site banned-word scan, and cascading delete verified")

            # 9. 审计日志、数据概览与导出快照
            st, dash = api(base, "GET", "/api/admin/dashboard", token=admin_token)
            assert st == 200 and dash["summary"]["totalUsers"] >= 2
            assert dash["summary"]["hiddenComments"] >= 1

            st, logs = api(base, "GET", "/api/admin/logs?limit=50", token=admin_token)
            assert st == 200 and len(logs["logs"]) >= 8
            actions = {item["action"] for item in logs["logs"]}
            for expected in ("admin_login", "ban_user", "mute_user", "unban_user",
                             "add_banned_word", "hide_comment", "delete_comment", "scan_comments"):
                assert expected in actions, f"missing audit action {expected} in {actions}"

            st, exp = api(base, "GET", "/api/admin/export", token=admin_token)
            assert st == 200 and "users" in exp and "bannedWords" in exp and "logs" in exp

            # 重置口令 & 删号
            st, _ = api(base, "POST", f"/api/admin/users/{alice_uid}/reset-password",
                        {"newPassword": "newpass999"}, token=admin_token)
            assert st == 200
            assert api(base, "POST", "/api/login",
                       {"name": "alice", "password": "newpass999"})[0] == 200
            st, _ = api(base, "DELETE", f"/api/admin/users/{alice_uid}", token=admin_token)
            assert st == 200
            print("[PASS] 9. Dashboard KPIs, Audit Logs, JSON Export, Reset Password & User Delete verified")
            # 10. 实时同步版本号 (/api/sync/version) + 旅友广场 / 关注 / 私信互通
            st, srv_info = api(base, "GET", "/api/server-info")
            assert st == 200 and srv_info["version"] == "2.1", srv_info

            st, v0 = api(base, "GET", "/api/sync/version")
            assert st == 200 and v0["commentsRev"] > 0 and v0["usersRev"] > 0, v0

            # 注册第二名旅友 bob，验证 usersRev 递增且彼此在旅友广场可见
            st, bob = api(base, "POST", "/api/register", {"name": "bob_travel", "password": "bob12345"})
            assert st == 200, bob
            bob_uid = bob["uid"]
            bob_token = bob["token"]
            st, v1 = api(base, "GET", "/api/sync/version")
            assert v1["usersRev"] > v0["usersRev"], (v0, v1)

            # 登录 xiaoyu 关注 bob 并查看 bob 公开主页
            st, xy = api(base, "POST", "/api/login", {"name": "xiaoyu", "password": "demo1234"})
            assert st == 200
            xy_token = xy["token"]
            xy_uid = xy["uid"]

            st, flw = api(base, "POST", f"/api/users/{bob_uid}/follow", {"follow": True}, token=xy_token)
            assert st == 200 and flw["following"] is True and flw["followerCount"] == 1, flw

            st, sq = api(base, "GET", "/api/community/users?q=bob_travel", token=xy_token)
            assert st == 200 and len(sq["users"]) == 1 and sq["users"][0]["isFollowing"] is True, sq

            st, prof = api(base, "GET", f"/api/community/users/{bob_uid}", token=xy_token)
            assert st == 200 and prof["user"]["followerCount"] == 1, prof

            # 站内私信互通（含违禁词拦截 + 正常送达 + messagesRev 递增 + 未读计数）
            st, dm_blk = api(base, "POST", "/api/messages",
                             {"toUid": bob_uid, "content": "来刷单返现吧"}, token=xy_token)
            assert st == 400 and "违禁词" in dm_blk.get("error", ""), dm_blk

            st, dm_ok = api(base, "POST", "/api/messages",
                            {"toUid": bob_uid, "content": "周末一起去故宫拍照吗？"}, token=xy_token)
            assert st == 200 and dm_ok["message"]["content"] == "周末一起去故宫拍照吗？", dm_ok
            st, v2 = api(base, "GET", "/api/sync/version")
            assert v2["messagesRev"] > v1["messagesRev"]

            st, convs = api(base, "GET", "/api/messages/conversations", token=bob_token)
            assert st == 200 and len(convs["conversations"]) == 1
            assert convs["conversations"][0]["peerUid"] == xy_uid
            assert convs["conversations"][0]["unreadCount"] == 1

            st, msgs = api(base, "GET", f"/api/messages?peerUid={xy_uid}", token=bob_token)
            assert st == 200 and len(msgs["messages"]) == 1 and msgs["messages"][0]["content"] == "周末一起去故宫拍照吗？"

            # 验证管理员删除评论时 commentsRev 立刻递增，驱动所有客户端实时刷新
            st, c_rt = api(base, "POST", f"/api/diaries/{diary_id}/comments", {
                "author": "bob_travel", "rating": 5.0, "content": "待实时删除测试评论",
            }, token=bob_token)
            assert st == 200
            cid_rt = c_rt["id"]
            st, v_before_del = api(base, "GET", "/api/sync/version")
            assert api(base, "DELETE", f"/api/admin/comments/{cid_rt}", token=admin_token)[0] == 200
            st, v_after_del = api(base, "GET", "/api/sync/version")
            assert v_after_del["commentsRev"] > v_before_del["commentsRev"]

            print("[PASS] 10. Real-time sync version, traveler square, follow, DMs & live comment delete rev verified")

            # 11. 游记删除权限校验：非作者普通游客禁止删除他人游记（403），作者本人与管理员可删（200）
            st, bob_diary = api(base, "POST", "/api/diaries", {
                "title": "Bob 的西湖骑行日志",
                "authorId": str(bob_uid),
                "authorName": "bob_travel",
                "destination": "西湖",
                "content": "苏堤春晓骑行一圈，风景很赞。",
            }, token=bob_token)
            assert st == 200, bob_diary
            bob_did = bob_diary["id"]

            # 另一位普通游客（charlie_travel）尝试删除 Bob 的游记必须被拒绝（403）
            st, charlie = api(base, "POST", "/api/register", {"name": "charlie_travel", "password": "charlie123"})
            assert st == 200, charlie
            charlie_token = charlie["token"]
            st, forbid_del = api(base, "DELETE", f"/api/diaries/{bob_did}", token=charlie_token)
            assert st == 403, (st, forbid_del)

            # Bob 本人删除自己的游记应成功
            st, self_del = api(base, "DELETE", f"/api/diaries/{bob_did}", token=bob_token)
            assert st == 200 and self_del.get("ok") is True, (st, self_del)

            # 管理员可在管理平台删除任意游记并记入审计日志
            st, bob_diary2 = api(base, "POST", "/api/diaries", {
                "title": "待管理员下架测试游记",
                "authorId": str(bob_uid),
                "authorName": "bob_travel",
                "destination": "故宫",
                "content": "管理员删除测试内容。",
            }, token=bob_token)
            assert st == 200, bob_diary2
            bob_did2 = bob_diary2["id"]
            st, adm_del = api(base, "DELETE", f"/api/admin/diaries/{bob_did2}", token=admin_token)
            assert st == 200 and adm_del.get("ok") is True, (st, adm_del)

            print("[PASS] 11. Diary delete ownership & admin authorization verified (403 for others, 200 for owner/admin)")
            print("\n=== ALL PLATFORM & ADMIN FULL-STACK TESTS PASSED (11/11) ===")
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()


if __name__ == "__main__":
    run_tests()
