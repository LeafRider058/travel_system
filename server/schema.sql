-- server/schema.sql
-- 智游系统服务端数据库结构（SQLite 3）
--
-- 设计原则：
--   1. 只存「需要跨设备、跨会话共享」的业务数据：账号、画像、收藏、足迹、日记与评论。
--   2. 静态演示数据（459 条景点目录、路网拓扑、地图瓦片）体积大、只读、
--      随客户端一起分发，放在客户端本地 data/ 下，不进数据库。
--   3. 所有时间戳统一为 Unix 秒（INTEGER）。

PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;

-- ---------------------------------------------------------------------------
-- 账号
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS users (
    uid            INTEGER PRIMARY KEY AUTOINCREMENT,
    name           TEXT    NOT NULL UNIQUE,
    password_hash  TEXT    NOT NULL,          -- pbkdf2_sha256$迭代次数$盐$摘要
    salt           TEXT    NOT NULL,
    role           TEXT    NOT NULL DEFAULT 'user',  -- user / admin（旧库由 Store 自动补列）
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
    id              INTEGER PRIMARY KEY,       -- 与客户端 DiaryEntry.id 对齐
    title           TEXT    NOT NULL,
    author_id       TEXT    NOT NULL DEFAULT '',
    author_name     TEXT    NOT NULL DEFAULT '',
    destination     TEXT    NOT NULL DEFAULT '',
    source_info     TEXT    NOT NULL DEFAULT '',
    content         TEXT    NOT NULL DEFAULT '',
    views           INTEGER NOT NULL DEFAULT 0,
    rating_sum      REAL    NOT NULL DEFAULT 0,
    rating_count    INTEGER NOT NULL DEFAULT 0,
    created_at      INTEGER NOT NULL DEFAULT 0,
    compression_algo INTEGER NOT NULL DEFAULT 1,
    original_bytes  INTEGER NOT NULL DEFAULT 0,
    compressed_bytes INTEGER NOT NULL DEFAULT 0,
    updated_at      INTEGER NOT NULL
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
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    diary_id   INTEGER NOT NULL REFERENCES diaries(id) ON DELETE CASCADE,
    author     TEXT    NOT NULL DEFAULT '',
    rating     REAL    NOT NULL DEFAULT 5.0,
    content    TEXT    NOT NULL DEFAULT '',
    source     TEXT    NOT NULL DEFAULT '',
    date       TEXT    NOT NULL DEFAULT '',
    created_at INTEGER NOT NULL,
    -- 0 = 顶层点评；非 0 = 回复 diagry_comments.id（楼中楼，只一层）
    parent_id  INTEGER NOT NULL DEFAULT 0
);

CREATE INDEX IF NOT EXISTS idx_comments_diary ON diary_comments(diary_id);
-- 注意：parent_id 的索引不写在这里。本脚本在 _migrate() 之前执行，而旧库的
-- diary_comments 还没有 parent_id 列——把索引写在这会让整个建库脚本报
-- "no such column: parent_id"，服务直接起不来。该索引在 server.py::_migrate()
-- 里补完列之后再创建。

-- 评论点赞 / 点踩：一人一票，赞踩互斥。
-- 单独建表而不是在 diary_comments 上累加计数，是为了能判重、能取消、
-- 也才能在返回数据时算出「当前登录用户投过什么票」。
CREATE TABLE IF NOT EXISTS comment_reactions (
    comment_id INTEGER NOT NULL REFERENCES diary_comments(id) ON DELETE CASCADE,
    uid        INTEGER NOT NULL REFERENCES users(uid) ON DELETE CASCADE,
    kind       INTEGER NOT NULL,           -- 1 = 赞，-1 = 踩
    created_at INTEGER NOT NULL,
    PRIMARY KEY (comment_id, uid)
);

-- ---------------------------------------------------------------------------
-- 元数据（服务端版本、最后迁移时间等）
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS meta (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
