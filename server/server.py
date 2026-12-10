#!/usr/bin/env python3
"""智游系统 · 服务端 API

单文件实现，只依赖 Python 3.8+ 标准库（http.server / sqlite3 / hmac / hashlib），
无需 pip 安装任何东西。设计目标：

  * 存储账号、兴趣画像、收藏、足迹、日记与评论等「需要跨设备共享」的数据；
  * 459 条景点目录、路网拓扑、地图瓦片属于只读静态数据，随客户端分发，不在此库；
  * 密码永不明文落库：新注册用 PBKDF2-HMAC-SHA256（12 万轮）；
    旧版客户端迁移过来的账号保留原 FNV-1a 摘要格式，服务端按同算法校验，
    因此老用户口令无需重置即可继续登录；
  * 认证用 HMAC-SHA256 签名的无状态 Bearer Token，服务端不存会话表。

用法：
    python3 server.py --host 0.0.0.0 --port 8710 --db /opt/travel_system/data/travel.db
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import hmac
import json
import mimetypes
import os
import re
import secrets
import sqlite3
import sys
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.error import HTTPError, URLError
from urllib.parse import parse_qs, urlparse
from urllib.request import Request, urlopen

# ---------------------------------------------------------------------------
# 常量
# ---------------------------------------------------------------------------
PBKDF2_ROUNDS = 120_000
TOKEN_TTL_SECONDS = 30 * 24 * 3600      # 30 天
MAX_BODY_BYTES = 8 * 1024 * 1024        # 单请求上限 8 MB（日记正文可能较长）
HISTORY_LIMIT = 20
MAX_INTERESTS = 12
NAME_PATTERN = re.compile(r"^[^\s,|\\\"]{1,32}$")
MIN_PASSWORD_LEN = 4

SCHEMA_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "schema.sql")


# ---------------------------------------------------------------------------
# 密码摘要
# ---------------------------------------------------------------------------
def _hex16(value: int) -> str:
    return format(value & 0xFFFFFFFFFFFFFFFF, "016x")


def _fnv1a(text: str) -> int:
    h = 14695981039346656037
    for byte in text.encode("utf-8"):
        h ^= byte
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def legacy_fnv_hash(password: str, salt: str) -> str:
    """复刻客户端 UserService::hashPassword（1024 轮 FNV-1a），用于校验老账号。"""
    digest = _fnv1a(salt + password)
    for _ in range(1024):
        digest = _fnv1a(_hex16(digest) + salt)
    return _hex16(digest) + _hex16(_fnv1a(salt + _hex16(digest)))


def make_password_record(password: str) -> tuple[str, str]:
    """返回 (salt, password_hash)，格式 pbkdf2_sha256$轮数$盐$摘要。"""
    salt = secrets.token_hex(16)
    digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"),
                                 salt.encode("utf-8"), PBKDF2_ROUNDS).hex()
    return salt, f"pbkdf2_sha256${PBKDF2_ROUNDS}${salt}${digest}"


def verify_password(password: str, salt: str, stored: str) -> bool:
    if stored.startswith("pbkdf2_sha256$"):
        parts = stored.split("$")
        if len(parts) != 4:
            return False
        rounds = int(parts[1])
        digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"),
                                     parts[2].encode("utf-8"), rounds).hex()
        return hmac.compare_digest(digest, parts[3])
    if stored.startswith("fnv1a1024$"):
        expected = stored.split("$", 1)[1]
        return hmac.compare_digest(legacy_fnv_hash(password, salt), expected)
    # 兼容早期只存裸摘要的记录
    return hmac.compare_digest(legacy_fnv_hash(password, salt), stored)


# ---------------------------------------------------------------------------
# Token
# ---------------------------------------------------------------------------
class TokenSigner:
    def __init__(self, secret: bytes):
        self._secret = secret

    def issue(self, uid: int) -> str:
        exp = int(time.time()) + TOKEN_TTL_SECONDS
        payload = f"{uid}:{exp}".encode("ascii")
        mac = hmac.new(self._secret, payload, hashlib.sha256).digest()
        raw = payload + b"." + mac
        return base64.urlsafe_b64encode(raw).decode("ascii").rstrip("=")

    def verify(self, token: str) -> int | None:
        try:
            padded = token + "=" * (-len(token) % 4)
            raw = base64.urlsafe_b64decode(padded.encode("ascii"))
            # 用第一个点切分：payload 是 ASCII "uid:exp" 不含点，而 MAC 是 32 字节原始
            # 二进制，约有 1/8 概率自身含有 0x2E，用 rsplit 会从 MAC 内部切开导致
            # 校验随机失败（实测 12% 偶发 401）。
            payload, mac = raw.split(b".", 1)
            uid_text, exp_text = payload.split(b":")
            expected = hmac.new(self._secret, payload, hashlib.sha256).digest()
            if not hmac.compare_digest(mac, expected):
                return None
            if int(exp_text) < int(time.time()):
                return None
            return int(uid_text)
        except Exception:
            return None


# ---------------------------------------------------------------------------
# 数据库
# ---------------------------------------------------------------------------
class Store:
    def __init__(self, db_path: str):
        os.makedirs(os.path.dirname(os.path.abspath(db_path)), exist_ok=True)
        self._lock = threading.RLock()
        self._conn = sqlite3.connect(db_path, check_same_thread=False)
        self._conn.row_factory = sqlite3.Row
        with self._lock:
            self._conn.execute("PRAGMA journal_mode=WAL")
            self._conn.execute("PRAGMA foreign_keys=ON")
            with open(SCHEMA_PATH, "r", encoding="utf-8") as fh:
                self._conn.executescript(fh.read())
            self._migrate()
            self._conn.commit()

    def _migrate(self) -> None:
        """把旧库补齐到当前结构（只在缺列时执行，已有数据不动）。"""
        cols = {row["name"] for row in self._conn.execute("PRAGMA table_info(users)")}
        if "role" not in cols:
            self._conn.execute(
                "ALTER TABLE users ADD COLUMN role TEXT NOT NULL DEFAULT 'user'")
            # 旧库第一个账号视为管理员，避免升级后没人能管理用户表
            self._conn.execute(
                "UPDATE users SET role = 'admin' WHERE uid = (SELECT MIN(uid) FROM users)")
        # 评论楼中楼：旧库的 diary_comments 没有 parent_id，补一列默认 0（即全部视为顶层）
        ccols = {row["name"] for row in self._conn.execute("PRAGMA table_info(diary_comments)")}
        if ccols and "parent_id" not in ccols:
            self._conn.execute(
                "ALTER TABLE diary_comments ADD COLUMN parent_id INTEGER NOT NULL DEFAULT 0")
        if ccols:
            # 索引必须等列补齐之后再建。schema.sql 是 executescript 先跑的，
            # 那里若直接 CREATE INDEX ... (parent_id)，旧库会报 no such column。
            self._conn.execute(
                "CREATE INDEX IF NOT EXISTS idx_comments_parent"
                " ON diary_comments(parent_id)")

    # -- 基础 ------------------------------------------------------------
    def _q(self, sql: str, args: tuple = ()) -> list[sqlite3.Row]:
        with self._lock:
            return self._conn.execute(sql, args).fetchall()

    def _x(self, sql: str, args: tuple = ()) -> sqlite3.Cursor:
        with self._lock:
            cur = self._conn.execute(sql, args)
            self._conn.commit()
            return cur

    # -- 账号 ------------------------------------------------------------
    def create_user(self, name: str, password: str) -> tuple[int | None, str]:
        if not NAME_PATTERN.match(name):
            return None, "用户名不合法（1-32 字符，不能含空格、逗号、竖线、引号）"
        if len(password) < MIN_PASSWORD_LEN:
            return None, f"密码至少 {MIN_PASSWORD_LEN} 位"
        if self._q("SELECT 1 FROM users WHERE name = ?", (name,)):
            return None, "用户名已被占用"
        salt, record = make_password_record(password)
        now = int(time.time())
        # 第一个注册的账号自动成为管理员（与客户端 ensureDefaultAdmin 语义一致）
        role = "admin" if not self._q("SELECT 1 FROM users LIMIT 1") else "user"
        cur = self._x(
            "INSERT INTO users(name, password_hash, salt, role, created_at, updated_at)"
            " VALUES(?,?,?,?,?,?)", (name, record, salt, role, now, now))
        return int(cur.lastrowid), ""

    def import_legacy_user(self, uid: int, name: str, salt: str, password_hash: str,
                           interests: list[str], favorites: list[int],
                           history: list[int], role: str = "user") -> None:
        """迁移旧客户端 CSV：保留原 salt/摘要与角色，老口令继续可登录。"""
        now = int(time.time())
        stored = password_hash if "$" in password_hash else f"fnv1a1024${password_hash}"
        role = "admin" if role == "admin" else "user"
        self._x(
            "INSERT INTO users(uid, name, password_hash, salt, role, created_at, updated_at)"
            " VALUES(?,?,?,?,?,?,?)"
            " ON CONFLICT(uid) DO UPDATE SET name=excluded.name,"
            " password_hash=excluded.password_hash, salt=excluded.salt,"
            " role=excluded.role, updated_at=excluded.updated_at",
            (uid, name, stored, salt, role, now, now))
        self._x("DELETE FROM user_interests WHERE uid = ?", (uid,))
        for tag in interests:
            self._x("INSERT OR IGNORE INTO user_interests(uid, tag) VALUES(?,?)", (uid, tag))
        self._x("DELETE FROM user_favorites WHERE uid = ?", (uid,))
        for poi in favorites:
            self._x("INSERT OR IGNORE INTO user_favorites(uid, poi_uid, created_at)"
                    " VALUES(?,?,?)", (uid, poi, now))
        self._x("DELETE FROM user_history WHERE uid = ?", (uid,))
        for poi in history[:HISTORY_LIMIT]:
            self._x("INSERT OR IGNORE INTO user_history(uid, poi_uid, visited_at)"
                    " VALUES(?,?,?)", (uid, poi, now))

    def authenticate(self, name: str, password: str) -> int | None:
        rows = self._q("SELECT uid, salt, password_hash FROM users WHERE name = ?", (name,))
        if not rows:
            return None
        row = rows[0]
        if verify_password(password, row["salt"], row["password_hash"]):
            return int(row["uid"])
        return None

    def user_exists(self, uid: int) -> bool:
        return bool(self._q("SELECT 1 FROM users WHERE uid = ?", (uid,)))

    def is_admin(self, uid: int) -> bool:
        rows = self._q("SELECT role FROM users WHERE uid = ?", (uid,))
        return bool(rows and rows[0]["role"] == "admin")

    def change_password(self, uid: int, old_password: str, new_password: str) -> tuple[bool, str]:
        if len(new_password) < MIN_PASSWORD_LEN:
            return False, f"新密码至少 {MIN_PASSWORD_LEN} 位"
        rows = self._q("SELECT salt, password_hash FROM users WHERE uid = ?", (uid,))
        if not rows:
            return False, "用户不存在"
        row = rows[0]
        if not verify_password(old_password, row["salt"], row["password_hash"]):
            return False, "原口令不正确"
        salt, record = make_password_record(new_password)
        self._x("UPDATE users SET salt = ?, password_hash = ?, updated_at = ? WHERE uid = ?",
                (salt, record, int(time.time()), uid))
        return True, ""

    def reset_password(self, uid: int, new_password: str) -> tuple[bool, str]:
        if len(new_password) < MIN_PASSWORD_LEN:
            return False, f"新密码至少 {MIN_PASSWORD_LEN} 位"
        if not self.user_exists(uid):
            return False, "用户不存在"
        salt, record = make_password_record(new_password)
        self._x("UPDATE users SET salt = ?, password_hash = ?, updated_at = ? WHERE uid = ?",
                (salt, record, int(time.time()), uid))
        return True, ""

    def set_role(self, uid: int, role: str) -> tuple[bool, str]:
        if role not in ("admin", "user"):
            return False, "非法角色"
        rows = self._q("SELECT role FROM users WHERE uid = ?", (uid,))
        if not rows:
            return False, "用户不存在"
        if rows[0]["role"] == "admin" and role != "admin":
            admins = int(self._q("SELECT COUNT(*) AS c FROM users WHERE role = 'admin'")[0]["c"])
            if admins <= 1:
                return False, "系统至少要保留一名管理员"
        self._x("UPDATE users SET role = ?, updated_at = ? WHERE uid = ?",
                (role, int(time.time()), uid))
        return True, ""

    def delete_user(self, uid: int) -> tuple[bool, str]:
        rows = self._q("SELECT role FROM users WHERE uid = ?", (uid,))
        if not rows:
            return False, "用户不存在"
        if rows[0]["role"] == "admin":
            admins = int(self._q("SELECT COUNT(*) AS c FROM users WHERE role = 'admin'")[0]["c"])
            if admins <= 1:
                return False, "不能删除最后一个管理员"
        self._x("DELETE FROM users WHERE uid = ?", (uid,))
        return True, ""

    def user_payload(self, uid: int) -> dict | None:
        rows = self._q("SELECT uid, name, role, created_at FROM users WHERE uid = ?", (uid,))
        if not rows:
            return None
        row = rows[0]
        interests = [r["tag"] for r in
                     self._q("SELECT tag FROM user_interests WHERE uid = ? ORDER BY tag", (uid,))]
        favorites = [int(r["poi_uid"]) for r in
                     self._q("SELECT poi_uid FROM user_favorites WHERE uid = ?"
                             " ORDER BY created_at", (uid,))]
        history = [int(r["poi_uid"]) for r in
                   self._q("SELECT poi_uid FROM user_history WHERE uid = ?"
                           " ORDER BY visited_at DESC LIMIT ?", (uid, HISTORY_LIMIT))]
        return {"uid": int(row["uid"]), "name": row["name"],
                "role": row["role"] or "user",
                "createdAt": int(row["created_at"]),
                "interests": interests, "favorites": favorites, "history": history}

    def list_users(self) -> list[dict]:
        # 列表页要展示「兴趣标签」与「收藏/足迹条数」，但不应泄露他人收藏明细，
        # 所以这里只回聚合计数 + 标签名。
        out = []
        for row in self._q("SELECT uid, name, role FROM users ORDER BY uid"):
            uid = int(row["uid"])
            tags = [r["tag"] for r in
                    self._q("SELECT tag FROM user_interests WHERE uid = ? ORDER BY tag", (uid,))]
            favs = self._q("SELECT COUNT(*) AS n FROM user_favorites WHERE uid = ?", (uid,))
            hist = self._q("SELECT COUNT(*) AS n FROM user_history WHERE uid = ?", (uid,))
            out.append({"uid": uid, "name": row["name"], "role": row["role"] or "user",
                        "interests": tags,
                        "favoriteCount": int(favs[0]["n"]) if favs else 0,
                        "historyCount": int(hist[0]["n"]) if hist else 0})
        return out

    def set_interests(self, uid: int, tags: list[str]) -> list[str]:
        cleaned: list[str] = []
        for tag in tags:
            tag = tag.strip()
            if tag and tag not in cleaned and len(cleaned) < MAX_INTERESTS:
                cleaned.append(tag)
        self._x("DELETE FROM user_interests WHERE uid = ?", (uid,))
        for tag in cleaned:
            self._x("INSERT OR IGNORE INTO user_interests(uid, tag) VALUES(?,?)", (uid, tag))
        return cleaned

    def set_favorite(self, uid: int, poi_uid: int, on: bool) -> None:
        if on:
            self._x("INSERT OR IGNORE INTO user_favorites(uid, poi_uid, created_at)"
                    " VALUES(?,?,?)", (uid, poi_uid, int(time.time())))
        else:
            self._x("DELETE FROM user_favorites WHERE uid = ? AND poi_uid = ?", (uid, poi_uid))

    def record_visit(self, uid: int, poi_uid: int) -> None:
        self._x("INSERT INTO user_history(uid, poi_uid, visited_at) VALUES(?,?,?)"
                " ON CONFLICT(uid, poi_uid) DO UPDATE SET visited_at=excluded.visited_at",
                (uid, poi_uid, int(time.time())))
        # 只保留最近 HISTORY_LIMIT 条
        self._x(
            "DELETE FROM user_history WHERE uid = ? AND poi_uid NOT IN ("
            "  SELECT poi_uid FROM user_history WHERE uid = ?"
            "  ORDER BY visited_at DESC LIMIT ?)", (uid, uid, HISTORY_LIMIT))

    # -- 日记 ------------------------------------------------------------
    def _diary_payload(self, row: sqlite3.Row, viewer_uid: int | None = None) -> dict:
        did = int(row["id"])
        tags = [r["tag"] for r in
                self._q("SELECT tag FROM diary_tags WHERE diary_id = ?", (did,))]
        media = self._q("SELECT kind, path FROM diary_media WHERE diary_id = ? ORDER BY id", (did,))
        comments = self._q(
            "SELECT id, author, rating, content, source, date, parent_id FROM diary_comments"
            " WHERE diary_id = ? ORDER BY id", (did,))
        # 赞踩计数与「我看到的那一票」一次性聚合取回，避免每条评论各查两次库。
        # myReaction 只有带了有效 token 才有意义（游客全是 0）。
        like_rows = self._q(
            "SELECT comment_id, COUNT(*) c FROM comment_reactions WHERE kind = 1"
            " AND comment_id IN (SELECT id FROM diary_comments WHERE diary_id = ?)"
            " GROUP BY comment_id", (did,))
        dislike_rows = self._q(
            "SELECT comment_id, COUNT(*) c FROM comment_reactions WHERE kind = -1"
            " AND comment_id IN (SELECT id FROM diary_comments WHERE diary_id = ?)"
            " GROUP BY comment_id", (did,))
        likes = {int(r["comment_id"]): int(r["c"]) for r in like_rows}
        dislikes = {int(r["comment_id"]): int(r["c"]) for r in dislike_rows}
        mine = {}
        if viewer_uid is not None:
            for r in self._q(
                    "SELECT comment_id, kind FROM comment_reactions WHERE uid = ?"
                    " AND comment_id IN (SELECT id FROM diary_comments WHERE diary_id = ?)",
                    (int(viewer_uid), did)):
                mine[int(r["comment_id"])] = int(r["kind"])
        return {
            "id": did, "title": row["title"], "authorId": row["author_id"],
            "authorName": row["author_name"], "destination": row["destination"],
            "sourceInfo": row["source_info"], "content": row["content"],
            "tags": tags,
            "imagePaths": [m["path"] for m in media if m["kind"] == "image"],
            "videoPaths": [m["path"] for m in media if m["kind"] == "video"],
            "comments": [{"id": int(c["id"]), "parentId": int(c["parent_id"]),
                          "author": c["author"], "rating": float(c["rating"]),
                          "content": c["content"], "source": c["source"],
                          "date": c["date"],
                          "likes": likes.get(int(c["id"]), 0),
                          "dislikes": dislikes.get(int(c["id"]), 0),
                          "myReaction": mine.get(int(c["id"]), 0)} for c in comments],
            "views": int(row["views"]), "ratingSum": float(row["rating_sum"]),
            "ratingCount": int(row["rating_count"]),
            "createdAt": int(row["created_at"]),
            "compressionAlgo": int(row["compression_algo"]),
            "originalContentBytes": int(row["original_bytes"]),
            "compressedContentBytes": int(row["compressed_bytes"]),
        }

    def list_diaries(self, viewer_uid: int | None = None) -> list[dict]:
        return [self._diary_payload(r, viewer_uid) for r in
                self._q("SELECT * FROM diaries ORDER BY id")]

    def upsert_diary(self, d: dict) -> int:
        did = int(d.get("id") or 0)
        if did <= 0:
            did = int(self._x("SELECT COALESCE(MAX(id),0)+1 FROM diaries").fetchone()[0])
        now = int(time.time())
        self._x(
            "INSERT INTO diaries(id, title, author_id, author_name, destination, source_info,"
            " content, views, rating_sum, rating_count, created_at, compression_algo,"
            " original_bytes, compressed_bytes, updated_at)"
            " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"
            " ON CONFLICT(id) DO UPDATE SET title=excluded.title,"
            " author_id=excluded.author_id, author_name=excluded.author_name,"
            " destination=excluded.destination, source_info=excluded.source_info,"
            " content=excluded.content, views=excluded.views,"
            " rating_sum=excluded.rating_sum, rating_count=excluded.rating_count,"
            " created_at=excluded.created_at, compression_algo=excluded.compression_algo,"
            " original_bytes=excluded.original_bytes,"
            " compressed_bytes=excluded.compressed_bytes, updated_at=excluded.updated_at",
            (did, d.get("title", ""), d.get("authorId", ""), d.get("authorName", ""),
             d.get("destination", ""), d.get("sourceInfo", ""), d.get("content", ""),
             int(d.get("views", 0)), float(d.get("ratingSum", 0.0)),
             int(d.get("ratingCount", 0)), int(d.get("createdAt", 0)),
             int(d.get("compressionAlgo", 1)), int(d.get("originalContentBytes", 0)),
             int(d.get("compressedContentBytes", 0)), now))

        self._x("DELETE FROM diary_tags WHERE diary_id = ?", (did,))
        for tag in d.get("tags", []):
            self._x("INSERT OR IGNORE INTO diary_tags(diary_id, tag) VALUES(?,?)", (did, tag))

        self._x("DELETE FROM diary_media WHERE diary_id = ?", (did,))
        for path in d.get("imagePaths", []):
            self._x("INSERT INTO diary_media(diary_id, kind, path) VALUES(?,?,?)",
                    (did, "image", path))
        for path in d.get("videoPaths", []):
            self._x("INSERT INTO diary_media(diary_id, kind, path) VALUES(?,?,?)",
                    (did, "video", path))

        # 评论允许客户端整体覆盖（日记是单一作者的聚合对象）
        self._x("DELETE FROM diary_comments WHERE diary_id = ?", (did,))
        # 分两趟写：先落顶层点评并记下「客户端 id → 数据库 id」，
        # 再按这个映射回填回复的 parent_id。
        # 一趟写完的话 reply 引用的是客户端那边的本地 id，插进库就对不上了，
        # 界面会把所有回复都当成孤儿提成顶层。
        id_map: dict[int, int] = {}
        pending_replies: list[tuple[int, int]] = []
        for c in d.get("comments", []):
            cur = self._x(
                "INSERT INTO diary_comments(diary_id, author, rating, content, source,"
                " date, created_at, parent_id) VALUES(?,?,?,?,?,?,?,0)",
                (did, c.get("author", ""), float(c.get("rating", 0.0)),
                 c.get("content", ""), c.get("source", ""), c.get("date", ""), now))
            new_id = int(cur.lastrowid)
            old_id = int(c.get("id") or 0)
            if old_id > 0:
                id_map[old_id] = new_id
            parent_old = int(c.get("parentId") or 0)
            if parent_old > 0:
                pending_replies.append((new_id, parent_old))
        for new_id, parent_old in pending_replies:
            parent_new = id_map.get(parent_old, 0)
            if parent_new > 0:
                self._x("UPDATE diary_comments SET parent_id = ? WHERE id = ?",
                        (parent_new, new_id))
        return did

    def delete_diary(self, did: int) -> bool:
        cur = self._x("DELETE FROM diaries WHERE id = ?", (did,))
        return cur.rowcount > 0

    def bump_views(self, did: int) -> int | None:
        cur = self._x("UPDATE diaries SET views = views + 1 WHERE id = ?", (did,))
        if cur.rowcount == 0:
            return None
        row = self._q("SELECT views FROM diaries WHERE id = ?", (did,))[0]
        return int(row["views"])

    def add_rating(self, did: int, score: float) -> bool:
        cur = self._x("UPDATE diaries SET rating_sum = rating_sum + ?,"
                      " rating_count = rating_count + 1 WHERE id = ?", (score, did))
        return cur.rowcount > 0

    def add_comment(self, did: int, c: dict) -> bool:
        if not self._q("SELECT 1 FROM diaries WHERE id = ?", (did,)):
            return False
        # 回复必须指向同一篇日记下已存在的评论，否则 parent_id 会指向别处
        parent_id = int(c.get("parentId") or 0)
        if parent_id > 0 and not self._q(
                "SELECT 1 FROM diary_comments WHERE id = ? AND diary_id = ?",
                (parent_id, did)):
            return False
        cur = self._x("INSERT INTO diary_comments(diary_id, author, rating, content, source,"
                      " date, created_at, parent_id) VALUES(?,?,?,?,?,?,?,?)",
                      (did, c.get("author", ""), float(c.get("rating", 0.0)),
                       c.get("content", ""), c.get("source", ""), c.get("date", ""),
                       int(time.time()), parent_id))
        c["id"] = int(cur.lastrowid)  # 回传给客户端，便于紧接着点赞/回复
        return True

    def react_comment(self, did: int, cid: int, uid: int, kind: int) -> int | None:
        """给评论点赞/点踩。kind: 1 赞、-1 踩、0 取消。

        与客户端同一套语义：再点同向＝取消，点反向＝自动撤掉另一票。
        返回该评论当前状态下「这个用户」的票（+1/-1/0）；评论不属于该日记返回 None。
        """
        if not self._q("SELECT 1 FROM diary_comments WHERE id = ? AND diary_id = ?", (cid, did)):
            return None
        current = self._q(
            "SELECT kind FROM comment_reactions WHERE comment_id = ? AND uid = ?", (cid, uid))
        cur_kind = int(current[0]["kind"]) if current else 0
        target = 0 if kind == cur_kind else kind
        if target == 0:
            self._x("DELETE FROM comment_reactions WHERE comment_id = ? AND uid = ?", (cid, uid))
        else:
            self._x(
                "INSERT INTO comment_reactions(comment_id, uid, kind, created_at)"
                " VALUES(?,?,?,?) ON CONFLICT(comment_id, uid)"
                " DO UPDATE SET kind = excluded.kind, created_at = excluded.created_at",
                (cid, uid, target, int(time.time())))
        return target

    def comment_reaction_counts(self, cid: int) -> tuple[int, int]:
        likes = int(self._q(
            "SELECT COUNT(*) c FROM comment_reactions WHERE comment_id = ? AND kind = 1",
            (cid,))[0]["c"])
        dislikes = int(self._q(
            "SELECT COUNT(*) c FROM comment_reactions WHERE comment_id = ? AND kind = -1",
            (cid,))[0]["c"])
        return likes, dislikes

    def stats(self) -> dict:
        return {
            "users": int(self._q("SELECT COUNT(*) c FROM users")[0]["c"]),
            "diaries": int(self._q("SELECT COUNT(*) c FROM diaries")[0]["c"]),
            "comments": int(self._q("SELECT COUNT(*) c FROM diary_comments")[0]["c"]),
        }


# ---------------------------------------------------------------------------
# HTTP 层
# ---------------------------------------------------------------------------
class ApiError(Exception):
    def __init__(self, status: int, message: str):
        super().__init__(message)
        self.status = status
        self.message = message


class Handler(BaseHTTPRequestHandler):
    server_version = "TravelSystemAPI/1.0"
    store: Store
    signer: TokenSigner
    tile_cache_dir: str = ""
    web_dir: str = ""
    downloads_dir: str = ""

    # -- 工具 ------------------------------------------------------------
    def log_message(self, fmt, *args):  # 精简日志，带时间戳
        sys.stderr.write("[%s] %s - %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"),
                                             self.address_string(), fmt % args))

    def _send(self, status: int, payload: dict) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Headers", "Content-Type, Authorization")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS")
        self.end_headers()
        self.wfile.write(body)

    def _read_json(self) -> dict:
        length = int(self.headers.get("Content-Length") or 0)
        if length <= 0:
            return {}
        if length > MAX_BODY_BYTES:
            raise ApiError(HTTPStatus.REQUEST_ENTITY_TOO_LARGE, "请求体过大")
        raw = self.rfile.read(length)
        try:
            data = json.loads(raw.decode("utf-8"))
        except Exception:
            raise ApiError(HTTPStatus.BAD_REQUEST, "请求体不是合法 JSON")
        if not isinstance(data, dict):
            raise ApiError(HTTPStatus.BAD_REQUEST, "请求体必须是 JSON 对象")
        return data

    def _auth_uid(self, required: bool = True) -> int | None:
        header = self.headers.get("Authorization", "")
        token = header[7:].strip() if header.startswith("Bearer ") else ""
        uid = self.signer.verify(token) if token else None
        if uid is None and required:
            raise ApiError(HTTPStatus.UNAUTHORIZED, "未登录或登录已过期")
        return uid

    def _path_parts(self):
        parsed = urlparse(self.path)
        return [p for p in parsed.path.split("/") if p], parse_qs(parsed.query)

    # -- 路由 ------------------------------------------------------------
    def do_OPTIONS(self):
        self._send(HTTPStatus.NO_CONTENT, {})

    def do_GET(self):
        self._dispatch("GET")

    def do_HEAD(self):
        self._dispatch("HEAD")

    def do_POST(self):
        self._dispatch("POST")

    def do_DELETE(self):
        self._dispatch("DELETE")

    def _send_binary(self, status: int, content_type: str, data: bytes,
                     extra_headers: dict[str, str] | None = None) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Access-Control-Allow-Origin", "*")
        if extra_headers:
            for k, v in extra_headers.items():
                self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def _serve_tile(self, layer: str, z_str: str, x_str: str, y_str: str) -> None:
        if y_str.endswith(".png"):
            y_str = y_str[:-4]
        if not (z_str.isdigit() and x_str.isdigit() and y_str.isdigit()):
            raise ApiError(HTTPStatus.BAD_REQUEST, "非法瓦片坐标")
        z, x, y = int(z_str), int(x_str), int(y_str)
        if not (1 <= z <= 19):
            raise ApiError(HTTPStatus.BAD_REQUEST, "瓦片缩放层级越界")
        limit = 1 << z
        if not (0 <= x < limit and 0 <= y < limit):
            raise ApiError(HTTPStatus.BAD_REQUEST, "瓦片坐标越界")
        if layer not in ("amap2d", "amapsat", "amaplbl", "amaproad"):
            raise ApiError(HTTPStatus.BAD_REQUEST, "不支持的地图图层")

        cache_path = ""
        if self.tile_cache_dir:
            os.makedirs(self.tile_cache_dir, exist_ok=True)
            cache_path = os.path.join(self.tile_cache_dir, f"{layer}_{z}_{x}_{y}.png")
            if os.path.exists(cache_path):
                with open(cache_path, "rb") as fh:
                    data = fh.read()
                if data:
                    self._send_binary(HTTPStatus.OK, "image/png", data, {
                        "Cache-Control": "public, max-age=86400",
                        "X-Tile-Cache": "HIT",
                    })
                    return

        idx = ((x + y) & 3) + 1
        if layer == "amap2d":
            upstream = (f"https://webrd0{idx}.is.autonavi.com/appmaptile?"
                        f"lang=zh_cn&size=1&scale=1&style=8&x={x}&y={y}&z={z}")
        elif layer == "amapsat":
            upstream = f"https://webst0{idx}.is.autonavi.com/appmaptile?style=6&x={x}&y={y}&z={z}"
        elif layer == "amaplbl":
            upstream = f"https://webst0{idx}.is.autonavi.com/appmaptile?style=8&x={x}&y={y}&z={z}"
        else:
            upstream = (f"https://webst0{idx}.is.autonavi.com/appmaptile?"
                        f"style=8&ltype=2&x={x}&y={y}&z={z}")

        req = Request(upstream, headers={
            "User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0"
        })
        try:
            with urlopen(req, timeout=8) as resp:
                data = resp.read()
                ctype = resp.headers.get("Content-Type", "image/png")
        except (HTTPError, URLError, TimeoutError, OSError) as exc:
            raise ApiError(HTTPStatus.BAD_GATEWAY, f"上游地图瓦片拉取失败：{exc}")

        if not data:
            raise ApiError(HTTPStatus.BAD_GATEWAY, "上游返回空瓦片")

        if cache_path:
            tmp_path = f"{cache_path}.{threading.get_ident()}.tmp"
            try:
                with open(tmp_path, "wb") as fh:
                    fh.write(data)
                os.replace(tmp_path, cache_path)
            except OSError:
                try:
                    if os.path.exists(tmp_path):
                        os.remove(tmp_path)
                except OSError:
                    pass

        self._send_binary(HTTPStatus.OK, ctype, data, {
            "Cache-Control": "public, max-age=86400",
            "X-Tile-Cache": "MISS",
        })

    def _safe_join(self, root_dir: str, rel_parts: list[str]) -> str | None:
        if not root_dir:
            return None
        root_real = os.path.realpath(root_dir)
        target = os.path.realpath(os.path.join(root_real, *rel_parts))
        if target == root_real or not target.startswith(root_real + os.sep):
            return None
        return target

    def _stream_file(self, path: str, content_type: str, head_only: bool = False,
                     attachment_name: str | None = None, cache_seconds: int = 300) -> None:
        size = os.path.getsize(path)
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(size))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Cache-Control", f"public, max-age={cache_seconds}")
        if attachment_name:
            self.send_header("Content-Disposition", f'attachment; filename="{attachment_name}"')
        self.end_headers()
        if head_only:
            return
        with open(path, "rb") as fh:
            while True:
                chunk = fh.read(65536)
                if not chunk:
                    break
                self.wfile.write(chunk)

    def _serve_web_or_download(self, parts: list[str], head_only: bool = False) -> None:
        # /downloads/<file> 或 /downloads/latest
        if parts and parts[0] == "downloads":
            if not self.downloads_dir or not os.path.isdir(self.downloads_dir):
                raise ApiError(HTTPStatus.NOT_FOUND, "下载目录不存在")
            if len(parts) == 2 and parts[1] == "latest":
                zips = sorted(f for f in os.listdir(self.downloads_dir) if f.endswith(".zip"))
                if not zips:
                    raise ApiError(HTTPStatus.NOT_FOUND, "暂无可下载的安装包")
                filename = zips[-1]
            elif len(parts) == 2:
                filename = parts[1]
            else:
                raise ApiError(HTTPStatus.NOT_FOUND, "未找到文件")
            target = self._safe_join(self.downloads_dir, [filename])
            if not target or not os.path.isfile(target):
                raise ApiError(HTTPStatus.NOT_FOUND, "安装包不存在")
            self._stream_file(target, "application/zip", head_only=head_only,
                              attachment_name=os.path.basename(target), cache_seconds=600)
            return

        # 官网静态资源：/ -> web/index.html
        rel = parts if parts else ["index.html"]
        target = self._safe_join(self.web_dir, rel)
        if not target or not os.path.isfile(target):
            raise ApiError(HTTPStatus.NOT_FOUND, "页面或资源不存在")
        ctype, _ = mimetypes.guess_type(target)
        if not ctype:
            ctype = "application/octet-stream"
        if ctype.startswith("text/") or ctype in ("application/javascript", "application/json"):
            ctype = f"{ctype}; charset=utf-8"
        cache_sec = 3600 if target.endswith((".png", ".jpg", ".svg", ".ico")) else 120
        self._stream_file(target, ctype, head_only=head_only, cache_seconds=cache_sec)

    def _dispatch(self, method: str):
        try:
            parts, query = self._path_parts()
            # 非 /api 路径：提供官网静态页面与安装包下载
            if (not parts or parts[0] != "api") and method in ("GET", "HEAD"):
                self._serve_web_or_download(parts, head_only=(method == "HEAD"))
                return
            if not parts or parts[0] != "api":
                raise ApiError(HTTPStatus.NOT_FOUND, "未知路径")
            route = parts[1:]
            # GET /api/tiles/<layer>/<z>/<x>/<y>.png  （二进制图片流，不走 JSON 封装）
            if method == "GET" and len(route) == 5 and route[0] == "tiles":
                self._serve_tile(route[1], route[2], route[3], route[4])
                return
            handler = self._route(method, route, query)
            self._send(HTTPStatus.OK, handler)
        except ApiError as err:
            self._send(err.status, {"error": err.message})
        except BrokenPipeError:
            pass
        except Exception as exc:  # 兜底，避免线程异常导致连接半开
            self.log_message("internal error: %r", exc)
            try:
                self._send(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": "服务端内部错误"})
            except Exception:
                pass

    def _route(self, method: str, route: list[str], query: dict) -> dict:
        store = self.store

        # GET /api/health
        if method == "GET" and route == ["health"]:
            return {"ok": True, "service": "travel_system", "version": "1.0",
                    "time": int(time.time()), "stats": store.stats()}

        # POST /api/register
        if method == "POST" and route == ["register"]:
            body = self._read_json()
            uid, err = store.create_user(str(body.get("name", "")).strip(),
                                         str(body.get("password", "")))
            if uid is None:
                raise ApiError(HTTPStatus.BAD_REQUEST, err)
            return {"uid": uid, "token": self.signer.issue(uid),
                    "user": store.user_payload(uid)}

        # POST /api/login
        if method == "POST" and route == ["login"]:
            body = self._read_json()
            uid = store.authenticate(str(body.get("name", "")).strip(),
                                     str(body.get("password", "")))
            if uid is None:
                raise ApiError(HTTPStatus.UNAUTHORIZED, "用户名或密码错误")
            return {"uid": uid, "token": self.signer.issue(uid),
                    "user": store.user_payload(uid)}

        # GET /api/users  （演示用账号列表：只返回 uid/name）
        if method == "GET" and route == ["users"]:
            return {"users": store.list_users()}

        # POST /api/users/import  （迁移旧客户端账号，保留原摘要）
        if method == "POST" and route == ["users", "import"]:
            body = self._read_json()
            imported = 0
            for item in body.get("users", []):
                store.import_legacy_user(
                    int(item["uid"]), str(item["name"]), str(item["salt"]),
                    str(item["passwordHash"]),
                    [str(t) for t in item.get("interests", [])],
                    [int(v) for v in item.get("favorites", [])],
                    [int(v) for v in item.get("history", [])],
                    str(item.get("role", "user")))
                imported += 1
            return {"imported": imported}

        # /api/users/<uid>...
        if len(route) >= 2 and route[0] == "users" and route[1].isdigit():
            uid = int(route[1])
            me = self._auth_uid()
            # 管理员接口：重置口令 / 调整角色 / 删除账号
            if method == "POST" and route[2:] == ["reset-password"]:
                if not store.is_admin(me):
                    raise ApiError(HTTPStatus.FORBIDDEN, "需要管理员权限")
                ok, err = store.reset_password(uid, str(self._read_json().get("newPassword", "")))
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                return {"ok": True}
            if method == "POST" and route[2:] == ["role"]:
                if not store.is_admin(me):
                    raise ApiError(HTTPStatus.FORBIDDEN, "需要管理员权限")
                role = str(self._read_json().get("role", ""))
                if uid == me and role != "admin":
                    raise ApiError(HTTPStatus.BAD_REQUEST, "不能把自己降级")
                ok, err = store.set_role(uid, role)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                return {"ok": True, "role": role}
            if method == "DELETE" and len(route) == 2:
                if not store.is_admin(me):
                    raise ApiError(HTTPStatus.FORBIDDEN, "需要管理员权限")
                if uid == me:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "不能删除当前登录的账号")
                ok, err = store.delete_user(uid)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                return {"ok": True}

            if me != uid:
                raise ApiError(HTTPStatus.FORBIDDEN, "只能访问自己的数据")
            if method == "GET" and len(route) == 2:
                payload = store.user_payload(uid)
                if payload is None:
                    raise ApiError(HTTPStatus.NOT_FOUND, "用户不存在")
                return {"user": payload}
            if method == "POST" and route[2:] == ["password"]:
                body = self._read_json()
                ok, err = store.change_password(uid, str(body.get("oldPassword", "")),
                                                str(body.get("newPassword", "")))
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                return {"ok": True}
            if method == "POST" and route[2:] == ["interests"]:
                tags = self._read_json().get("tags", [])
                return {"interests": store.set_interests(uid, [str(t) for t in tags])}
            if method == "POST" and route[2:] == ["favorites"]:
                body = self._read_json()
                store.set_favorite(uid, int(body.get("poiUid", -1)),
                                   bool(body.get("on", True)))
                return {"ok": True}
            if method == "POST" and route[2:] == ["history"]:
                store.record_visit(uid, int(self._read_json().get("poiUid", -1)))
                return {"ok": True}

        # GET /api/diaries
        if method == "GET" and route == ["diaries"]:
            # 带 token 时可按查看者算出「我投过什么票」；游客传 None，全部为 0
            viewer = self._auth_uid(required=False)
            return {"diaries": store.list_diaries(viewer)}

        # POST /api/diaries  （整条 upsert）
        if method == "POST" and route == ["diaries"]:
            self._auth_uid()
            did = store.upsert_diary(self._read_json())
            return {"id": did}

        # POST /api/diaries/import  （批量迁移）
        if method == "POST" and route == ["diaries", "import"]:
            body = self._read_json()
            ids = [store.upsert_diary(d) for d in body.get("diaries", [])]
            return {"imported": len(ids), "ids": ids}

        # /api/diaries/<id>...
        if route and route[0] == "diaries" and len(route) >= 2 and route[1].isdigit():
            did = int(route[1])
            rest = route[2:]
            if method == "DELETE" and not rest:
                self._auth_uid()
                if not store.delete_diary(did):
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在")
                return {"ok": True}
            if method == "POST" and rest == ["view"]:
                views = store.bump_views(did)
                if views is None:
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在")
                return {"views": views}
            if method == "POST" and rest == ["rate"]:
                self._auth_uid()
                score = float(self._read_json().get("score", 0))
                if not (1.0 <= score <= 5.0):
                    raise ApiError(HTTPStatus.BAD_REQUEST, "评分需在 1.0-5.0 之间")
                if not store.add_rating(did, score):
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在")
                return {"ok": True}
            if method == "POST" and rest == ["comments"]:
                self._auth_uid()
                body = self._read_json()
                if not store.add_comment(did, body):
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在或父评论不存在")
                return {"ok": True, "id": int(body.get("id", 0))}
            # POST /api/diaries/<id>/comments/<cid>/react  {"kind": "like"|"dislike"|"none"}
            if (method == "POST" and len(rest) == 3 and rest[0] == "comments"
                    and rest[1].isdigit() and rest[2] == "react"):
                uid = self._auth_uid()
                cid = int(rest[1])
                kind_text = str(self._read_json().get("kind", "")).strip().lower()
                kind_map = {"like": 1, "dislike": -1, "none": 0, "cancel": 0}
                if kind_text not in kind_map:
                    raise ApiError(HTTPStatus.BAD_REQUEST,
                                   "kind 需为 like / dislike / none")
                reaction = store.react_comment(did, cid, int(uid), kind_map[kind_text])
                if reaction is None:
                    raise ApiError(HTTPStatus.NOT_FOUND, "评论不存在")
                likes, dislikes = store.comment_reaction_counts(cid)
                return {"ok": True, "myReaction": reaction,
                        "likes": likes, "dislikes": dislikes}

        raise ApiError(HTTPStatus.NOT_FOUND, "未知接口：%s /%s" % (method, "/".join(route)))


# ---------------------------------------------------------------------------
# 启动
# ---------------------------------------------------------------------------
def load_or_create_secret(path: str) -> bytes:
    if os.path.exists(path):
        with open(path, "rb") as fh:
            return fh.read()
    secret = secrets.token_bytes(48)
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as fh:
        fh.write(secret)
    os.chmod(path, 0o600)
    return secret


def main() -> int:
    base_dir = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description="智游系统服务端")
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8710)
    parser.add_argument("--web-port", type=int, default=80,
                        help="额外监听的官网 HTTP 端口（默认 80，0 表示禁用）")
    parser.add_argument("--db", default=os.path.join(base_dir, "data", "travel.db"))
    parser.add_argument("--web-dir", default=os.path.join(base_dir, "web"))
    parser.add_argument("--downloads-dir", default=os.path.join(base_dir, "downloads"))
    args = parser.parse_args()

    secret = load_or_create_secret(os.path.join(os.path.dirname(os.path.abspath(args.db)),
                                                "secret.key"))
    Handler.store = Store(args.db)
    Handler.signer = TokenSigner(secret)
    Handler.tile_cache_dir = os.path.join(os.path.dirname(os.path.abspath(args.db)), "tiles")
    Handler.web_dir = args.web_dir
    Handler.downloads_dir = args.downloads_dir

    extra_httpd = None
    if args.web_port and args.web_port != args.port:
        try:
            extra_httpd = ThreadingHTTPServer((args.host, args.web_port), Handler)
            extra_httpd.daemon_threads = True
            t = threading.Thread(target=extra_httpd.serve_forever, daemon=True)
            t.start()
            print("travel_system Web listening on %s:%d" % (args.host, args.web_port), flush=True)
        except OSError as exc:
            print("warning: could not bind web-port %d: %s" % (args.web_port, exc), flush=True)

    httpd = ThreadingHTTPServer((args.host, args.port), Handler)
    httpd.daemon_threads = True
    print("travel_system API listening on %s:%d  db=%s" % (args.host, args.port, args.db),
          flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("\nbye", flush=True)
    finally:
        httpd.server_close()
        if extra_httpd is not None:
            extra_httpd.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
