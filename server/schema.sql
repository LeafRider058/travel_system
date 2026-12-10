-- server/schema.sql
-- 智游系统服务端数据库结构（SQLite 3）
--
-- 设计原则：
--   1. 只存「需要跨设备、跨会话共享」的业务数据：账号、画像、收藏、足迹、日记、评论、违禁词与审计日志。
--   2. 静态演示数据（459 条景点目录、路网拓扑、地图瓦片）体积大、只读、
--      随客户端一起分发，放在客户端本地 data/ 下，不进数据库。
--   3. 所有时间戳统一为 Unix 秒（INTEGER）。
--   4. 任何新增列的索引均放到 server.py::_migrate() 补齐列之后再创建，确保旧库平滑升级。

PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;

-- ---------------------------------------------------------------------------
-- 账号（含角色、封禁 / 禁言状态与最近登录时间）
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS users (
    uid            INTEGER PRIMARY KEY AUTOINCREMENT,
    name           TEXT    NOT NULL UNIQUE,
    password_hash  TEXT    NOT NULL,          -- pbkdf2_sha256$迭代次数$盐$摘要
    salt           TEXT    NOT NULL,
    role           TEXT    NOT NULL DEFAULT 'user',    -- user / admin
    status         TEXT    NOT NULL DEFAULT 'active',  -- active / muted(禁言) / banned(封禁)
    ban_reason     TEXT    NOT NULL DEFAULT '',
    ban_until      INTEGER NOT NULL DEFAULT 0,         -- 0 = 永久（仅当 status != active 时生效）
    last_login_at  INTEGER NOT NULL DEFAULT 0,
    created_at     INTEGER NOT NULL,
    updated_at     INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_users_name ON users(name);

-- 兴趣画像（多值，独立成表便于按标签统计）
CREATE TABLE IF NOT EXISTS user_interests (
    uid  INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    tag  TEXT    NOT NULL,
    PRIMARY KEY (uid, tag)
);

-- 收藏的景点（poi_uid 对应客户端 attractions.csv 的 uid）
CREATE TABLE IF NOT EXISTS user_favorites (
    uid       INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    poi_uid   INTEGER NOT NULL,
    created_at INTEGER NOT NULL,
    PRIMARY KEY (uid, poi_uid)
);

-- 浏览足迹（保留最近 20 条，由服务端裁剪）
CREATE TABLE IF NOT EXISTS user_history (
    uid        INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    poi_uid    INTEGER NOT NULL,
    visited_at INTEGER NOT NULL,
    PRIMARY KEY (uid, poi_uid)
);

CREATE INDEX IF NOT EXISTS idx_history_uid_time ON user_history(uid, visited_at DESC);

-- ---------------------------------------------------------------------------
-- 日记
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS diaries (
    id               INTEGER PRIMARY KEY,       -- 与客户端 DiaryEntry.id 对齐
    title            TEXT    NOT NULL,
    author_id        TEXT    NOT NULL DEFAULT '',
    author_name      TEXT    NOT NULL DEFAULT '',
    destination      TEXT    NOT NULL DEFAULT '',
    source_info      TEXT    NOT NULL DEFAULT '',
    content          TEXT    NOT NULL DEFAULT '',
    views            INTEGER NOT NULL DEFAULT 0,
    rating_sum       REAL    NOT NULL DEFAULT 0,
    rating_count     INTEGER NOT NULL DEFAULT 0,
    created_at       INTEGER NOT NULL DEFAULT 0,
    compression_algo INTEGER NOT NULL DEFAULT 1,
    original_bytes   INTEGER NOT NULL DEFAULT 0,
    compressed_bytes INTEGER NOT NULL DEFAULT 0,
    ip_location      TEXT    NOT NULL DEFAULT '',
    updated_at       INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_diaries_destination ON diaries(destination);
CREATE INDEX IF NOT EXISTS idx_diaries_created ON diaries(created_at DESC);

CREATE TABLE IF NOT EXISTS diary_tags (
    diary_id INTEGER NOT NULL REFERENCES diaries(id) ON DELETE CASCADE,
    tag      TEXT    NOT NULL,
    PRIMARY KEY (diary_id, tag)
);

CREATE TABLE IF NOT EXISTS diary_media (
    id       INTEGER PRIMARY KEY AUTOINCREMENT,
    diary_id INTEGER NOT NULL REFERENCES diaries(id) ON DELETE CASCADE,
    kind     TEXT    NOT NULL,                -- 'image' | 'video'
    path     TEXT    NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_media_diary ON diary_media(diary_id);

CREATE TABLE IF NOT EXISTS diary_comments (
    id                INTEGER PRIMARY KEY AUTOINCREMENT,
    diary_id          INTEGER NOT NULL REFERENCES diaries(id) ON DELETE CASCADE,
    author            TEXT    NOT NULL DEFAULT '',
    author_uid        INTEGER NOT NULL DEFAULT 0,
    rating            REAL    NOT NULL DEFAULT 5.0,
    content           TEXT    NOT NULL DEFAULT '',
    source            TEXT    NOT NULL DEFAULT '',
    date              TEXT    NOT NULL DEFAULT '',
    created_at        INTEGER NOT NULL,
    parent_id         INTEGER NOT NULL DEFAULT 0,      -- 0 = 顶层点评；非 0 = 楼中楼回复
    status            TEXT    NOT NULL DEFAULT 'normal', -- normal / hidden(管理员封禁屏蔽)
    moderation_reason TEXT    NOT NULL DEFAULT '',
    moderated_by      TEXT    NOT NULL DEFAULT '',
    moderated_at      INTEGER NOT NULL DEFAULT 0,
    ip_location       TEXT    NOT NULL DEFAULT ''
);

CREATE INDEX IF NOT EXISTS idx_comments_diary ON diary_comments(diary_id);
-- 注意：parent_id / status 的索引放在 server.py::_migrate() 补齐列之后再创建。

-- 评论点赞 / 点踩：一人一票，赞踩互斥。
CREATE TABLE IF NOT EXISTS comment_reactions (
    comment_id INTEGER NOT NULL REFERENCES diary_comments(id) ON DELETE CASCADE,
    uid        INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    kind       INTEGER NOT NULL,           -- 1 = 赞，-1 = 踩
    created_at INTEGER NOT NULL,
    PRIMARY KEY (comment_id, uid)
);

-- ---------------------------------------------------------------------------
-- 评论区违禁词库（管理员可增删改，支持拦截禁止发布 / 自动星号替换）
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS banned_words (
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    word       TEXT    NOT NULL UNIQUE,
    mode       TEXT    NOT NULL DEFAULT 'block',   -- block(拦截禁发) / mask(替换为 ***)
    category   TEXT    NOT NULL DEFAULT '自定义',
    hit_count  INTEGER NOT NULL DEFAULT 0,
    created_by TEXT    NOT NULL DEFAULT 'system',
    created_at INTEGER NOT NULL
);

-- ---------------------------------------------------------------------------
-- 管理员操作审计日志
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS admin_audit_logs (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    admin_uid   INTEGER NOT NULL DEFAULT 0,
    admin_name  TEXT    NOT NULL DEFAULT '',
    action      TEXT    NOT NULL,
    target_type TEXT    NOT NULL DEFAULT '',
    target_id   TEXT    NOT NULL DEFAULT '',
    detail      TEXT    NOT NULL DEFAULT '',
    created_at  INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_audit_created ON admin_audit_logs(created_at DESC);

-- ---------------------------------------------------------------------------
-- 旅友关注关系（用户互通：关注 / 粉丝）
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS user_follows (
    follower_uid INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    followee_uid INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    created_at   INTEGER NOT NULL,
    PRIMARY KEY (follower_uid, followee_uid)
);

CREATE INDEX IF NOT EXISTS idx_follows_followee ON user_follows(followee_uid);

-- ---------------------------------------------------------------------------
-- 站内私信 / 旅友实时留言（受违禁词、禁言与封禁约束）
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS user_messages (
    id           INTEGER PRIMARY KEY AUTOINCREMENT,
    sender_uid   INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    receiver_uid INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    content      TEXT    NOT NULL,
    is_read      INTEGER NOT NULL DEFAULT 0,
    created_at   INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_messages_pair ON user_messages(sender_uid, receiver_uid, id);
CREATE INDEX IF NOT EXISTS idx_messages_receiver ON user_messages(receiver_uid, is_read);

-- ---------------------------------------------------------------------------
-- 元数据（服务端版本、最后迁移时间等）
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS meta (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
