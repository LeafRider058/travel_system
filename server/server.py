#!/usr/bin/env python3
"""智游系统 · 服务端 API & 管理员后台服务

单文件实现，只依赖 Python 3.8+ 标准库（http.server / sqlite3 / hmac / hashlib），
无需 pip 安装任何东西。设计目标：

  * 存储账号、兴趣画像、收藏、足迹、日记、评论、违禁词库与管理员审计日志；
  * 459 条景点目录、路网拓扑、地图瓦片属于只读静态数据，随客户端分发，不在此库；
  * 密码永不明文落库：新注册与管理员初始化均用 PBKDF2-HMAC-SHA256（12 万轮）；
    旧版客户端迁移过来的账号保留原 FNV-1a 摘要格式，服务端按同算法校验；
  * 认证用 HMAC-SHA256 签名的无状态 Bearer Token，结合实时封禁状态校验；
  * 内置完整管理员后台（Web `/admin` + `/api/admin/*`）：管理员专属登录、用户数据全量查阅、
    封禁/禁言/解封、角色与口令治理、评论封禁屏蔽/恢复/彻底删除、违禁词拦截与自动打码、
    存量评论一键扫描与操作审计日志。

用法：
    python3 server.py --host 0.0.0.0 --port 8710 --db /opt/travel_system/data/travel.db
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import hmac
import ipaddress
import json
import mimetypes
import os
import re
import secrets
import socket
import sqlite3
import sys
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.error import HTTPError, URLError
from urllib.parse import parse_qs, quote, urlparse
from urllib.request import Request, urlopen

_IP_GEO_CACHE: dict[str, str] = {}
_IP_GEO_LOCK = threading.Lock()
_SPOT_IMG_MISS_CACHE: dict[str, float] = {}
_SPOT_IMG_LOCK = threading.Lock()


def _detect_image_type(data: bytes) -> tuple[str, str] | None:
    if not data or len(data) < 4096 or len(data) > 4 * 1024 * 1024:
        return None
    if data.startswith(b"\xff\xd8\xff"):
        return ("image/jpeg", ".jpg")
    if data.startswith(b"\x89PNG\r\n\x1a\n"):
        return ("image/png", ".png")
    return None


def _download_valid_image(url: str, timeout: float = 4.5, referer: str = "") -> tuple[bytes, str, str] | None:
    headers = {
        "User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/126.0 Safari/537.36",
        "Accept": "image/jpeg,image/png,image/*,*/*;q=0.8",
    }
    if referer:
        headers["Referer"] = referer
    try:
        req = Request(url, headers=headers)
        with urlopen(req, timeout=timeout) as resp:
            data = resp.read(4 * 1024 * 1024 + 1)
            detected = _detect_image_type(data)
            if detected:
                return data, detected[0], detected[1]
    except Exception:
        pass
    return None


def _is_scenic_baike_desc(desc: str) -> bool:
    d = (desc or "").strip()
    if not d:
        return True
    non_scenic = ("歌曲", "专辑", "电影", "电视剧", "小说", "漫画", "游戏", "演员", "歌手", "主持人", "作家", "球员", "品牌", "公司")
    scenic = ("景", "旅游", "山", "湖", "河", "海", "岛", "园", "寺", "庙", "宫", "殿", "塔", "城", "馆",
              "窟", "桥", "村", "镇", "街", "路", "广场", "遗址", "保护单位", "文化遗产", "瀑布", "峡谷",
              "湿地", "森林", "草原", "沙漠", "温泉", "洞", "峰", "岭", "省", "市", "区", "县", "大学", "学院")
    if any(w in d for w in scenic):
        return True
    if any(w in d for w in non_scenic):
        return False
    return True


def fetch_spot_image_from_web(name: str, region: str = "") -> tuple[bytes, str, str] | None:
    """按景点名从公开百科/图库拉取高相关度实景图（过滤非景点词条与过小图标，返回标准 JPEG/PNG）。"""
    clean_name = (name or "").strip()
    clean_region = (region or "").strip()
    if not clean_name:
        return None
    hdr = {
        "User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/126.0 Safari/537.36",
    }

    # 拆解括号消歧（如 "白云山 (洛阳)" / "欢乐谷（成都）"）
    m = re.match(r"^(.+?)\s*[（(]([^）)]+)[）)]$", clean_name)
    base_name = m.group(1).strip() if m else clean_name
    paren_loc = m.group(2).strip() if m else ""
    city_hint = paren_loc or (clean_region.split()[-1] if clean_region else "")

    baike_candidates: list[str] = []
    if paren_loc:
        baike_candidates.append(f"{paren_loc}{base_name}")
    baike_candidates.append(clean_name)
    if base_name != clean_name:
        baike_candidates.append(base_name)
    if city_hint and city_hint not in base_name:
        baike_candidates.append(f"{city_hint}{base_name}")

    # 1) 百度百科开放摘要接口（精准匹配官方景点词条主图，校验词条描述与地区相关度）
    seen_q: set[str] = set()
    for q in baike_candidates:
        if not q or q in seen_q:
            continue
        seen_q.add(q)
        try:
            baike_url = (
                "https://baike.baidu.com/api/openapi/BaikeLemmaCardApi"
                f"?scope=103&format=json&appid=379020&bk_key={quote(q)}"
            )
            with urlopen(Request(baike_url, headers=hdr), timeout=3.5) as resp:
                info = json.loads(resp.read(65536).decode("utf-8", errors="ignore"))
            desc = str(info.get("desc") or "")
            if not _is_scenic_baike_desc(desc):
                continue
            pic = str(info.get("image") or info.get("pic") or "").strip()
            if pic.startswith("http"):
                base_pic = pic.split("?")[0]
                if "bcebos.com" in base_pic:
                    got = _download_valid_image(
                        base_pic + "?x-bce-process=image/resize,w_640/format,f_jpg",
                        timeout=4.0,
                        referer="https://baike.baidu.com/",
                    )
                    if got:
                        return got
                got = _download_valid_image(pic, timeout=4.0, referer="https://baike.baidu.com/")
                if got:
                    return got
        except Exception:
            pass

    # 2) 备选：Bing 中国图库检索（带地区与「景区 风景」限定词，优选横向高清图；英文名自动用英文检索词）
    is_ascii = all(ord(ch) < 128 for ch in base_name)
    bing_queries = []
    if is_ascii:
        bing_queries.append((f"{base_name} China attraction", "&qft=+filterui:aspect-wide"))
        bing_queries.append((base_name, ""))
    else:
        query_parts = [p for p in (city_hint if city_hint not in base_name else "", base_name, "景区 风景") if p]
        bing_queries.append((" ".join(query_parts), "&qft=+filterui:aspect-wide"))
        bing_queries.append((f"{base_name} 旅游", ""))

    for query_text, extra_qft in bing_queries:
        try:
            bing_url = (
                f"https://cn.bing.com/images/search?q={quote(query_text)}"
                f"&first=1&count=8{extra_qft}"
            )
            with urlopen(Request(bing_url, headers=hdr), timeout=4.0) as resp:
                html = resp.read(262144).decode("utf-8", errors="ignore")
            thumbs = re.findall(r'https://tse\d+-(?:mm\.)?cn\.bing\.net/th/id/OIP[^"&\\]+', html)
            if not thumbs:
                thumbs = re.findall(r'https://tse\d+\.mm\.bing\.net/th\?id=[^"&\\]+', html)
            for raw_u in thumbs[:5]:
                cand = raw_u.replace("&amp;", "&")
                if "w=" in cand:
                    cand = re.sub(r'w=\d+', 'w=560', cand)
                else:
                    cand += ("&" if "?" in cand else "?") + "w=560"
                got = _download_valid_image(cand, timeout=4.0, referer="https://cn.bing.com/")
                if got:
                    return got
        except Exception:
            pass

    return None


def _normalize_region_name(raw: str) -> str:
    s = (raw or "").strip()
    if not s:
        return ""
    for suffix in ("维吾尔自治区", "壮族自治区", "回族自治区", "自治区", "特别行政区", "省", "市"):
        if len(s) > len(suffix) and s.endswith(suffix):
            s = s[:-len(suffix)]
            break
    return s.strip()


def resolve_ip_location(ip_raw: str) -> str:
    ip = (ip_raw or "").strip()
    if ip.startswith("::ffff:"):
        ip = ip[7:]
    if not ip:
        return "未知"
    try:
        addr = ipaddress.ip_address(ip)
        if addr.is_loopback:
            return "本地"
        if addr.is_private or addr.is_link_local or addr.is_reserved:
            return "局域网"
    except ValueError:
        return "未知"

    with _IP_GEO_LOCK:
        cached = _IP_GEO_CACHE.get(ip)
    if cached is not None:
        return cached

    loc = ""
    # 1) 国内高可用 IP 归属地接口（太平洋电脑网 HTTPS，中文省市，延迟低）
    try:
        req = Request(
            f"https://whois.pconline.com.cn/ipJson.jsp?ip={ip}&json=true",
            headers={"User-Agent": "Mozilla/5.0"},
        )
        with urlopen(req, timeout=2.5) as resp:
            raw_bytes = resp.read(8192)
            text = raw_bytes.decode("gbk", errors="ignore").strip()
            data = json.loads(text)
            pro = _normalize_region_name(str(data.get("pro") or ""))
            city = _normalize_region_name(str(data.get("city") or ""))
            addr_text = str(data.get("addr") or "").strip()
            if pro:
                loc = pro
            elif city:
                loc = city
            elif addr_text and "保留" not in addr_text and "局域网" not in addr_text:
                loc = addr_text.split()[0][:12]
    except Exception:
        pass

    # 2) 备选：api.vore.top（支持国内省市与海外国家）
    if not loc:
        try:
            req = Request(
                f"https://api.vore.top/api/IPdata?ip={ip}",
                headers={"User-Agent": "Mozilla/5.0"},
            )
            with urlopen(req, timeout=2.5) as resp:
                data = json.loads(resp.read(4096).decode("utf-8", errors="ignore"))
                ipdata = data.get("ipdata") or {}
                info1 = _normalize_region_name(str(ipdata.get("info1") or ""))
                info2 = _normalize_region_name(str(ipdata.get("info2") or ""))
                if info1:
                    loc = info1
                elif info2:
                    loc = info2
        except Exception:
            pass

    result = loc or "未知"
    with _IP_GEO_LOCK:
        if len(_IP_GEO_CACHE) > 4096:
            _IP_GEO_CACHE.clear()
        _IP_GEO_CACHE[ip] = result
    return result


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

DEFAULT_ADMIN_USER = os.environ.get("TS_ADMIN_USER", "admin")
DEFAULT_ADMIN_PASSWORD = os.environ.get("TS_ADMIN_PASSWORD", "admin123456")

DEFAULT_BANNED_WORDS: list[tuple[str, str, str]] = [
    ("刷单", "block", "广告引流"),
    ("代开发票", "block", "违法违规"),
    ("赌博", "block", "违法违规"),
    ("色情", "block", "违法违规"),
    ("诈骗", "block", "违法违规"),
    ("加微信领红包", "block", "广告引流"),
    ("傻逼", "mask", "辱骂攻击"),
    ("蠢货", "mask", "辱骂攻击"),
]

HIDDEN_COMMENT_PLACEHOLDER = "[该评论因违规已被管理员屏蔽]"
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


def _normalize_compact(text: str) -> str:
    """去除空白与零宽字符并转小写，用于识别插空格绕过的违禁词。"""
    return re.sub(r"[\s\u200b\u200c\u200d\ufeff]+", "", text).lower()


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
def _detect_lan_ips() -> list[str]:
    """探测本机可用于局域网多机互通的 IPv4 地址列表（优先真实局域网段，排在 TUN 虚拟网卡之前）。"""
    found: list[str] = []
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ip = info[4][0]
            if ip and not ip.startswith(("127.", "169.254.", "198.18.", "198.19.")) and ip not in found:
                found.append(ip)
    except OSError:
        pass
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("8.8.8.8", 80))
            primary = s.getsockname()[0]
            if primary and not primary.startswith(("127.", "169.254.", "198.18.", "198.19.")) and primary not in found:
                found.insert(0, primary)
    except OSError:
        pass
    # 优先 192.168.x.x / 10.x.x.x / 172.16-31.x.x 常见局域网地址
    found.sort(key=lambda ip: (0 if ip.startswith(("192.168.", "10.")) else 1, ip))
    return found


class Store:
    def __init__(self, db_path: str,
                 admin_user: str = DEFAULT_ADMIN_USER,
                 admin_password: str = DEFAULT_ADMIN_PASSWORD):
        os.makedirs(os.path.dirname(os.path.abspath(db_path)), exist_ok=True)
        self._lock = threading.RLock()
        self._revs: dict[str, int] = {
            "users": 1,
            "diaries": 1,
            "comments": 1,
            "bannedWords": 1,
            "messages": 1,
        }
        self._conn = sqlite3.connect(db_path, check_same_thread=False)
        self._conn.row_factory = sqlite3.Row
        with self._lock:
            self._conn.execute("PRAGMA journal_mode=WAL")
            self._conn.execute("PRAGMA foreign_keys=ON")
            with open(SCHEMA_PATH, "r", encoding="utf-8") as fh:
                self._conn.executescript(fh.read())
            self._migrate()
            self._seed_defaults(admin_user, admin_password)
            self._conn.commit()

    def _migrate(self) -> None:
        """把旧库平滑升级到当前结构（只在缺列时执行，已有数据不动）。"""
        cols = {row["name"] for row in self._conn.execute("PRAGMA table_info(users)")}
        if "role" not in cols:
            self._conn.execute(
                "ALTER TABLE users ADD COLUMN role TEXT NOT NULL DEFAULT 'user'")
            self._conn.execute(
                "UPDATE users SET role = 'admin' WHERE uid = (SELECT MIN(uid) FROM users)")
        if "status" not in cols:
            self._conn.execute(
                "ALTER TABLE users ADD COLUMN status TEXT NOT NULL DEFAULT 'active'")
        if "ban_reason" not in cols:
            self._conn.execute(
                "ALTER TABLE users ADD COLUMN ban_reason TEXT NOT NULL DEFAULT ''")
        if "ban_until" not in cols:
            self._conn.execute(
                "ALTER TABLE users ADD COLUMN ban_until INTEGER NOT NULL DEFAULT 0")
        if "last_login_at" not in cols:
            self._conn.execute(
                "ALTER TABLE users ADD COLUMN last_login_at INTEGER NOT NULL DEFAULT 0")
        self._conn.execute("CREATE INDEX IF NOT EXISTS idx_users_status ON users(status)")

        dcols = {row["name"] for row in self._conn.execute("PRAGMA table_info(diaries)")}
        if dcols and "ip_location" not in dcols:
            self._conn.execute(
                "ALTER TABLE diaries ADD COLUMN ip_location TEXT NOT NULL DEFAULT ''")

        ccols = {row["name"] for row in self._conn.execute("PRAGMA table_info(diary_comments)")}
        if ccols:
            if "parent_id" not in ccols:
                self._conn.execute(
                    "ALTER TABLE diary_comments ADD COLUMN parent_id INTEGER NOT NULL DEFAULT 0")
            if "author_uid" not in ccols:
                self._conn.execute(
                    "ALTER TABLE diary_comments ADD COLUMN author_uid INTEGER NOT NULL DEFAULT 0")
            if "status" not in ccols:
                self._conn.execute(
                    "ALTER TABLE diary_comments ADD COLUMN status TEXT NOT NULL DEFAULT 'normal'")
            if "moderation_reason" not in ccols:
                self._conn.execute(
                    "ALTER TABLE diary_comments ADD COLUMN moderation_reason TEXT NOT NULL DEFAULT ''")
            if "moderated_by" not in ccols:
                self._conn.execute(
                    "ALTER TABLE diary_comments ADD COLUMN moderated_by TEXT NOT NULL DEFAULT ''")
            if "moderated_at" not in ccols:
                self._conn.execute(
                    "ALTER TABLE diary_comments ADD COLUMN moderated_at INTEGER NOT NULL DEFAULT 0")
            if "ip_location" not in ccols:
                self._conn.execute(
                    "ALTER TABLE diary_comments ADD COLUMN ip_location TEXT NOT NULL DEFAULT ''")
            self._conn.execute(
                "CREATE INDEX IF NOT EXISTS idx_comments_parent ON diary_comments(parent_id)")
            self._conn.execute(
                "CREATE INDEX IF NOT EXISTS idx_comments_status ON diary_comments(status)")

    def _seed_defaults(self, admin_user: str, admin_password: str) -> None:
        """初始化专属管理员账号与默认违禁词库（幂等，不覆盖管理员手动修改）。"""
        now = int(time.time())
        admin_name = (admin_user or "admin").strip()
        if admin_name and admin_password:
            row = self._conn.execute(
                "SELECT uid, role, status FROM users WHERE name = ?", (admin_name,)).fetchone()
            if row is None:
                salt, record = make_password_record(admin_password)
                self._conn.execute(
                    "INSERT INTO users(name, password_hash, salt, role, status,"
                    " created_at, updated_at) VALUES(?,?,?,'admin','active',?,?)",
                    (admin_name, record, salt, now, now))
            elif row["role"] != "admin" or row["status"] != "active":
                # 确保专属管理员账号永远拥有管理权限且不会被误封锁死
                self._conn.execute(
                    "UPDATE users SET role='admin', status='active', ban_reason='',"
                    " ban_until=0, updated_at=? WHERE uid=?", (now, int(row["uid"])))

        seeded = self._conn.execute(
            "SELECT value FROM meta WHERE key='banned_words_seeded'").fetchone()
        if seeded is None:
            for word, mode, category in DEFAULT_BANNED_WORDS:
                self._conn.execute(
                    "INSERT OR IGNORE INTO banned_words(word, mode, category, created_by, created_at)"
                    " VALUES(?,?,?,'system',?)", (word, mode, category, now))
            self._conn.execute(
                "INSERT OR REPLACE INTO meta(key, value) VALUES('banned_words_seeded', '1')")

        # 首次初始化若库里只有管理员账号，顺手把仓库自带的 12 个演示账号（密码均为 demo1234）
        # 作为普通用户导入，避免演示账号在服务端无法登录，同时保留专属 admin 管理员的唯一性。
        demo_seeded = self._conn.execute(
            "SELECT value FROM meta WHERE key='demo_users_seeded'").fetchone()
        if demo_seeded is None:
            csv_path = os.path.join(
                os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                "data", "users", "users.csv")
            if os.path.isfile(csv_path):
                try:
                    with open(csv_path, "r", encoding="utf-8") as fh:
                        for raw_line in fh:
                            line = raw_line.strip()
                            if not line or line.startswith("#"):
                                continue
                            parts = line.split(",")
                            if len(parts) < 7:
                                continue
                            uname = parts[1].strip()
                            p_hash = parts[2].strip()
                            salt = parts[3].strip()
                            if not uname or uname == admin_name:
                                continue
                            if self._conn.execute(
                                    "SELECT 1 FROM users WHERE name = ?", (uname,)).fetchone():
                                continue
                            stored = p_hash if "$" in p_hash else f"fnv1a1024${p_hash}"
                            cur = self._conn.execute(
                                "INSERT INTO users(name, password_hash, salt, role, status,"
                                " created_at, updated_at) VALUES(?,?,?,'user','active',?,?)",
                                (uname, stored, salt, now, now))
                            new_uid = int(cur.lastrowid)
                            for tag in (t.strip() for t in parts[4].split("|") if t.strip()):
                                self._conn.execute(
                                    "INSERT OR IGNORE INTO user_interests(uid, tag) VALUES(?,?)",
                                    (new_uid, tag))
                            for fav in (x.strip() for x in parts[5].split("|") if x.strip().isdigit()):
                                self._conn.execute(
                                    "INSERT OR IGNORE INTO user_favorites(uid, poi_uid, created_at)"
                                    " VALUES(?,?,?)", (new_uid, int(fav), now))
                            for idx, hist in enumerate(
                                    x.strip() for x in parts[6].split("|") if x.strip().isdigit()):
                                self._conn.execute(
                                    "INSERT OR IGNORE INTO user_history(uid, poi_uid, visited_at)"
                                    " VALUES(?,?,?)", (new_uid, int(hist), now - idx))
                except OSError:
                    pass
            self._conn.execute(
                "INSERT OR REPLACE INTO meta(key, value) VALUES('demo_users_seeded', '1')")

    # -- 基础 ------------------------------------------------------------
    def _q(self, sql: str, args: tuple = ()) -> list[sqlite3.Row]:
        with self._lock:
            return self._conn.execute(sql, args).fetchall()

    def _x(self, sql: str, args: tuple = ()) -> sqlite3.Cursor:
        with self._lock:
            cur = self._conn.execute(sql, args)
            self._conn.commit()
            return cur

    def bump_rev(self, *keys: str) -> None:
        with self._lock:
            for k in keys:
                self._revs[k] = self._revs.get(k, 1) + 1

    def sync_versions(self) -> dict:
        with self._lock:
            return {
                "usersRev": self._revs["users"],
                "diariesRev": self._revs["diaries"],
                "commentsRev": self._revs["comments"],
                "bannedWordsRev": self._revs["bannedWords"],
                "messagesRev": self._revs["messages"],
                "serverTime": int(time.time()),
            }

    # -- 审计日志 ---------------------------------------------------------
    def log_admin_action(self, admin_uid: int, action: str, target_type: str = "",
                         target_id: str | int = "", detail: str = "") -> None:
        rows = self._q("SELECT name FROM users WHERE uid = ?", (admin_uid,))
        admin_name = rows[0]["name"] if rows else f"uid:{admin_uid}"
        self._x(
            "INSERT INTO admin_audit_logs(admin_uid, admin_name, action, target_type,"
            " target_id, detail, created_at) VALUES(?,?,?,?,?,?,?)",
            (int(admin_uid), admin_name, action, target_type, str(target_id),
             detail, int(time.time())))

    def list_audit_logs(self, limit: int = 100, action: str = "") -> list[dict]:
        limit = max(1, min(500, int(limit)))
        if action:
            rows = self._q(
                "SELECT * FROM admin_audit_logs WHERE action = ? ORDER BY id DESC LIMIT ?",
                (action, limit))
        else:
            rows = self._q(
                "SELECT * FROM admin_audit_logs ORDER BY id DESC LIMIT ?", (limit,))
        return [{
            "id": int(r["id"]),
            "adminUid": int(r["admin_uid"]),
            "adminName": r["admin_name"],
            "action": r["action"],
            "targetType": r["target_type"],
            "targetId": r["target_id"],
            "detail": r["detail"],
            "createdAt": int(r["created_at"]),
        } for r in rows]

    # -- 账号与封禁状态 ----------------------------------------------------
    def resolve_user_status(self, uid: int) -> tuple[str, str, int]:
        """返回 (status, ban_reason, ban_until)；若临时封禁/禁言已到期则自动解封。"""
        rows = self._q(
            "SELECT status, ban_reason, ban_until FROM users WHERE uid = ?", (uid,))
        if not rows:
            return "not_found", "", 0
        row = rows[0]
        status = row["status"] or "active"
        reason = row["ban_reason"] or ""
        until = int(row["ban_until"] or 0)
        now = int(time.time())
        if status != "active" and until > 0 and until <= now:
            self._x(
                "UPDATE users SET status='active', ban_reason='', ban_until=0,"
                " updated_at=? WHERE uid=?", (now, uid))
            return "active", "", 0
        return status, reason, until

    def format_ban_notice(self, status: str, reason: str, until: int) -> str:
        prefix = "账号已被封禁，无法登录或操作" if status == "banned" else "账号当前处于禁言状态，无法发表评论或游记"
        parts = [prefix]
        if reason:
            parts.append(f"原因：{reason}")
        if until > 0:
            parts.append(f"截止：{time.strftime('%Y-%m-%d %H:%M', time.localtime(until))}")
        else:
            parts.append("期限：永久")
        return "（" + "；".join(parts[1:]) + "）" if len(parts) > 1 else prefix

    def create_user(self, name: str, password: str) -> tuple[int | None, str]:
        if not NAME_PATTERN.match(name):
            return None, "用户名不合法（1-32 字符，不能含空格、逗号、竖线、引号）"
        if len(password) < MIN_PASSWORD_LEN:
            return None, f"密码至少 {MIN_PASSWORD_LEN} 位"
        if self._q("SELECT 1 FROM users WHERE name = ?", (name,)):
            return None, "用户名已被占用"
        salt, record = make_password_record(password)
        now = int(time.time())
        role = "admin" if not self._q("SELECT 1 FROM users LIMIT 1") else "user"
        cur = self._x(
            "INSERT INTO users(name, password_hash, salt, role, status, last_login_at,"
            " created_at, updated_at) VALUES(?,?,?,?,'active',?,?,?)",
            (name, record, salt, role, now, now, now))
        self.bump_rev("users")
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

    def authenticate(self, name: str, password: str) -> tuple[int | None, str]:
        """校验用户名与口令；若被封禁则返回 (None, 封禁提示)。"""
        rows = self._q(
            "SELECT uid, salt, password_hash FROM users WHERE name = ?", (name,))
        if not rows:
            return None, "用户名或密码错误"
        row = rows[0]
        if not verify_password(password, row["salt"], row["password_hash"]):
            return None, "用户名或密码错误"
        uid = int(row["uid"])
        status, reason, until = self.resolve_user_status(uid)
        if status == "banned":
            return None, "账号已被封禁" + self.format_ban_notice(status, reason, until)
        self._x("UPDATE users SET last_login_at = ? WHERE uid = ?", (int(time.time()), uid))
        return uid, ""

    def user_exists(self, uid: int) -> bool:
        return bool(self._q("SELECT 1 FROM users WHERE uid = ?", (uid,)))

    def is_admin(self, uid: int) -> bool:
        rows = self._q("SELECT role FROM users WHERE uid = ?", (uid,))
        return bool(rows and rows[0]["role"] == "admin")

    def user_name(self, uid: int) -> str:
        rows = self._q("SELECT name FROM users WHERE uid = ?", (uid,))
        return str(rows[0]["name"]) if rows else ""

    def set_user_ban(self, uid: int, status: str, reason: str = "",
                     duration_hours: float = 0.0) -> tuple[bool, str]:
        if status not in ("active", "muted", "banned"):
            return False, "状态必须为 active / muted / banned"
        rows = self._q("SELECT role, name FROM users WHERE uid = ?", (uid,))
        if not rows:
            return False, "用户不存在"
        if rows[0]["role"] == "admin" and status == "banned":
            admins = int(self._q(
                "SELECT COUNT(*) AS c FROM users WHERE role = 'admin' AND status != 'banned'")[0]["c"])
            if admins <= 1:
                return False, "不能封禁最后一名可用管理员"
        now = int(time.time())
        if status == "active":
            ban_until = 0
            clean_reason = ""
        else:
            clean_reason = reason.strip()[:200]
            ban_until = int(now + float(duration_hours) * 3600) if duration_hours and float(duration_hours) > 0 else 0
        self._x(
            "UPDATE users SET status = ?, ban_reason = ?, ban_until = ?, updated_at = ? WHERE uid = ?",
            (status, clean_reason, ban_until, now, uid))
        self.bump_rev("users", "comments")
        return True, ""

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
        self.bump_rev("users")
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
        self.bump_rev("users", "comments", "messages")
        return True, ""

    def user_payload(self, uid: int) -> dict | None:
        status, ban_reason, ban_until = self.resolve_user_status(uid)
        rows = self._q(
            "SELECT uid, name, role, created_at, updated_at, last_login_at"
            " FROM users WHERE uid = ?", (uid,))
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
        return {
            "uid": int(row["uid"]),
            "name": row["name"],
            "role": row["role"] or "user",
            "status": status,
            "banReason": ban_reason,
            "banUntil": ban_until,
            "createdAt": int(row["created_at"]),
            "updatedAt": int(row["updated_at"]),
            "lastLoginAt": int(row["last_login_at"] or 0),
            "interests": interests,
            "favorites": favorites,
            "history": history,
        }

    def list_users(self) -> list[dict]:
        """公开用户列表摘要（不泄露收藏/足迹明细）。"""
        out = []
        for row in self._q("SELECT uid, name, role FROM users ORDER BY uid"):
            uid = int(row["uid"])
            status, ban_reason, ban_until = self.resolve_user_status(uid)
            tags = [r["tag"] for r in
                    self._q("SELECT tag FROM user_interests WHERE uid = ? ORDER BY tag", (uid,))]
            favs = self._q("SELECT COUNT(*) AS n FROM user_favorites WHERE uid = ?", (uid,))
            hist = self._q("SELECT COUNT(*) AS n FROM user_history WHERE uid = ?", (uid,))
            out.append({
                "uid": uid,
                "name": row["name"],
                "role": row["role"] or "user",
                "status": status,
                "banReason": ban_reason,
                "banUntil": ban_until,
                "interests": tags,
                "favoriteCount": int(favs[0]["n"]) if favs else 0,
                "historyCount": int(hist[0]["n"]) if hist else 0,
            })
        return out

    def admin_list_users(self, q: str = "", status_filter: str = "all",
                         role_filter: str = "all") -> list[dict]:
        """管理员视图：包含状态、封禁原因、最近登录、游记与评论数。"""
        q_low = q.strip().lower()
        out = []
        for row in self._q(
            "SELECT uid, name, role, created_at, updated_at, last_login_at"
            " FROM users ORDER BY uid"
        ):
            uid = int(row["uid"])
            name = str(row["name"])
            role = row["role"] or "user"
            status, ban_reason, ban_until = self.resolve_user_status(uid)
            if status_filter not in ("", "all") and status != status_filter:
                continue
            if role_filter not in ("", "all") and role != role_filter:
                continue
            tags = [r["tag"] for r in
                    self._q("SELECT tag FROM user_interests WHERE uid = ? ORDER BY tag", (uid,))]
            if q_low:
                hay = f"{uid} {name} {' '.join(tags)} {ban_reason}".lower()
                if q_low not in hay:
                    continue
            fav_c = int(self._q("SELECT COUNT(*) c FROM user_favorites WHERE uid = ?", (uid,))[0]["c"])
            hist_c = int(self._q("SELECT COUNT(*) c FROM user_history WHERE uid = ?", (uid,))[0]["c"])
            diary_c = int(self._q(
                "SELECT COUNT(*) c FROM diaries WHERE author_name = ? OR author_id = ?",
                (name, str(uid)))[0]["c"])
            comm_c = int(self._q(
                "SELECT COUNT(*) c FROM diary_comments WHERE author_uid = ? OR author = ?",
                (uid, name))[0]["c"])
            out.append({
                "uid": uid,
                "name": name,
                "role": role,
                "status": status,
                "banReason": ban_reason,
                "banUntil": ban_until,
                "createdAt": int(row["created_at"]),
                "updatedAt": int(row["updated_at"]),
                "lastLoginAt": int(row["last_login_at"] or 0),
                "interests": tags,
                "favoriteCount": fav_c,
                "historyCount": hist_c,
                "diaryCount": diary_c,
                "commentCount": comm_c,
            })
        return out

    def admin_user_detail(self, uid: int) -> dict | None:
        """管理员深度查阅某用户的全部业务数据（画像、收藏明细、足迹时间线、游记、评论）。"""
        base = self.user_payload(uid)
        if base is None:
            return None
        name = base["name"]
        fav_rows = self._q(
            "SELECT poi_uid, created_at FROM user_favorites WHERE uid = ? ORDER BY created_at DESC",
            (uid,))
        hist_rows = self._q(
            "SELECT poi_uid, visited_at FROM user_history WHERE uid = ? ORDER BY visited_at DESC LIMIT ?",
            (uid, HISTORY_LIMIT))
        diary_rows = self._q(
            "SELECT id, title, destination, views, rating_sum, rating_count, created_at"
            " FROM diaries WHERE author_name = ? OR author_id = ? ORDER BY id DESC",
            (name, str(uid)))
        comm_rows = self._q(
            "SELECT c.id, c.diary_id, d.title AS diary_title, c.content, c.rating,"
            " c.date, c.created_at, c.status, c.moderation_reason, c.parent_id"
            " FROM diary_comments c LEFT JOIN diaries d ON d.id = c.diary_id"
            " WHERE c.author_uid = ? OR c.author = ? ORDER BY c.id DESC",
            (uid, name))
        base["favoriteRecords"] = [
            {"poiUid": int(r["poi_uid"]), "createdAt": int(r["created_at"])} for r in fav_rows
        ]
        base["historyRecords"] = [
            {"poiUid": int(r["poi_uid"]), "visitedAt": int(r["visited_at"])} for r in hist_rows
        ]
        base["diaries"] = [{
            "id": int(r["id"]),
            "title": r["title"],
            "destination": r["destination"],
            "views": int(r["views"]),
            "avgRating": round(float(r["rating_sum"]) / int(r["rating_count"]), 2)
                         if int(r["rating_count"]) > 0 else 0.0,
            "createdAt": int(r["created_at"]),
        } for r in diary_rows]
        base["comments"] = [{
            "id": int(r["id"]),
            "diaryId": int(r["diary_id"]),
            "diaryTitle": r["diary_title"] or f"游记#{r['diary_id']}",
            "content": r["content"],
            "rating": float(r["rating"]),
            "date": r["date"],
            "createdAt": int(r["created_at"]),
            "status": r["status"] or "normal",
            "moderationReason": r["moderation_reason"] or "",
            "parentId": int(r["parent_id"] or 0),
        } for r in comm_rows]
        return base

    def set_interests(self, uid: int, tags: list[str]) -> list[str]:
        cleaned: list[str] = []
        for tag in tags:
            tag = tag.strip()
            if tag and tag not in cleaned and len(cleaned) < MAX_INTERESTS:
                cleaned.append(tag)
        self._x("DELETE FROM user_interests WHERE uid = ?", (uid,))
        for tag in cleaned:
            self._x("INSERT OR IGNORE INTO user_interests(uid, tag) VALUES(?,?)", (uid, tag))
        self.bump_rev("users")
        return cleaned

    def set_favorite(self, uid: int, poi_uid: int, on: bool) -> None:
        if on:
            self._x("INSERT OR IGNORE INTO user_favorites(uid, poi_uid, created_at)"
                    " VALUES(?,?,?)", (uid, poi_uid, int(time.time())))
        else:
            self._x("DELETE FROM user_favorites WHERE uid = ? AND poi_uid = ?", (uid, poi_uid))
        self.bump_rev("users")

    def record_visit(self, uid: int, poi_uid: int) -> None:
        self._x("INSERT INTO user_history(uid, poi_uid, visited_at) VALUES(?,?,?)"
                " ON CONFLICT(uid, poi_uid) DO UPDATE SET visited_at=excluded.visited_at",
                (uid, poi_uid, int(time.time())))
        self._x(
            "DELETE FROM user_history WHERE uid = ? AND poi_uid NOT IN ("
            "  SELECT poi_uid FROM user_history WHERE uid = ?"
            "  ORDER BY visited_at DESC LIMIT ?)", (uid, uid, HISTORY_LIMIT))
        self.bump_rev("users")

    # -- 违禁词库与内容审核引擎 ---------------------------------------------
    def list_banned_words(self) -> list[dict]:
        rows = self._q("SELECT * FROM banned_words ORDER BY id DESC")
        return [{
            "id": int(r["id"]),
            "word": r["word"],
            "mode": r["mode"] or "block",
            "category": r["category"] or "自定义",
            "hitCount": int(r["hit_count"] or 0),
            "createdBy": r["created_by"] or "system",
            "createdAt": int(r["created_at"] or 0),
        } for r in rows]

    def add_banned_words(self, words: list[str], mode: str, category: str,
                         created_by: str) -> tuple[int, list[dict]]:
        if mode not in ("block", "mask"):
            mode = "block"
        cat = (category or "自定义").strip()[:32] or "自定义"
        now = int(time.time())
        added = 0
        items: list[dict] = []
        for raw in words:
            w = raw.strip()
            if not w or len(w) > 64:
                continue
            existing = self._q("SELECT id FROM banned_words WHERE word = ?", (w,))
            if existing:
                wid = int(existing[0]["id"])
                self._x("UPDATE banned_words SET mode = ?, category = ? WHERE id = ?",
                        (mode, cat, wid))
            else:
                cur = self._x(
                    "INSERT INTO banned_words(word, mode, category, created_by, created_at)"
                    " VALUES(?,?,?,?,?)", (w, mode, cat, created_by, now))
                wid = int(cur.lastrowid)
                added += 1
            items.append({"id": wid, "word": w, "mode": mode, "category": cat})
        if items:
            self.bump_rev("bannedWords")
        return added, items

    def update_banned_word(self, wid: int, mode: str | None = None,
                           category: str | None = None, word: str | None = None) -> tuple[bool, str]:
        rows = self._q("SELECT * FROM banned_words WHERE id = ?", (wid,))
        if not rows:
            return False, "违禁词不存在"
        cur = rows[0]
        new_word = cur["word"] if word is None else word.strip()
        new_mode = cur["mode"] if mode is None else mode.strip()
        new_cat = cur["category"] if category is None else category.strip()[:32]
        if not new_word:
            return False, "违禁词不能为空"
        if new_mode not in ("block", "mask"):
            return False, "处理策略必须为 block（禁止发布）或 mask（自动替换为 ***）"
        try:
            self._x("UPDATE banned_words SET word=?, mode=?, category=? WHERE id=?",
                    (new_word, new_mode, new_cat or "自定义", wid))
        except sqlite3.IntegrityError:
            return False, "该违禁词已存在"
        self.bump_rev("bannedWords")
        return True, ""

    def delete_banned_word(self, wid: int) -> bool:
        cur = self._x("DELETE FROM banned_words WHERE id = ?", (wid,))
        if cur.rowcount > 0:
            self.bump_rev("bannedWords")
            return True
        return False

    def moderate_text(self, text: str, record_hits: bool = True) -> dict:
        """对照违禁词库检测文本，返回 {blocked, blockedWords, maskedWords, filteredText}。"""
        rules = self._q("SELECT id, word, mode FROM banned_words ORDER BY LENGTH(word) DESC")
        compact_text = _normalize_compact(text)
        blocked_words: list[str] = []
        masked_words: list[str] = []
        hit_ids: list[int] = []
        filtered = text

        for r in rules:
            word = str(r["word"])
            if not word:
                continue
            compact_word = _normalize_compact(word)
            if not compact_word:
                continue
            matched = (word.lower() in text.lower()) or (compact_word in compact_text)
            if not matched:
                continue
            hit_ids.append(int(r["id"]))
            if r["mode"] == "block":
                blocked_words.append(word)
            else:
                masked_words.append(word)
                # 忽略大小写与中间插空格替换为 ***
                pattern = r"[\s\u200b]*".join(re.escape(ch) for ch in word)
                filtered = re.sub(pattern, "***", filtered, flags=re.IGNORECASE)

        if record_hits and hit_ids:
            for wid in hit_ids:
                self._x("UPDATE banned_words SET hit_count = hit_count + 1 WHERE id = ?", (wid,))

        return {
            "blocked": bool(blocked_words),
            "blockedWords": blocked_words,
            "maskedWords": masked_words,
            "filteredText": filtered,
            "filtered": filtered != text,
        }

    # -- 日记 ------------------------------------------------------------
    def _diary_payload(self, row: sqlite3.Row, viewer_uid: int | None = None) -> dict:
        did = int(row["id"])
        tags = [r["tag"] for r in
                self._q("SELECT tag FROM diary_tags WHERE diary_id = ?", (did,))]
        media = self._q("SELECT kind, path FROM diary_media WHERE diary_id = ? ORDER BY id", (did,))
        comments = self._q(
            "SELECT c.id, c.author, COALESCE(NULLIF(c.author_uid, 0), u.uid, 0) AS resolved_uid,"
            " c.rating, c.content, c.source, c.date, c.parent_id,"
            " c.status, c.moderation_reason, c.ip_location"
            " FROM diary_comments c"
            " LEFT JOIN users u ON c.author_uid = 0 AND u.name = c.author"
            " WHERE c.diary_id = ? ORDER BY c.id", (did,))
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
        diary_author_uid = 0
        aid_raw = str(row["author_id"] or "").strip()
        if aid_raw.isdigit():
            diary_author_uid = int(aid_raw)
        elif row["author_name"]:
            u_match = self._q("SELECT uid FROM users WHERE name = ?", (row["author_name"],))
            if u_match:
                diary_author_uid = int(u_match[0]["uid"])

        comment_list = []
        for c in comments:
            cid = int(c["id"])
            is_hidden = (c["status"] or "normal") == "hidden"
            comment_list.append({
                "id": cid,
                "parentId": int(c["parent_id"]),
                "author": c["author"],
                "authorUid": int(c["resolved_uid"] or 0),
                "rating": float(c["rating"]),
                "content": HIDDEN_COMMENT_PLACEHOLDER if is_hidden else c["content"],
                "source": c["source"],
                "date": c["date"],
                "status": c["status"] or "normal",
                "hidden": is_hidden,
                "moderationReason": c["moderation_reason"] or "",
                "ipLocation": c["ip_location"] or "",
                "likes": likes.get(cid, 0),
                "dislikes": dislikes.get(cid, 0),
                "myReaction": mine.get(cid, 0),
            })
        return {
            "id": did, "title": row["title"], "authorId": row["author_id"],
            "authorUid": diary_author_uid,
            "authorName": row["author_name"], "destination": row["destination"],
            "sourceInfo": row["source_info"], "content": row["content"],
            "ipLocation": row["ip_location"] or "",
            "tags": tags,
            "imagePaths": [m["path"] for m in media if m["kind"] == "image"],
            "videoPaths": [m["path"] for m in media if m["kind"] == "video"],
            "comments": comment_list,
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

    def admin_list_diaries(self, q: str = "") -> list[dict]:
        q_low = q.strip().lower()
        out = []
        for row in self._q("SELECT * FROM diaries ORDER BY id DESC"):
            did = int(row["id"])
            if q_low:
                hay = f"{did} {row['title']} {row['destination']} {row['author_name']}".lower()
                if q_low not in hay:
                    continue
            comm_total = int(self._q(
                "SELECT COUNT(*) c FROM diary_comments WHERE diary_id = ?", (did,))[0]["c"])
            comm_hidden = int(self._q(
                "SELECT COUNT(*) c FROM diary_comments WHERE diary_id = ? AND status = 'hidden'",
                (did,))[0]["c"])
            rc = int(row["rating_count"])
            out.append({
                "id": did,
                "title": row["title"],
                "authorName": row["author_name"],
                "destination": row["destination"],
                "views": int(row["views"]),
                "avgRating": round(float(row["rating_sum"]) / rc, 2) if rc > 0 else 0.0,
                "ratingCount": rc,
                "commentCount": comm_total,
                "hiddenCommentCount": comm_hidden,
                "createdAt": int(row["created_at"]),
                "contentPreview": str(row["content"])[:120],
            })
        return out

    def upsert_diary(self, d: dict) -> int:
        did = int(d.get("id") or 0)
        if did <= 0:
            did = int(self._x("SELECT COALESCE(MAX(id),0)+1 FROM diaries").fetchone()[0])
        now = int(time.time())
        self._x(
            "INSERT INTO diaries(id, title, author_id, author_name, destination, source_info,"
            " content, views, rating_sum, rating_count, created_at, compression_algo,"
            " original_bytes, compressed_bytes, ip_location, updated_at)"
            " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"
            " ON CONFLICT(id) DO UPDATE SET title=excluded.title,"
            " author_id=excluded.author_id, author_name=excluded.author_name,"
            " destination=excluded.destination, source_info=excluded.source_info,"
            " content=excluded.content, views=excluded.views,"
            " rating_sum=excluded.rating_sum, rating_count=excluded.rating_count,"
            " created_at=excluded.created_at, compression_algo=excluded.compression_algo,"
            " original_bytes=excluded.original_bytes,"
            " compressed_bytes=excluded.compressed_bytes,"
            " ip_location=CASE WHEN excluded.ip_location != '' THEN excluded.ip_location ELSE diaries.ip_location END,"
            " updated_at=excluded.updated_at",
            (did, d.get("title", ""), d.get("authorId", ""), d.get("authorName", ""),
             d.get("destination", ""), d.get("sourceInfo", ""), d.get("content", ""),
             int(d.get("views", 0)), float(d.get("ratingSum", 0.0)),
             int(d.get("ratingCount", 0)), int(d.get("createdAt", 0)),
             int(d.get("compressionAlgo", 1)), int(d.get("originalContentBytes", 0)),
             int(d.get("compressedContentBytes", 0)), str(d.get("ipLocation") or ""), now))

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

        self._x("DELETE FROM diary_comments WHERE diary_id = ?", (did,))
        id_map: dict[int, int] = {}
        pending_replies: list[tuple[int, int]] = []
        for c in d.get("comments", []):
            cur = self._x(
                "INSERT INTO diary_comments(diary_id, author, author_uid, rating, content, source,"
                " date, created_at, parent_id, status, moderation_reason, ip_location)"
                " VALUES(?,?,?,?,?,?,?,?,0,?,?,?)",
                (did, c.get("author", ""), int(c.get("authorUid") or 0),
                 float(c.get("rating", 0.0)), c.get("content", ""), c.get("source", ""),
                 c.get("date", ""), now, c.get("status", "normal") or "normal",
                 c.get("moderationReason", ""), str(c.get("ipLocation") or "")))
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
        self.bump_rev("diaries", "comments")
        return did

    def is_diary_owner(self, did: int, uid: int) -> tuple[bool, bool]:
        rows = self._q("SELECT author_id, author_name FROM diaries WHERE id = ?", (did,))
        if not rows:
            return False, False
        urows = self._q("SELECT name FROM users WHERE uid = ?", (uid,))
        uname = str(urows[0]["name"]) if urows else ""
        aid = str(rows[0]["author_id"] or "").strip()
        aname = str(rows[0]["author_name"] or "").strip()
        uid_str = str(uid)
        owned = (aid == uid_str) or (bool(uname) and (aname == uname or aid == uname))
        return True, owned

    def delete_diary(self, did: int) -> bool:
        cur = self._x("DELETE FROM diaries WHERE id = ?", (did,))
        if cur.rowcount > 0:
            self.bump_rev("diaries", "comments")
            return True
        return False

    def bump_views(self, did: int) -> int | None:
        cur = self._x("UPDATE diaries SET views = views + 1 WHERE id = ?", (did,))
        if cur.rowcount == 0:
            return None
        row = self._q("SELECT views FROM diaries WHERE id = ?", (did,))[0]
        return int(row["views"])

    def add_rating(self, did: int, score: float) -> bool:
        cur = self._x("UPDATE diaries SET rating_sum = rating_sum + ?,"
                      " rating_count = rating_count + 1 WHERE id = ?", (score, did))
        if cur.rowcount > 0:
            self.bump_rev("diaries")
            return True
        return False

    def add_comment(self, did: int, c: dict, author_uid: int = 0) -> bool:
        if not self._q("SELECT 1 FROM diaries WHERE id = ?", (did,)):
            return False
        parent_id = int(c.get("parentId") or 0)
        if parent_id > 0 and not self._q(
                "SELECT 1 FROM diary_comments WHERE id = ? AND diary_id = ?",
                (parent_id, did)):
            return False
        author_name = str(c.get("author", "")).strip()
        if not author_name and author_uid > 0:
            author_name = self.user_name(author_uid)
        cur = self._x(
            "INSERT INTO diary_comments(diary_id, author, author_uid, rating, content, source,"
            " date, created_at, parent_id, status, ip_location) VALUES(?,?,?,?,?,?,?,?,?,'normal',?)",
            (did, author_name, int(author_uid), float(c.get("rating", 0.0)),
             c.get("content", ""), c.get("source", ""),
             c.get("date", "") or time.strftime("%Y-%m-%d"),
             int(time.time()), parent_id, str(c.get("ipLocation") or "")))
        c["id"] = int(cur.lastrowid)
        # 回复别人的评论 → 给对方投一条互动通知私信（回复自己不算）
        if parent_id > 0:
            self.notify_comment_event(int(author_uid), parent_id, "reply",
                                      reply_text=str(c.get("content", "")), dedupe_seconds=30)
        self.bump_rev("comments", "diaries")
        return True

    # -- 互动通知（复用 user_messages，不新增表） --------------------------
    #
    # 为什么塞进私信表而不是新建 notifications 表：
    #   桌面端「旅友私信」Tab 与 Web 社区都已经有会话列表、未读角标、2.5s 轮询，
    #   通知本质上就是「对方发给你的一条消息」，复用同一张表即可自动获得这些能力，
    #   schema 一行不用改，也就没有迁移风险。
    # 代价是通知与真人对话并列，因此正文统一加 🔔 前缀，一眼能分辨。
    NOTIFY_TAG = "🔔 "

    @staticmethod
    def _excerpt(text, limit: int = 60) -> str:
        s = " ".join(str(text or "").split())
        return s if len(s) <= limit else s[: max(1, limit - 1)] + "…"

    def _comment_author_uid(self, comment_id: int) -> int:
        """评论作者的 uid：优先 author_uid 列，老数据（author_uid=0）按昵称回查。"""
        rows = self._q("SELECT author, author_uid FROM diary_comments WHERE id = ?",
                       (comment_id,))
        if not rows:
            return 0
        uid = int(rows[0]["author_uid"] or 0)
        if uid > 0:
            return uid
        name = str(rows[0]["author"] or "").strip()
        if not name:
            return 0
        hit = self._q("SELECT uid FROM users WHERE name = ?", (name,))
        return int(hit[0]["uid"]) if hit else 0

    def notify_comment_event(self, actor_uid: int, comment_id: int, event: str,
                             reply_text: str = "", dedupe_seconds: int = 0) -> int:
        """给评论作者投一条互动通知私信，返回新消息 id（0 表示没发）。

        发送者是动作发起人（这样收件人能在会话里直接回话），正文描述发生了什么。
        通知不做违禁词过滤：它是系统生成的事件描述，不是用户自由输入。
        """
        if actor_uid <= 0 or comment_id <= 0 or event not in ("like", "reply"):
            return 0
        info = self._q(
            "SELECT c.content, d.title FROM diary_comments c"
            " LEFT JOIN diaries d ON d.id = c.diary_id WHERE c.id = ?", (comment_id,))
        if not info:
            return 0
        receiver_uid = self._comment_author_uid(comment_id)
        if receiver_uid <= 0 or receiver_uid == actor_uid or not self.user_exists(receiver_uid):
            return 0

        title = self._excerpt(info[0]["title"] or "游记", 40)
        excerpt = self._excerpt(info[0]["content"], 60)
        if event == "like":
            content = f"{self.NOTIFY_TAG}赞了你在《{title}》下的点评：「{excerpt}」"
        else:
            content = f"{self.NOTIFY_TAG}回复了你在《{title}》下的点评：「{excerpt}」"
            if str(reply_text or "").strip():
                content += f"\n{self._excerpt(reply_text, 120)}"
        content = content[:1000]

        now = int(time.time())
        if dedupe_seconds > 0:
            # 反复取消再点赞属于同一件事，短时间内不重复打扰
            dup = self._q(
                "SELECT 1 FROM user_messages WHERE sender_uid = ? AND receiver_uid = ?"
                " AND content = ? AND created_at >= ?",
                (actor_uid, receiver_uid, content, now - int(dedupe_seconds)))
            if dup:
                return 0
        cur = self._x(
            "INSERT INTO user_messages(sender_uid, receiver_uid, content, is_read, created_at)"
            " VALUES(?,?,?,0,?)", (actor_uid, receiver_uid, content, now))
        self.bump_rev("messages")
        return int(cur.lastrowid)

    # -- 管理员评论治理 ---------------------------------------------------
    def admin_list_comments(self, q: str = "", status_filter: str = "all",
                            diary_id: int = 0) -> list[dict]:
        sql = (
            "SELECT c.*, d.title AS diary_title, d.destination AS diary_dest,"
            " COALESCE(u.uid, c.author_uid, 0) AS resolved_uid,"
            " COALESCE(u.status, 'active') AS author_status"
            " FROM diary_comments c"
            " LEFT JOIN diaries d ON d.id = c.diary_id"
            " LEFT JOIN users u ON (c.author_uid > 0 AND u.uid = c.author_uid)"
            "   OR (c.author_uid = 0 AND u.name = c.author)"
            " ORDER BY c.id DESC"
        )
        rows = self._q(sql)
        q_low = q.strip().lower()
        out = []
        for r in rows:
            cid = int(r["id"])
            did = int(r["diary_id"])
            if diary_id > 0 and did != diary_id:
                continue
            st = r["status"] or "normal"
            if status_filter not in ("", "all") and st != status_filter:
                continue
            content = str(r["content"] or "")
            author = str(r["author"] or "")
            d_title = str(r["diary_title"] or f"游记#{did}")
            if q_low:
                hay = f"{cid} {did} {d_title} {author} {content} {r['moderation_reason']}".lower()
                if q_low not in hay:
                    continue
            likes, dislikes = self.comment_reaction_counts(cid)
            mod = self.moderate_text(content, record_hits=False)
            matched = mod["blockedWords"] + mod["maskedWords"]
            out.append({
                "id": cid,
                "diaryId": did,
                "diaryTitle": d_title,
                "destination": r["diary_dest"] or "",
                "parentId": int(r["parent_id"] or 0),
                "author": author,
                "authorUid": int(r["resolved_uid"] or 0),
                "authorStatus": r["author_status"] or "active",
                "rating": float(r["rating"] or 0.0),
                "content": content,
                "source": r["source"] or "",
                "date": r["date"] or "",
                "createdAt": int(r["created_at"] or 0),
                "status": st,
                "moderationReason": r["moderation_reason"] or "",
                "moderatedBy": r["moderated_by"] or "",
                "moderatedAt": int(r["moderated_at"] or 0),
                "likes": likes,
                "dislikes": dislikes,
                "matchedBannedWords": matched,
            })
        return out

    def set_comment_status(self, cid: int, status: str, reason: str,
                           admin_name: str) -> tuple[bool, str]:
        if status not in ("normal", "hidden"):
            return False, "评论状态必须为 normal（正常）或 hidden（封禁屏蔽）"
        rows = self._q("SELECT id FROM diary_comments WHERE id = ?", (cid,))
        if not rows:
            return False, "评论不存在"
        now = int(time.time())
        clean_reason = "" if status == "normal" else (reason.strip()[:200] or "违反社区评论规范")
        self._x(
            "UPDATE diary_comments SET status = ?, moderation_reason = ?,"
            " moderated_by = ?, moderated_at = ? WHERE id = ?",
            (status, clean_reason, admin_name, now, cid))
        self.bump_rev("comments", "diaries")
        return True, ""

    def delete_comment(self, cid: int) -> tuple[bool, int]:
        """彻底删除指定评论及其楼中楼回复与赞踩，返回 (是否成功, 总删除条数)。"""
        rows = self._q("SELECT id FROM diary_comments WHERE id = ?", (cid,))
        if not rows:
            return False, 0
        replies = self._q("SELECT id FROM diary_comments WHERE parent_id = ?", (cid,))
        all_ids = [cid] + [int(r["id"]) for r in replies]
        for target_id in all_ids:
            self._x("DELETE FROM diary_comments WHERE id = ?", (target_id,))
        self.bump_rev("comments", "diaries")
        return True, len(all_ids)

    def scan_comments_with_banned_words(self, action: str, admin_name: str) -> dict:
        """全站存量评论违禁词扫描：preview（仅预览）/ hide（屏蔽违规）/ mask（打码替换）。"""
        rows = self._q(
            "SELECT c.id, c.diary_id, d.title AS diary_title, c.author, c.content, c.status"
            " FROM diary_comments c LEFT JOIN diaries d ON d.id = c.diary_id"
            " WHERE c.status = 'normal' ORDER BY c.id DESC")
        hits = []
        affected = 0
        now = int(time.time())
        for r in rows:
            cid = int(r["id"])
            content = str(r["content"] or "")
            mod = self.moderate_text(content, record_hits=(action != "preview"))
            matched = mod["blockedWords"] + mod["maskedWords"]
            if not matched:
                continue
            hits.append({
                "id": cid,
                "diaryId": int(r["diary_id"]),
                "diaryTitle": r["diary_title"] or f"游记#{r['diary_id']}",
                "author": r["author"],
                "content": content,
                "matchedWords": matched,
                "blocked": mod["blocked"],
                "filteredPreview": mod["filteredText"],
            })
            if action == "hide":
                reason = f"触发违禁词：{'、'.join(matched[:4])}"
                self._x(
                    "UPDATE diary_comments SET status='hidden', moderation_reason=?,"
                    " moderated_by=?, moderated_at=? WHERE id=?",
                    (reason, admin_name, now, cid))
                affected += 1
            elif action == "mask":
                masked = content
                for w in matched:
                    pattern = r"[\s\u200b]*".join(re.escape(ch) for ch in w)
                    masked = re.sub(pattern, "***", masked, flags=re.IGNORECASE)
                if masked != content:
                    self._x(
                        "UPDATE diary_comments SET content=?, moderation_reason=?,"
                        " moderated_by=?, moderated_at=? WHERE id=?",
                        (masked, f"违禁词自动打码：{'、'.join(matched[:4])}", admin_name, now, cid))
                    affected += 1
        if affected > 0:
            self.bump_rev("comments", "diaries")
        return {"scanned": len(rows), "matchedCount": len(hits),
                "affectedCount": affected, "hits": hits}

    def react_comment(self, did: int, cid: int, uid: int, kind: int) -> int | None:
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
        # 只在「从没赞/踩变成赞」时通知：取消再赞是同一件事的反复，1 小时内去重
        if target == 1 and cur_kind != 1:
            self.notify_comment_event(uid, cid, "like", dedupe_seconds=3600)
        self.bump_rev("comments")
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
            "follows": int(self._q("SELECT COUNT(*) c FROM user_follows")[0]["c"]),
            "messages": int(self._q("SELECT COUNT(*) c FROM user_messages")[0]["c"]),
        }

    # -- 用户互通：旅友广场 / 公开主页 / 关注 / 私信 ------------------------
    def community_list_users(self, q: str = "", viewer_uid: int | None = None) -> list[dict]:
        rows = self._q(
            "SELECT uid, name, role, status, last_login_at, created_at"
            " FROM users WHERE status != 'banned' ORDER BY last_login_at DESC, uid ASC")
        following_set: set[int] = set()
        if viewer_uid:
            for r in self._q("SELECT followee_uid FROM user_follows WHERE follower_uid = ?",
                             (int(viewer_uid),)):
                following_set.add(int(r["followee_uid"]))
        q_low = q.strip().lower()
        out: list[dict] = []
        for r in rows:
            uid = int(r["uid"])
            name = str(r["name"])
            tags = [t["tag"] for t in
                    self._q("SELECT tag FROM user_interests WHERE uid = ? ORDER BY tag", (uid,))]
            if q_low:
                hay = f"{uid} {name} {' '.join(tags)}".lower()
                if q_low not in hay:
                    continue
            followers = int(self._q(
                "SELECT COUNT(*) c FROM user_follows WHERE followee_uid = ?", (uid,))[0]["c"])
            following = int(self._q(
                "SELECT COUNT(*) c FROM user_follows WHERE follower_uid = ?", (uid,))[0]["c"])
            diaries = int(self._q(
                "SELECT COUNT(*) c FROM diaries WHERE author_name = ? OR author_id = ?",
                (name, name))[0]["c"])
            comments = int(self._q(
                "SELECT COUNT(*) c FROM diary_comments"
                " WHERE (author_uid = ? OR author = ?) AND status = 'normal'",
                (uid, name))[0]["c"])
            favs = int(self._q(
                "SELECT COUNT(*) c FROM user_favorites WHERE uid = ?", (uid,))[0]["c"])
            out.append({
                "uid": uid,
                "name": name,
                "role": r["role"] or "user",
                "status": r["status"] or "active",
                "interests": tags,
                "followerCount": followers,
                "followingCount": following,
                "diaryCount": diaries,
                "commentCount": comments,
                "favoriteCount": favs,
                "isFollowing": uid in following_set,
                "isMe": viewer_uid == uid,
                "lastLoginAt": int(r["last_login_at"] or 0),
                "createdAt": int(r["created_at"] or 0),
            })
        return out

    def community_user_profile(self, uid: int, viewer_uid: int | None = None) -> dict | None:
        rows = self._q(
            "SELECT uid, name, role, status, last_login_at, created_at FROM users WHERE uid = ?",
            (uid,))
        if not rows:
            return None
        r = rows[0]
        if (r["status"] or "active") == "banned":
            return None
        name = str(r["name"])
        tags = [t["tag"] for t in
                self._q("SELECT tag FROM user_interests WHERE uid = ? ORDER BY tag", (uid,))]
        followers = int(self._q(
            "SELECT COUNT(*) c FROM user_follows WHERE followee_uid = ?", (uid,))[0]["c"])
        following = int(self._q(
            "SELECT COUNT(*) c FROM user_follows WHERE follower_uid = ?", (uid,))[0]["c"])
        is_following = False
        if viewer_uid:
            is_following = bool(self._q(
                "SELECT 1 FROM user_follows WHERE follower_uid = ? AND followee_uid = ?",
                (int(viewer_uid), uid)))
        diary_rows = self._q(
            "SELECT id, title, destination, views, rating_sum, rating_count, created_at"
            " FROM diaries WHERE author_name = ? OR author_id = ? OR author_id = ?"
            " ORDER BY id DESC LIMIT 30",
            (name, name, str(uid)))
        comm_rows = self._q(
            "SELECT c.id, c.diary_id, d.title AS diary_title, c.content, c.rating, c.date, c.status"
            " FROM diary_comments c LEFT JOIN diaries d ON d.id = c.diary_id"
            " WHERE (c.author_uid = ? OR c.author = ?) ORDER BY c.id DESC LIMIT 30",
            (uid, name))
        return {
            "uid": uid,
            "name": name,
            "role": r["role"] or "user",
            "status": r["status"] or "active",
            "interests": tags,
            "followerCount": followers,
            "followingCount": following,
            "isFollowing": is_following,
            "lastLoginAt": int(r["last_login_at"] or 0),
            "createdAt": int(r["created_at"] or 0),
            "diaries": [{
                "id": int(d["id"]),
                "title": d["title"],
                "destination": d["destination"],
                "views": int(d["views"]),
                "avgRating": round(float(d["rating_sum"]) / int(d["rating_count"]), 2)
                             if int(d["rating_count"]) > 0 else 0.0,
                "createdAt": int(d["created_at"]),
            } for d in diary_rows],
            "comments": [{
                "id": int(c["id"]),
                "diaryId": int(c["diary_id"]),
                "diaryTitle": c["diary_title"] or f"游记#{c['diary_id']}",
                "content": HIDDEN_COMMENT_PLACEHOLDER if (c["status"] or "normal") == "hidden" else c["content"],
                "rating": float(c["rating"]),
                "date": c["date"],
                "hidden": (c["status"] or "normal") == "hidden",
            } for c in comm_rows],
        }

    def set_follow(self, follower_uid: int, followee_uid: int, follow: bool) -> tuple[bool, str, int]:
        if follower_uid == followee_uid:
            return False, "不能关注自己", 0
        if not self.user_exists(followee_uid):
            return False, "目标用户不存在", 0
        if follow:
            self._x(
                "INSERT OR IGNORE INTO user_follows(follower_uid, followee_uid, created_at)"
                " VALUES(?,?,?)", (follower_uid, followee_uid, int(time.time())))
        else:
            self._x(
                "DELETE FROM user_follows WHERE follower_uid = ? AND followee_uid = ?",
                (follower_uid, followee_uid))
        cnt = int(self._q(
            "SELECT COUNT(*) c FROM user_follows WHERE followee_uid = ?", (followee_uid,))[0]["c"])
        self.bump_rev("users")
        return True, "", cnt

    def list_conversations(self, my_uid: int) -> list[dict]:
        rows = self._q(
            "SELECT id, sender_uid, receiver_uid, content, is_read, created_at"
            " FROM user_messages WHERE sender_uid = ? OR receiver_uid = ?"
            " ORDER BY id DESC", (my_uid, my_uid))
        convs: dict[int, dict] = {}
        for r in rows:
            s_uid = int(r["sender_uid"])
            r_uid = int(r["receiver_uid"])
            peer = r_uid if s_uid == my_uid else s_uid
            if peer not in convs:
                peer_rows = self._q("SELECT name, role, status FROM users WHERE uid = ?", (peer,))
                if not peer_rows:
                    continue
                convs[peer] = {
                    "peerUid": peer,
                    "peerName": peer_rows[0]["name"],
                    "peerRole": peer_rows[0]["role"] or "user",
                    "peerStatus": peer_rows[0]["status"] or "active",
                    "lastMessage": r["content"],
                    "lastTime": int(r["created_at"]),
                    "unreadCount": 0,
                }
            if r_uid == my_uid and int(r["is_read"]) == 0:
                convs[peer]["unreadCount"] += 1
        return list(convs.values())

    def list_messages(self, my_uid: int, peer_uid: int) -> list[dict]:
        # 打开会话即把对方发给我的未读消息标记为已读
        cur = self._x(
            "UPDATE user_messages SET is_read = 1 WHERE sender_uid = ? AND receiver_uid = ? AND is_read = 0",
            (peer_uid, my_uid))
        if cur.rowcount > 0:
            self.bump_rev("messages")
        rows = self._q(
            "SELECT m.id, m.sender_uid, m.receiver_uid, m.content, m.is_read, m.created_at,"
            " u.name AS sender_name"
            " FROM user_messages m LEFT JOIN users u ON u.uid = m.sender_uid"
            " WHERE (m.sender_uid = ? AND m.receiver_uid = ?)"
            "    OR (m.sender_uid = ? AND m.receiver_uid = ?)"
            " ORDER BY m.id ASC LIMIT 200",
            (my_uid, peer_uid, peer_uid, my_uid))
        return [{
            "id": int(r["id"]),
            "senderUid": int(r["sender_uid"]),
            "senderName": r["sender_name"] or f"用户#{r['sender_uid']}",
            "receiverUid": int(r["receiver_uid"]),
            "content": r["content"],
            "isRead": bool(r["is_read"]),
            "isMine": int(r["sender_uid"]) == my_uid,
            "createdAt": int(r["created_at"]),
        } for r in rows]

    def send_message(self, sender_uid: int, receiver_uid: int, content: str) -> tuple[dict | None, str]:
        if sender_uid == receiver_uid:
            return None, "不能给自己发送私信"
        if not self.user_exists(receiver_uid):
            return None, "接收方用户不存在"
        text = content.strip()
        if not text:
            return None, "私信内容不能为空"
        if len(text) > 1000:
            return None, "单条私信不能超过 1000 字"
        mod = self.moderate_text(text)
        if mod["blocked"]:
            return None, f"私信包含违禁词「{'、'.join(mod['blockedWords'])}」，已被系统拦截"
        final_text = mod["filteredText"]
        now = int(time.time())
        cur = self._x(
            "INSERT INTO user_messages(sender_uid, receiver_uid, content, is_read, created_at)"
            " VALUES(?,?,?,0,?)", (sender_uid, receiver_uid, final_text, now))
        self.bump_rev("messages")
        return {
            "id": int(cur.lastrowid),
            "senderUid": sender_uid,
            "senderName": self.user_name(sender_uid),
            "receiverUid": receiver_uid,
            "content": final_text,
            "filtered": mod["filtered"],
            "isMine": True,
            "createdAt": now,
        }, ""

    def admin_dashboard(self) -> dict:
        # 先触发一次到期封禁刷新，确保统计准确
        for r in self._q("SELECT uid FROM users WHERE status != 'active' AND ban_until > 0"):
            self.resolve_user_status(int(r["uid"]))
        total_users = int(self._q("SELECT COUNT(*) c FROM users")[0]["c"])
        admin_users = int(self._q("SELECT COUNT(*) c FROM users WHERE role = 'admin'")[0]["c"])
        banned_users = int(self._q("SELECT COUNT(*) c FROM users WHERE status = 'banned'")[0]["c"])
        muted_users = int(self._q("SELECT COUNT(*) c FROM users WHERE status = 'muted'")[0]["c"])
        total_diaries = int(self._q("SELECT COUNT(*) c FROM diaries")[0]["c"])
        total_comments = int(self._q("SELECT COUNT(*) c FROM diary_comments")[0]["c"])
        hidden_comments = int(self._q(
            "SELECT COUNT(*) c FROM diary_comments WHERE status = 'hidden'")[0]["c"])
        total_words = int(self._q("SELECT COUNT(*) c FROM banned_words")[0]["c"])
        total_hits = int(self._q("SELECT COALESCE(SUM(hit_count), 0) c FROM banned_words")[0]["c"])
        top_words = self._q(
            "SELECT id, word, mode, category, hit_count FROM banned_words"
            " ORDER BY hit_count DESC, id ASC LIMIT 8")
        return {
            "summary": {
                "totalUsers": total_users,
                "activeUsers": total_users - banned_users - muted_users,
                "adminUsers": admin_users,
                "bannedUsers": banned_users,
                "mutedUsers": muted_users,
                "totalDiaries": total_diaries,
                "totalComments": total_comments,
                "hiddenComments": hidden_comments,
                "bannedWordsCount": total_words,
                "bannedWordHits": total_hits,
            },
            "topBannedWords": [{
                "id": int(r["id"]),
                "word": r["word"],
                "mode": r["mode"],
                "category": r["category"],
                "hitCount": int(r["hit_count"]),
            } for r in top_words],
            "recentLogs": self.list_audit_logs(limit=15),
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
    server_version = "TravelSystemAPI/2.1"
    store: Store
    signer: TokenSigner
    tile_cache_dir: str = ""
    avatar_dir: str = ""
    spot_image_dir: str = ""
    web_dir: str = ""
    downloads_dir: str = ""
    listen_port: int = 8710

    # -- 工具 ------------------------------------------------------------
    def log_message(self, fmt, *args):  # 精简日志，带时间戳（兼容 pythonw 无 stderr 场景）
        if sys.stderr is not None:
            try:
                sys.stderr.write("[%s] %s - %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"),
                                                     self.address_string(), fmt % args))
            except OSError:
                pass

    def _send(self, status: int, payload: dict) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Headers", "Content-Type, Authorization")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS")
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
        if uid is None:
            if required:
                raise ApiError(HTTPStatus.UNAUTHORIZED, "未登录或登录已过期")
            return None
        status, reason, until = self.store.resolve_user_status(uid)
        if status == "not_found":
            if required:
                raise ApiError(HTTPStatus.UNAUTHORIZED, "账号不存在或已被删除")
            return None
        if status == "banned":
            if required:
                raise ApiError(HTTPStatus.FORBIDDEN,
                               "账号已被封禁" + self.store.format_ban_notice(status, reason, until))
            return None
        return uid

    def _require_admin(self) -> int:
        uid = self._auth_uid(required=True)
        assert uid is not None
        if not self.store.is_admin(uid):
            raise ApiError(HTTPStatus.FORBIDDEN, "需要管理员权限才能访问此接口")
        return uid

    def _check_not_muted(self, uid: int) -> None:
        status, reason, until = self.store.resolve_user_status(uid)
        if status == "muted":
            raise ApiError(HTTPStatus.FORBIDDEN,
                           "账号处于禁言状态" + self.store.format_ban_notice(status, reason, until))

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

    def do_PUT(self):
        self._dispatch("PUT")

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

        # 管理员独立前端与用户社区平台入口：/admin -> web/admin.html，/community -> web/community.html
        if parts == ["admin"]:
            rel = ["admin.html"]
        elif parts == ["community"]:
            rel = ["community.html"]
        else:
            rel = parts if parts else ["index.html"]
        target = self._safe_join(self.web_dir, rel)
        if not target or not os.path.isfile(target):
            raise ApiError(HTTPStatus.NOT_FOUND, "页面或资源不存在")
        ctype, _ = mimetypes.guess_type(target)
        if not ctype:
            ctype = "application/octet-stream"
        if ctype.startswith("text/") or ctype in ("application/javascript", "application/json"):
            ctype = f"{ctype}; charset=utf-8"
        cache_sec = 3600 if target.endswith((".png", ".jpg", ".svg", ".ico")) else 30
        self._stream_file(target, ctype, head_only=head_only, cache_seconds=cache_sec)

    def _client_ip(self) -> str:
        xff = self.headers.get("X-Forwarded-For", "").strip()
        if xff:
            return xff.split(",")[0].strip()
        xri = self.headers.get("X-Real-IP", "").strip()
        if xri:
            return xri
        if self.client_address:
            return str(self.client_address[0])
        return ""

    def _client_ip_location(self) -> str:
        return resolve_ip_location(self._client_ip())

    def _serve_avatar(self, uid: int) -> None:
        if not self.avatar_dir:
            raise ApiError(HTTPStatus.NOT_FOUND, "未设置头像")
        path = os.path.join(self.avatar_dir, f"u{uid}.png")
        if not os.path.isfile(path):
            raise ApiError(HTTPStatus.NOT_FOUND, "未设置头像")
        with open(path, "rb") as f:
            data = f.read()
        self._send_binary(HTTPStatus.OK, "image/png", data,
                          {"Cache-Control": "public, max-age=300"})

    def _serve_spot_image(self, query: dict) -> None:
        """景点实景预览图云端代理与缓存：客户端不落盘，命中服务端缓存直接返回，缺失时自动联网抓取。"""
        name = str((query.get("name") or [""])[0]).strip()
        region = str((query.get("region") or [""])[0]).strip()
        if not name or len(name) > 80:
            raise ApiError(HTTPStatus.BAD_REQUEST, "缺少有效的景点名称")
        if not self.spot_image_dir:
            raise ApiError(HTTPStatus.NOT_FOUND, "图片缓存目录未配置")

        key_hash = hashlib.sha256(f"{name}|{region}".encode("utf-8")).hexdigest()[:24]
        os.makedirs(self.spot_image_dir, exist_ok=True)

        # 1) 命中服务端本地缓存
        for ext, ctype in ((".jpg", "image/jpeg"), (".png", "image/png")):
            cached = os.path.join(self.spot_image_dir, key_hash + ext)
            if os.path.isfile(cached) and os.path.getsize(cached) >= 1024:
                with open(cached, "rb") as f:
                    data = f.read()
                self._send_binary(HTTPStatus.OK, ctype, data,
                                  {"Cache-Control": "public, max-age=86400",
                                   "X-Spot-Image-Cache": "HIT"})
                return

        # 短暂负缓存（5 分钟内刚失败过的冷门词条避免反复超时）
        now = time.time()
        with _SPOT_IMG_LOCK:
            miss_at = _SPOT_IMG_MISS_CACHE.get(key_hash, 0.0)
        if miss_at > 0 and (now - miss_at) < 300:
            raise ApiError(HTTPStatus.NOT_FOUND, "暂未找到该景点实景图片")

        # 2) 未命中：联网检索下载并落盘到服务端缓存目录
        fetched = fetch_spot_image_from_web(name, region)
        if fetched is None:
            with _SPOT_IMG_LOCK:
                if len(_SPOT_IMG_MISS_CACHE) > 2048:
                    _SPOT_IMG_MISS_CACHE.clear()
                _SPOT_IMG_MISS_CACHE[key_hash] = now
            raise ApiError(HTTPStatus.NOT_FOUND, "暂未找到该景点实景图片")

        data, ctype, ext = fetched
        final_path = os.path.join(self.spot_image_dir, key_hash + ext)
        tmp_path = final_path + f".{os.getpid()}.{threading.get_ident()}.tmp"
        try:
            with open(tmp_path, "wb") as f:
                f.write(data)
            os.replace(tmp_path, final_path)
        except OSError:
            try:
                if os.path.exists(tmp_path):
                    os.remove(tmp_path)
            except OSError:
                pass

        self._send_binary(HTTPStatus.OK, ctype, data,
                          {"Cache-Control": "public, max-age=86400",
                           "X-Spot-Image-Cache": "MISS"})

    def _dispatch(self, method: str):
        try:
            parts, query = self._path_parts()
            if (not parts or parts[0] != "api") and method in ("GET", "HEAD"):
                self._serve_web_or_download(parts, head_only=(method == "HEAD"))
                return
            if not parts or parts[0] != "api":
                raise ApiError(HTTPStatus.NOT_FOUND, "未知路径")
            route = parts[1:]
            if method == "GET" and len(route) == 5 and route[0] == "tiles":
                self._serve_tile(route[1], route[2], route[3], route[4])
                return
            if method == "GET" and len(route) == 3 and route[0] == "users" and route[1].isdigit() and route[2] == "avatar":
                self._serve_avatar(int(route[1]))
                return
            if method == "GET" and route == ["spots", "image"]:
                self._serve_spot_image(query)
                return
            handler = self._route(method, route, query)
            self._send(HTTPStatus.OK, handler)
        except ApiError as err:
            self._send(err.status, {"error": err.message})
        except BrokenPipeError:
            pass
        except Exception as exc:
            self.log_message("internal error: %r", exc)
            try:
                self._send(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": "服务端内部错误"})
            except Exception:
                pass

    def _route_admin(self, method: str, rest: list[str], query: dict) -> dict:
        store = self.store

        # POST /api/admin/login —— 专属管理员登录通道（严格校验管理员角色）
        if method == "POST" and rest == ["login"]:
            body = self._read_json()
            name = str(body.get("name") or body.get("username") or "").strip()
            password = str(body.get("password") or "")
            uid, err = store.authenticate(name, password)
            if uid is None:
                status = HTTPStatus.FORBIDDEN if "封禁" in err else HTTPStatus.UNAUTHORIZED
                raise ApiError(status, err)
            if not store.is_admin(uid):
                raise ApiError(HTTPStatus.FORBIDDEN, "该账号不是管理员，无权进入管理后台")
            store.log_admin_action(uid, "admin_login", "user", uid, f"管理员 {name} 登录管理后台")
            return {"uid": uid, "token": self.signer.issue(uid), "user": store.user_payload(uid)}

        # 以下全部管理员路由均强制要求合法管理员 Bearer Token
        me = self._require_admin()
        me_name = store.user_name(me)

        # GET /api/admin/me
        if method == "GET" and rest == ["me"]:
            return {"user": store.user_payload(me)}

        # GET /api/admin/dashboard
        if method == "GET" and rest == ["dashboard"]:
            return store.admin_dashboard()

        # GET /api/admin/users
        if method == "GET" and rest == ["users"]:
            q = (query.get("q") or [""])[0]
            st = (query.get("status") or ["all"])[0]
            role = (query.get("role") or ["all"])[0]
            return {"users": store.admin_list_users(q=q, status_filter=st, role_filter=role)}

        # /api/admin/users/<uid>...
        if len(rest) >= 2 and rest[0] == "users" and rest[1].isdigit():
            uid = int(rest[1])
            sub = rest[2:]
            if method == "GET" and not sub:
                detail = store.admin_user_detail(uid)
                if detail is None:
                    raise ApiError(HTTPStatus.NOT_FOUND, "用户不存在")
                return {"user": detail}
            if method == "POST" and sub == ["ban"]:
                body = self._read_json()
                status = str(body.get("status", "banned")).strip()
                reason = str(body.get("reason", ""))
                duration_hours = float(body.get("durationHours") or 0)
                if uid == me and status != "active":
                    raise ApiError(HTTPStatus.BAD_REQUEST, "不能封禁或禁言当前登录的管理员账号")
                ok, err = store.set_user_ban(uid, status, reason, duration_hours)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                target_name = store.user_name(uid)
                action_map = {"banned": "ban_user", "muted": "mute_user", "active": "unban_user"}
                store.log_admin_action(
                    me, action_map.get(status, "ban_user"), "user", uid,
                    f"目标={target_name}，状态={status}，时长={duration_hours}h，原因={reason or '无'}")
                return {"ok": True, "user": store.user_payload(uid)}
            if method == "POST" and sub == ["role"]:
                role = str(self._read_json().get("role", ""))
                if uid == me and role != "admin":
                    raise ApiError(HTTPStatus.BAD_REQUEST, "不能把自己降级")
                ok, err = store.set_role(uid, role)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                store.log_admin_action(
                    me, "set_role", "user", uid,
                    f"目标={store.user_name(uid)}，新角色={role}")
                return {"ok": True, "role": role}
            if method == "POST" and sub == ["reset-password"]:
                new_pwd = str(self._read_json().get("newPassword", ""))
                ok, err = store.reset_password(uid, new_pwd)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                store.log_admin_action(
                    me, "reset_password", "user", uid, f"已重置用户 {store.user_name(uid)} 的登录口令")
                return {"ok": True}
            if method == "DELETE" and not sub:
                if uid == me:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "不能删除当前登录的管理员账号")
                target_name = store.user_name(uid)
                ok, err = store.delete_user(uid)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                store.log_admin_action(me, "delete_user", "user", uid, f"永久删除用户 {target_name}")
                return {"ok": True}

        # GET /api/admin/comments
        if method == "GET" and rest == ["comments"]:
            q = (query.get("q") or [""])[0]
            st = (query.get("status") or ["all"])[0]
            did_str = (query.get("diaryId") or ["0"])[0]
            did = int(did_str) if did_str.isdigit() else 0
            return {"comments": store.admin_list_comments(q=q, status_filter=st, diary_id=did)}

        # POST /api/admin/comments/scan
        if method == "POST" and rest == ["comments", "scan"]:
            action = str(self._read_json().get("action", "preview")).strip()
            if action not in ("preview", "hide", "mask"):
                raise ApiError(HTTPStatus.BAD_REQUEST, "action 需为 preview / hide / mask")
            result = store.scan_comments_with_banned_words(action, me_name)
            if action != "preview":
                store.log_admin_action(
                    me, "scan_comments", "comment", "batch",
                    f"策略={action}，扫描 {result['scanned']} 条，命中 {result['matchedCount']} 条，处理 {result['affectedCount']} 条")
            return result

        # /api/admin/comments/<cid>...
        if len(rest) >= 2 and rest[0] == "comments" and rest[1].isdigit():
            cid = int(rest[1])
            sub = rest[2:]
            if method == "POST" and sub == ["status"]:
                body = self._read_json()
                status = str(body.get("status", "hidden")).strip()
                reason = str(body.get("reason", ""))
                ok, err = store.set_comment_status(cid, status, reason, me_name)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                store.log_admin_action(
                    me, "hide_comment" if status == "hidden" else "restore_comment",
                    "comment", cid, f"状态={status}，原因={reason or '无'}")
                return {"ok": True, "status": status}
            if method == "DELETE" and not sub:
                ok, deleted_count = store.delete_comment(cid)
                if not ok:
                    raise ApiError(HTTPStatus.NOT_FOUND, "评论不存在")
                store.log_admin_action(
                    me, "delete_comment", "comment", cid,
                    f"永久删除评论 #{cid}（含关联楼中楼共 {deleted_count} 条）")
                return {"ok": True, "deletedCount": deleted_count}

        # GET /api/admin/diaries & DELETE /api/admin/diaries/<id>
        if method == "GET" and rest == ["diaries"]:
            q = (query.get("q") or [""])[0]
            return {"diaries": store.admin_list_diaries(q=q)}
        if method == "DELETE" and len(rest) == 2 and rest[0] == "diaries" and rest[1].isdigit():
            did = int(rest[1])
            if not store.delete_diary(did):
                raise ApiError(HTTPStatus.NOT_FOUND, "游记不存在")
            store.log_admin_action(me, "delete_diary", "diary", did, f"管理员删除游记 #{did}")
            return {"ok": True}

        # /api/admin/banned-words...
        if rest and rest[0] == "banned-words":
            if method == "GET" and len(rest) == 1:
                return {"words": store.list_banned_words()}
            if method == "POST" and rest == ["banned-words", "test"]:
                text = str(self._read_json().get("text", ""))
                return store.moderate_text(text, record_hits=False)
            if method == "POST" and len(rest) == 1:
                body = self._read_json()
                mode = str(body.get("mode", "block")).strip()
                category = str(body.get("category", "自定义")).strip()
                raw_words = body.get("words")
                if isinstance(raw_words, list):
                    words = [str(w) for w in raw_words]
                else:
                    single = str(body.get("word", "")).strip()
                    words = [w for w in re.split(r"[\r\n,，]+", single) if w.strip()]
                if not words:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "违禁词不能为空")
                added, items = store.add_banned_words(words, mode, category, me_name)
                store.log_admin_action(
                    me, "add_banned_word", "banned_word", ",".join(str(i["id"]) for i in items[:5]),
                    f"新增/更新 {len(items)} 个违禁词（策略={mode}，分类={category}）：{'、'.join(i['word'] for i in items[:6])}")
                return {"ok": True, "added": added, "items": items, "words": store.list_banned_words()}
            if len(rest) == 2 and rest[1].isdigit():
                wid = int(rest[1])
                if method in ("POST", "PUT"):
                    body = self._read_json()
                    ok, err = store.update_banned_word(
                        wid,
                        mode=body.get("mode"),
                        category=body.get("category"),
                        word=body.get("word"),
                    )
                    if not ok:
                        raise ApiError(HTTPStatus.BAD_REQUEST, err)
                    store.log_admin_action(me, "update_banned_word", "banned_word", wid, json.dumps(body, ensure_ascii=False))
                    return {"ok": True, "words": store.list_banned_words()}
                if method == "DELETE":
                    if not store.delete_banned_word(wid):
                        raise ApiError(HTTPStatus.NOT_FOUND, "违禁词不存在")
                    store.log_admin_action(me, "delete_banned_word", "banned_word", wid, f"删除违禁词 #{wid}")
                    return {"ok": True, "words": store.list_banned_words()}

        # GET /api/admin/logs
        if method == "GET" and rest == ["logs"]:
            limit_s = (query.get("limit") or ["100"])[0]
            limit = int(limit_s) if limit_s.isdigit() else 100
            action = (query.get("action") or [""])[0]
            return {"logs": store.list_audit_logs(limit=limit, action=action)}

        # GET /api/admin/export
        if method == "GET" and rest == ["export"]:
            store.log_admin_action(me, "export_snapshot", "system", "all", "导出平台运营数据快照")
            return {
                "exportedAt": int(time.time()),
                "dashboard": store.admin_dashboard()["summary"],
                "users": store.admin_list_users(),
                "diaries": store.admin_list_diaries(),
                "comments": store.admin_list_comments(),
                "bannedWords": store.list_banned_words(),
                "logs": store.list_audit_logs(limit=200),
            }

        raise ApiError(HTTPStatus.NOT_FOUND, "未知管理员接口：%s /api/admin/%s" % (method, "/".join(rest)))

    def _route(self, method: str, route: list[str], query: dict) -> dict:
        store = self.store

        # GET /api/health
        if method == "GET" and route == ["health"]:
            return {"ok": True, "service": "travel_system", "version": "2.1",
                    "time": int(time.time()), "stats": store.stats()}

        # GET /api/sync/version —— O(1) 轻量级实时版本号，供全部桌面端/Web端自动监听评论与用户变更
        if method == "GET" and route == ["sync", "version"]:
            return store.sync_versions()

        # GET /api/server-info —— 返回多机局域网互通接入地址与平台入口
        if method == "GET" and route == ["server-info"]:
            port = int(self.listen_port or 8710)
            lan_urls = [f"http://{ip}:{port}" for ip in _detect_lan_ips()]
            return {
                "version": "2.1",
                "port": port,
                "localUrl": f"http://127.0.0.1:{port}",
                "lanUrls": lan_urls,
                "communityPath": "/community",
                "adminPath": "/admin",
                "stats": store.stats(),
            }

        # GET /api/community/users & /api/community/users/<uid> —— 旅友广场与公开主页
        if method == "GET" and route == ["community", "users"]:
            viewer = self._auth_uid(required=False)
            q = (query.get("q") or [""])[0]
            return {"users": store.community_list_users(q=q, viewer_uid=viewer)}
        if method == "GET" and len(route) == 3 and route[:2] == ["community", "users"] and route[2].isdigit():
            viewer = self._auth_uid(required=False)
            profile = store.community_user_profile(int(route[2]), viewer_uid=viewer)
            if profile is None:
                raise ApiError(HTTPStatus.NOT_FOUND, "用户不存在或不可访问")
            return {"user": profile}

        # /api/messages* —— 旅友站内私信互通
        if route and route[0] == "messages":
            me = self._auth_uid()
            assert me is not None
            if method == "GET" and route == ["messages", "conversations"]:
                return {"conversations": store.list_conversations(me)}
            if method == "GET" and route == ["messages"]:
                peer_s = (query.get("peerUid") or ["0"])[0]
                if not peer_s.isdigit() or int(peer_s) <= 0:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "请指定有效的 peerUid")
                return {"messages": store.list_messages(me, int(peer_s))}
            if method == "POST" and route == ["messages"]:
                self._check_not_muted(me)
                body = self._read_json()
                to_uid = int(body.get("toUid") or 0)
                msg, err = store.send_message(me, to_uid, str(body.get("content", "")))
                if msg is None:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                return {"ok": True, "message": msg}

        # GET /api/banned-words（公开只读精简列表，供客户端离线/预检提示，服务端仍做权威拦截）
        if method == "GET" and route == ["banned-words"]:
            return {"words": [
                {"word": w["word"], "mode": w["mode"], "category": w["category"]}
                for w in store.list_banned_words()
            ]}

        # /api/admin/* 管理员专属命名空间
        if route and route[0] == "admin":
            return self._route_admin(method, route[1:], query)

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
            uid, err = store.authenticate(str(body.get("name", "")).strip(),
                                          str(body.get("password", "")))
            if uid is None:
                status = HTTPStatus.FORBIDDEN if "封禁" in err else HTTPStatus.UNAUTHORIZED
                raise ApiError(status, err)
            return {"uid": uid, "token": self.signer.issue(uid),
                    "user": store.user_payload(uid)}

        # GET /api/users  （演示用账号列表：只返回 uid/name/role/status 摘要）
        if method == "GET" and route == ["users"]:
            return {"users": store.list_users()}

        # POST /api/users/import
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
            assert me is not None
            # 旅友关注 / 取消关注（任意已登录用户均可关注他人）
            if method == "POST" and route[2:] == ["follow"]:
                follow_on = bool(self._read_json().get("follow", True))
                ok, err, cnt = store.set_follow(me, uid, follow_on)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                return {"ok": True, "following": follow_on, "followerCount": cnt}
            # 管理员兼容旧接口：重置口令 / 调整角色 / 删除账号 / 封禁
            if method == "POST" and route[2:] == ["reset-password"]:
                if not store.is_admin(me):
                    raise ApiError(HTTPStatus.FORBIDDEN, "需要管理员权限")
                ok, err = store.reset_password(uid, str(self._read_json().get("newPassword", "")))
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                store.log_admin_action(me, "reset_password", "user", uid, f"重置用户 {store.user_name(uid)} 口令")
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
                store.log_admin_action(me, "set_role", "user", uid, f"调整用户 {store.user_name(uid)} 角色为 {role}")
                return {"ok": True, "role": role}
            if method == "DELETE" and len(route) == 2:
                if not store.is_admin(me):
                    raise ApiError(HTTPStatus.FORBIDDEN, "需要管理员权限")
                if uid == me:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "不能删除当前登录的账号")
                target_name = store.user_name(uid)
                ok, err = store.delete_user(uid)
                if not ok:
                    raise ApiError(HTTPStatus.BAD_REQUEST, err)
                store.log_admin_action(me, "delete_user", "user", uid, f"删除用户 {target_name}")
                return {"ok": True}

            if me != uid and not store.is_admin(me):
                raise ApiError(HTTPStatus.FORBIDDEN, "只能访问自己的数据")
            if method == "GET" and len(route) == 2:
                payload = store.user_payload(uid)
                if payload is None:
                    raise ApiError(HTTPStatus.NOT_FOUND, "用户不存在")
                return {"user": payload}
            if me != uid:
                raise ApiError(HTTPStatus.FORBIDDEN, "只能修改自己的个人资料")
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
            if method == "POST" and route[2:] == ["avatar"]:
                if not self.avatar_dir:
                    raise ApiError(HTTPStatus.INTERNAL_SERVER_ERROR, "头像存储目录未初始化")
                b64 = str(self._read_json().get("pngBase64", "")).strip()
                if not b64:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "头像数据不能为空")
                try:
                    raw = base64.b64decode(b64, validate=True)
                except Exception:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "头像编码无效")
                if len(raw) > 512 * 1024 or not raw.startswith(b"\x89PNG\r\n\x1a\n"):
                    raise ApiError(HTTPStatus.BAD_REQUEST, "仅支持 512KB 以内的 PNG 头像")
                os.makedirs(self.avatar_dir, exist_ok=True)
                with open(os.path.join(self.avatar_dir, f"u{uid}.png"), "wb") as f:
                    f.write(raw)
                store.bump_rev("users")
                return {"ok": True}
            if method == "DELETE" and route[2:] == ["avatar"]:
                if self.avatar_dir:
                    p = os.path.join(self.avatar_dir, f"u{uid}.png")
                    if os.path.isfile(p):
                        os.remove(p)
                store.bump_rev("users")
                return {"ok": True}

        # GET /api/diaries
        if method == "GET" and route == ["diaries"]:
            viewer = self._auth_uid(required=False)
            return {"diaries": store.list_diaries(viewer)}

        # POST /api/diaries  （整条 upsert，受禁言与违禁词审核保护）
        if method == "POST" and route == ["diaries"]:
            uid = self._auth_uid()
            assert uid is not None
            self._check_not_muted(uid)
            body = self._read_json()
            title_mod = store.moderate_text(str(body.get("title", "")))
            if title_mod["blocked"]:
                raise ApiError(HTTPStatus.BAD_REQUEST,
                               f"游记标题包含违禁词「{'、'.join(title_mod['blockedWords'])}」，禁止发布")
            body_mod = store.moderate_text(str(body.get("content", "")))
            if body_mod["blocked"]:
                raise ApiError(HTTPStatus.BAD_REQUEST,
                               f"游记正文包含违禁词「{'、'.join(body_mod['blockedWords'])}」，禁止发布")
            body["title"] = title_mod["filteredText"]
            body["content"] = body_mod["filteredText"]
            ip_loc = str(body.get("ipLocation") or "").strip() or self._client_ip_location()
            body["ipLocation"] = ip_loc
            did = store.upsert_diary(body)
            return {"id": did, "ipLocation": ip_loc,
                    "filtered": title_mod["filtered"] or body_mod["filtered"]}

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
                uid = self._auth_uid()
                assert uid is not None
                exists, owned = store.is_diary_owner(did, uid)
                if not exists:
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在")
                is_adm = store.is_admin(uid)
                if not owned and not is_adm:
                    raise ApiError(HTTPStatus.FORBIDDEN, "仅发帖游客本人或管理员可以删除该游记")
                if not store.delete_diary(did):
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在")
                if is_adm:
                    store.log_admin_action(uid, "delete_diary", "diary", did, f"删除游记 #{did}")
                return {"ok": True}
            if method == "POST" and rest == ["view"]:
                views = store.bump_views(did)
                if views is None:
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在")
                return {"views": views}
            if method == "POST" and rest == ["rate"]:
                uid = self._auth_uid()
                assert uid is not None
                self._check_not_muted(uid)
                score = float(self._read_json().get("score", 0))
                if not (1.0 <= score <= 5.0):
                    raise ApiError(HTTPStatus.BAD_REQUEST, "评分需在 1.0-5.0 之间")
                if not store.add_rating(did, score):
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在")
                return {"ok": True}
            if method == "POST" and rest == ["comments"]:
                uid = self._auth_uid()
                assert uid is not None
                self._check_not_muted(uid)
                body = self._read_json()
                raw_content = str(body.get("content", "")).strip()
                if not raw_content:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "评论内容不能为空")
                mod = store.moderate_text(raw_content)
                if mod["blocked"]:
                    raise ApiError(
                        HTTPStatus.BAD_REQUEST,
                        f"评论包含违禁词「{'、'.join(mod['blockedWords'])}」，已被系统拦截，请修改后再发布")
                body["content"] = mod["filteredText"]
                ip_loc = self._client_ip_location()
                body["ipLocation"] = ip_loc
                if not store.add_comment(did, body, author_uid=uid):
                    raise ApiError(HTTPStatus.NOT_FOUND, "日记不存在或父评论不存在")
                return {
                    "ok": True,
                    "id": int(body.get("id", 0)),
                    "content": body["content"],
                    "ipLocation": ip_loc,
                    "filtered": mod["filtered"],
                    "maskedWords": mod["maskedWords"],
                }
            # POST /api/diaries/<id>/comments/<cid>/react
            if (method == "POST" and len(rest) == 3 and rest[0] == "comments"
                    and rest[1].isdigit() and rest[2] == "react"):
                uid = self._auth_uid()
                assert uid is not None
                cid = int(rest[1])
                kind_text = str(self._read_json().get("kind", "")).strip().lower()
                kind_map = {"like": 1, "dislike": -1, "none": 0, "cancel": 0}
                if kind_text not in kind_map:
                    raise ApiError(HTTPStatus.BAD_REQUEST, "kind 需为 like / dislike / none")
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
    parser = argparse.ArgumentParser(description="智游系统服务端（含管理员后台）")
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8710)
    parser.add_argument("--web-port", type=int, default=80,
                        help="额外监听的官网/后台 HTTP 端口（默认 80，0 表示禁用）")
    parser.add_argument("--db", default=os.path.join(base_dir, "data", "travel.db"))
    parser.add_argument("--web-dir", default=os.path.join(base_dir, "web"))
    parser.add_argument("--downloads-dir", default=os.path.join(base_dir, "downloads"))
    parser.add_argument("--admin-user", default=DEFAULT_ADMIN_USER,
                        help="默认管理员用户名（也可由环境变量 TS_ADMIN_USER 指定）")
    parser.add_argument("--admin-password", default=DEFAULT_ADMIN_PASSWORD,
                        help="默认管理员初始口令（也可由环境变量 TS_ADMIN_PASSWORD 指定）")
    args = parser.parse_args()

    secret = load_or_create_secret(os.path.join(os.path.dirname(os.path.abspath(args.db)),
                                                "secret.key"))
    Handler.store = Store(args.db, admin_user=args.admin_user, admin_password=args.admin_password)
    Handler.signer = TokenSigner(secret)
    Handler.tile_cache_dir = os.path.join(os.path.dirname(os.path.abspath(args.db)), "tiles")
    Handler.avatar_dir = os.path.join(os.path.dirname(os.path.abspath(args.db)), "avatars")
    Handler.spot_image_dir = os.path.join(os.path.dirname(os.path.abspath(args.db)), "spot_images")
    Handler.web_dir = args.web_dir
    Handler.downloads_dir = args.downloads_dir
    Handler.listen_port = args.port

    def safe_print(msg: str) -> None:
        if sys.stdout is not None:
            try:
                print(msg, flush=True)
            except OSError:
                pass

    extra_httpd = None
    if args.web_port and args.web_port != args.port:
        try:
            extra_httpd = ThreadingHTTPServer((args.host, args.web_port), Handler)
            extra_httpd.daemon_threads = True
            t = threading.Thread(target=extra_httpd.serve_forever, daemon=True)
            t.start()
            safe_print("travel_system Web listening on %s:%d" % (args.host, args.web_port))
        except OSError as exc:
            safe_print("warning: could not bind web-port %d: %s" % (args.web_port, exc))

    httpd = ThreadingHTTPServer((args.host, args.port), Handler)
    httpd.daemon_threads = True
    safe_print("travel_system API listening on %s:%d  db=%s  admin=%s"
               % (args.host, args.port, args.db, args.admin_user))
    safe_print("Admin Web Console: http://127.0.0.1:%d/admin" % args.port)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        safe_print("\nbye")
    finally:
        httpd.server_close()
        if extra_httpd is not None:
            extra_httpd.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
