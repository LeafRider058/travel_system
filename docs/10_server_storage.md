# 服务器存储与部署说明（登录 / 注册 / 画像 / 收藏 / 足迹 / 日记）

> 本文记录把「原本落本地文件」的持久化功能改为**服务器存储**的完整方案、实施步骤、
> 验证结果与回滚方式。对应代码：`server/`（服务端）与 `src/ui/remote_store.{h,cpp}`（客户端）。
>
> 生产环境：`http://47.93.87.66:8710`（阿里云 Ubuntu 24.04，systemd 托管）。

---

## 一、为什么改、改了什么

### 1.1 改造前的存储形态

| 功能 | 存储位置 | 载体 | 问题 |
| :--- | :--- | :--- | :--- |
| 账号（注册 / 登录） | `data/users/users.csv` | CSV 7 列 | 换机器即丢；多人不能共享；无并发保护 |
| 兴趣画像 / 收藏 / 足迹 | 同上（同文件同记录） | CSV 内 `|` 分隔 | 同上 |
| 日记（正文 / 标签 / 评论 / 浏览量 / 评分） | `data/diaries.tdat` | 自研二进制 v3 | 单机孤岛，无法多端共享 |
| 景点目录 459 条、路网拓扑 | `data/raw/attractions.csv` + 生成器 | CSV | **保持本地**（见 1.3） |

### 1.2 改造后的分层

```text
Qt 客户端 (travel_system.exe)
  ├── member_b_main_window  ─┐
  ├── diary_main_window     ─┼─> travel::net::RemoteStore  ──HTTP/JSON──>  47.93.87.66:8710
  └── tools/remote_check    ─┘         (src/ui/remote_store)                (server/server.py)
                                                                                  │
                                                                          SQLite 3 (travel.db)
                                                                                  │
                                                             users / user_interests / user_favorites
                                                             user_history / diaries / diary_tags
                                                             diary_media / diary_comments / meta
```

**关键设计**：核心算法库（`ts_core`、`ts_recommend_core`、`travel_diary_core`）仍然是
**纯 C++17、不依赖 Qt、不联网**。网络层只放在 UI 目标里做「搬运」——把内存里的
`UserService` / `DiaryService` 数据与服务器 JSON 互转，不参与任何排序、检索、压缩算法。
这样既守住了「自研数据结构与算法」这条课程红线，也让三套单元测试完全不需要网络。

### 1.3 为什么这些数据不上服务器

| 数据 | 去向 | 理由 |
| :--- | :--- | :--- |
| `data/raw/attractions.csv`（459 条真实景点） | **本地** | 只读静态数据，212 KB，随客户端分发；放服务器反而让每次启动都依赖网络 |
| 220 个站点的路网拓扑 | **本地** | 由 `src/storage/dataset.cpp` 确定性生成，纯计算产物，无共享需求 |
| 地图瓦片 / 图标 / 字体 | **本地** | 同上，属于资源而非用户数据 |
| 大模型 API Key | **本地**（环境变量） | 密钥绝不能进服务端库表，见 `docs/09_env_and_issues.md` |

---

## 二、服务端设计

### 2.1 技术选型与理由

| 项 | 选择 | 理由 |
| :--- | :--- | :--- |
| 数据库 | **SQLite 3**（Python 内置 `sqlite3`） | 服务器只有 2 核 1.7 GiB 内存且**未安装任何数据库服务端**。SQLite 零安装、零守护进程、单文件易备份，本场景并发（课程演示级）完全够用；上 MySQL/PostgreSQL 要额外装服务端并调内存，收益为零 |
| 服务端语言 | **Python 3.12 标准库**（`http.server` + `sqlite3` + `hmac`/`hashlib`） | 服务器已有 Python 3.12.3，无需 pip、无需 venv，单文件可审计 |
| 通信方式 | **客户端直连自建 HTTP/JSON 接口**（不直连数据库） | SQLite 是单文件，客户端直连需要共享盘或暴露文件服务，且**无法做鉴权**；HTTP API 才能校验「只能读写自己的画像/收藏/足迹」 |
| 进程托管 | **systemd**（`travel-system.service`） | 开机自启、崩溃自动重启（`Restart=always`），不引入 supervisor |
| 认证 | **HMAC-SHA256 无状态 Bearer Token**，30 天有效 | 不建会话表，重启不掉线；密钥存 `data/secret.key`（0600） |
| 口令 | 新账号 **PBKDF2-HMAC-SHA256 12 万轮**；旧账号兼容 **FNV-1a 1024 轮** | 服务端复刻了客户端的 FNV-1a 算法，12 个演示账号的原口令 `demo1234` 无需重置 |

### 2.2 表结构（`server/schema.sql`）

| 表 | 主键 | 关键列 | 说明 |
| :--- | :--- | :--- | :--- |
| `users` | `uid` AUTOINCREMENT | `name` UNIQUE、`password_hash`、`salt`、`role`、`created_at`、`updated_at` | 口令格式 `pbkdf2_sha256$轮数$盐$摘要` 或 `fnv1a1024$摘要`；`role` 取 `user`/`admin`，首个账号自动为管理员，旧库启动时 `ALTER TABLE` 补列并把 uid 最小者提升为管理员 |
| `user_interests` | (`uid`,`tag`) | — | 兴趣标签集合，`ON DELETE CASCADE` |
| `user_favorites` | (`uid`,`poi_uid`) | `created_at` | 收藏的景点 uid（对应 `attractions.csv` 行号） |
| `user_history` | (`uid`,`poi_uid`) | `visited_at` | 足迹，按 `visited_at DESC` 建索引，上限 20 条 |
| `diaries` | `id` | `title`、`author_id`、`author_name`、`destination`、`source_info`、`content`、`views`、`rating_sum`、`rating_count`、`created_at`、`compression_algo`、`original_bytes`、`compressed_bytes` | `id` 与客户端 `DiaryEntry.id` 对齐，便于迁移与回读 |
| `diary_tags` | (`diary_id`,`tag`) | — | 标签 |
| `diary_media` | `id` AUTOINCREMENT | `diary_id`、`kind`（`image`/`video`）、`path` | 媒体路径 |
| `diary_comments` | `id` AUTOINCREMENT | `diary_id`、`author`、`rating`、`content`、`source`、`date`、`parent_id` | 游客点评；`parent_id`＝0 为顶层点评，非 0 表示回复该评论（只一层楼） |
| `comment_reactions` | (`comment_id`,`uid`) | `kind`（1 赞 / -1 踩）、`created_at` | 评论点赞点踩。主键含 uid 保证**一人一票**，删除评论级联清理 |
| `meta` | `key` | `value` | 版本号等元信息 |

`schema.sql` 中同时设置 `PRAGMA journal_mode=WAL`、`PRAGMA foreign_keys=ON`，
所有子表对主表 `ON DELETE CASCADE`。

**旧库升级（赞踩与楼中楼是后加的）**：`Store.__init__` 先跑 `schema.sql`，再跑 `_migrate()`。
旧库的 `diary_comments` 没有 `parent_id`，`_migrate()` 会补一列（默认 0，即历史点评全部视为顶层），
然后再建 `idx_comments_parent`。

> 踩过的坑：最初把 `CREATE INDEX ... ON diary_comments(parent_id)` 写在 `schema.sql` 里，
> 而 `executescript` 跑在 `_migrate()` **之前**，旧库还没有这一列，直接
> `sqlite3.OperationalError: no such column: parent_id`，服务连启动都起不来。
> 索引这类依赖新列的语句必须放在「补列之后」。

### 2.3 接口清单

| 方法 | 路径 | 鉴权 | 用途 |
| :--- | :--- | :--- | :--- |
| GET | `/api/health` | 否 | 探活 + `{users, diaries, comments}` 统计 |
| POST | `/api/register` | 否 | 注册，返回 `{uid, token, user}` |
| POST | `/api/login` | 否 | 登录，返回 `{uid, token, user}` |
| GET | `/api/users` | 否 | 账号列表（仅 `uid/name/interests/favoriteCount/historyCount`，**不泄露他人收藏与足迹明细**） |
| GET | `/api/users/<uid>` | **Bearer，且 uid 必须等于自己** | 读取完整画像 |
| POST | `/api/users/<uid>/interests` | 同上 | 覆盖兴趣标签 |
| POST | `/api/users/<uid>/favorites` | 同上 | 收藏 / 取消收藏 |
| POST | `/api/users/<uid>/history` | 同上 | 记录一次浏览 |
| GET | `/api/diaries` | 否 | 全部日记（社区公开内容） |
| POST | `/api/diaries` | **Bearer** | 新建 / 整体更新一篇日记 |
| DELETE | `/api/diaries/<id>` | **Bearer** | 删除日记 |
| POST | `/api/diaries/<id>/view` | 否 | 浏览量 +1（公开计数） |
| POST | `/api/diaries/<id>/rate` | **Bearer** | 打分（1.0–5.0） |
| POST | `/api/diaries/<id>/comments` | **Bearer** | 发表点评 / 回复（带 `parentId`），返回新评论 `id` |
| POST | `/api/diaries/<id>/comments/<cid>/react` | **Bearer** | 评论点赞点踩，`{"kind":"like"|"dislike"|"none"}`，返回最新 `{likes,dislikes,myReaction}` |
| POST | `/api/users/import` | 否（迁移通道） | 批量导入旧 CSV 账号，保留原摘要 |
| POST | `/api/diaries/import` | 否（迁移通道） | 批量导入旧 `.tdat` 日记，保留原 id |

> 两个 `import` 接口是**一次性迁移通道**，只在首次部署或换机重建时使用。
> 若部署在公网长期运行，建议在迁移完成后把它们关掉或加内网白名单（见第六节「已知限制」）。

---

## 三、客户端接入方式

### 3.1 配置优先级

`travel::net::RemoteConfig::load()` 依次读取，**后者覆盖前者**：

1. 编译期默认值 `http://47.93.87.66:8710`
2. `config/server.json`（先找 exe 同级 `config/`，再找当前工作目录 `config/`）
3. 环境变量 `TS_SERVER_URL`
4. 命令行 `--server=<url>`（最高优先级）

`config/server.json` 已随仓库提交（不含密钥）：

```json
{
    "baseUrl": "http://47.93.87.66:8710",
    "enabled": true,
    "timeoutMs": 8000
}
```

用法示例：

```bash
# 连生产服务器（默认）
./build/bin/travel_system.exe --module=memberb

# 连本地调试服务器
./build/bin/travel_system.exe --module=diary --server=http://127.0.0.1:8799

# 强制走纯本地模式（断网演示）
TS_SERVER_URL= ./build/bin/travel_system.exe --module=diary --server=http://127.0.0.1:9
```

> `enabled: false` 现在是**真开关**：`RemoteStore::probe()` 会在发请求前短路上报「已按配置关闭联网」，
> 界面随即回退本地归档，不再需要「指向一个死端口」这种绕法。
> （此前该字段只被读进 `RemoteConfig` 却无人使用，属于死配置，已修。）

### 3.2 离线优先（不破坏原有行为）

- **启动时**：先 `probe()` 健康检查。通了就用服务器数据覆盖内存视图；不通就在状态栏标注
  「本地文件存储（服务器不可用：…）」并继续用 `data/users/users.csv` / `data/diaries.tdat`。
- **写入时**：先改内存，再尽力同步服务器；同步失败只在状态栏提示，**不阻塞界面**。
- **本地快照始终写一份**：服务器模式下 `data/users/users.csv` 与 `data/diaries.tdat`
  仍会更新，作为断网时的兜底副本。
- 因此 `--module=`、`--demo`、`--shot`、`--shot-dir` 等既有参数行为**完全不变**。

### 3.3 改动文件清单

| 文件 | 类型 | 说明 |
| :--- | :--- | :--- |
| `server/server.py` | 新增 | 服务端本体（HTTP + SQLite + Token），约 620 行 |
| `server/schema.sql` | 新增 | 建表脚本（WAL、外键、级联删除） |
| `server/travel-system.service` | 新增 | systemd 单元（开机自启、崩溃重启） |
| `server/deploy.sh` | 新增 | 一键部署脚本（上传 + 安装 + 重启 + 自检） |
| `src/ui/remote_store.h` | 新增 | `RemoteConfig` / `RemoteStore` / `RemoteUserInfo` 声明 |
| `src/ui/remote_store.cpp` | 新增 | HTTP 同步请求 + JSON 编解码 + 配置读写 |
| `tools/remote_check.cpp` | 新增 | 端到端自检工具（与 GUI 走同一份 `RemoteStore` 代码） |
| `config/server.json` | 新增 | 服务器地址配置（无密钥） |
| `src/ui/member_b_main_window.{h,cpp}` | 修改 | 注册 / 登录 / 画像 / 收藏 / 足迹改走服务器，保留 CSV 回退 |
| `src/ui/diary_main_window.{h,cpp}` | 修改 | 日记读取 / 发布 / 点评 / 评分 / 浏览计数改走服务器，保留 `.tdat` 回退 |
| `include/ui/diary_main_window.h` | 修改 | 新增 `remote_` / `remoteReady_` / `selectedUserId_` 等成员 |
| `src/services/user_service.{h,cpp}` | 修改 | 新增 `upsertProfile()`：用服务器数据重建内存用户，且**不需要口令**（校验在服务端） |
| `src/services/diary_service.{h,cpp}` | 修改 | 新增 `clear()`：服务器数据整体替换内存库时使用 |
| `src/ui/main.cpp` | 修改 | 新增 `--server=<url>`，解析后立即写入全局覆盖 |
| `CMakeLists.txt` | 修改 | GUI 目标加入 `remote_store.cpp`；新增 `remote_check` 目标 |
| `docs/10_server_storage.md` | 新增 | 本文 |
| `README.md` / `README.en.md` | 修改 | 技术栈、目录结构、运行方式、进度表同步 |

---

## 四、部署步骤（已在 47.93.87.66 实机执行）

### 4.1 部署前核查到的环境

| 项 | 实测值 |
| :--- | :--- |
| 系统 | Ubuntu 24.04.5 LTS，内核 6.8.0-147-generic，x86_64 |
| 资源 | 2 核 CPU，1.7 GiB 内存（无 swap），磁盘 40 GB 用 3.1 GB |
| 已监听端口 | 22(sshd)、53(本地)、41629(本地)、**21115–21119（RustDesk 中继，未触碰）** |
| 数据库 | **无任何数据库服务端**（mysqld/postgres/redis 均不存在，只有 libsqlite3 运行时库） |
| Web 运行时 | 无 nginx / apache / php / node / java / go；只有 Python 3.12.3 |
| 防火墙 | `ufw` inactive；iptables INPUT 默认 ACCEPT，故 8710 无需额外放行 |
| 磁盘占用点 | `/opt/` 原有 alibabacloud / aegis 目录，**未改动** |

### 4.2 安装与启动命令

仓库里已经准备了三个可直接复用的文件：`server/deploy.sh`（一键部署脚本）、
`server/travel-system.service`（systemd 单元）、`server/schema.sql`（建表脚本）。

**推荐：一键部署**

```bash
# 有 SSH 密钥时
./server/deploy.sh

# 只能口令登录时（需先安装 sshpass）
SSHPASS='服务器口令' ./server/deploy.sh

# 换一台机器 / 只同步不重启
SSH_HOST=1.2.3.4 ./server/deploy.sh
./server/deploy.sh --no-restart
```

脚本只做四件事：建目录 → 上传 `server.py` / `schema.sql` / 单元文件 →
首次时 `enable --now`（之后只 `restart`）→ `curl /api/health` 自检。
**不会碰 `data/travel.db`，也不会动服务器上其它服务。**

**手动步骤（等价命令）**

```bash
# 1. 上传（在本地执行，等价于 scp）
scp server/server.py server/schema.sql root@47.93.87.66:/opt/travel_system/

# 2. 服务器上建目录与数据目录
ssh root@47.93.87.66
mkdir -p /opt/travel_system/data && chmod 700 /opt/travel_system/data

# 3. 安装 systemd 单元（文件内容见 server/travel-system.service）
cp /path/to/travel-system.service /etc/systemd/system/travel-system.service

# 4. 启动并设为开机自启
systemctl daemon-reload
systemctl enable --now travel-system.service
systemctl status travel-system.service --no-pager

# 5. 公网可达性验证
curl -s http://47.93.87.66:8710/api/health
```

实际输出摘要：

```text
● travel-system.service - Travel System storage API (SQLite)
     Active: active (running) since Sat 2026-12-05 11:12:51 CST
   Main PID: 103175 (python3)
     Memory: 12.0M
   NRestarts: 0

{"ok": true, "service": "travel_system", "version": "1.0",
 "time": 1796440812, "stats": {"users": 14, "diaries": 30, "comments": 62}}
```

### 4.3 数据迁移

```bash
# 账号：本地读 data/users/users.csv（跳过 # 注释行）→ POST /api/users/import
#   字段名必须是驼峰 passwordHash / passwordSalt，返回 {"imported": 12}
#   随后用 xiaoyu / demo1234 登录验证 → 200，证明旧摘要兼容

# 日记：客户端首次连服务器时，若服务器库为空则自动
#   读本地 data/diaries.tdat → POST /api/diaries/import → 重新 GET /api/diaries
#   迁移后 stats 由 {"users":12,"diaries":0} 变为 {"users":12,"diaries":30,"comments":62}
```

---

## 五、验证结果

### 5.1 编译与回归

| 项 | 命令 | 结果 |
| :--- | :--- | :--- |
| 构建 | `cmake --build build` | 成功，含 `remote_check` 与 windeployqt 部署 |
| 成员 A 测试 | `ts_tests.exe` | `=== result: 90 passed, 0 failed ===` |
| 成员 B 测试 | `test_member_b.exe` | `=== 汇总：通过 3255 项，失败 0 项 ===` |
| 成员 C 测试 | `test_member_c.exe` | Huffman 72.3% / LZ77 6.2%，`校验=PASS` |

> 三套测试**均不联网**：`RemoteStore` 只存在于 UI 目标，核心库与测试目标没有依赖它。

### 5.2 验收①：无本地 `data/` 也能用服务器账号登录

在一个只放了 `build/bin/*`、`config/server.json`、`data/raw/attractions.csv`，
**没有 `data/users/`、没有 `data/diaries.tdat`** 的干净目录里启动：

```bash
./travel_system.exe --module=diary --shot diary_shot.png
# 结果：exit=0；界面显示「服务器存储」徽标、左侧 30 篇真实游记完整渲染

./travel_system.exe --module=memberb --demo --shot-dir shotb
# 结果：exit=0；账号列表 13 行（12 个演示账号 + 自检账号）、
#       徽标「已登录：xiaoyu」、兴趣「山/湖泊」、收藏 2 / 历史 4 全部来自服务器
```

### 5.3 验收②：新注册账号与日记重启后可读回

```text
# 第一次进程
=== 服务器自检 ===
服务器：http://47.93.87.66:8710
OK    健康检查通过
OK    注册新账号 selfcheck_1796440812，uid=14
OK    兴趣画像往返一致（2 个标签）
OK    日记已写入服务器，id=32
OK    日记往返一致（正文 600 字节，服务器共 32 篇）
OK    用户列表可见（共 14 个账号）
OK    服务器统计：用户 14，日记 32
=== 自检全部通过 ===

# 第二次进程（模拟客户端重启，只凭账号口令）
OK    登录既有账号 selfcheck_1796440812，uid=14
OK    兴趣画像往返一致（2 个标签）
OK    日记往返一致（正文 600 字节，服务器共 33 篇）
=== 自检全部通过 ===
```

（自检产生的测试账号与测试日记在验证后已清理，服务器恢复为
`{"users": 12, "diaries": 30, "comments": 62}`，即 12 个真实演示账号 + 30 篇真实游记。）

### 5.4 令牌编码健壮性（修复一个真实缺陷）

自检工具最初偶发 `401 未登录或登录已过期`（约每 3 次失败 1 次），定位为**服务端令牌
编码缺陷**而非客户端问题：

- `TokenSigner.issue()` 用 `payload + b"." + mac` 拼接后 base64url 编码，其中 `mac` 是
  32 字节**原始二进制**，约有 `1 - (255/256)^32 ≈ 11.8%` 的概率自身包含 `0x2E`（`.`）。
- `verify()` 原用 `raw.rsplit(b".", 1)` 从**最后一个**点切分，一旦 MAC 含点就会切错，
  MAC 比对失败 → 令牌被判定无效。
- 修复：改为 `raw.split(b".", 1)`（从第一个点切分）。`payload` 是 ASCII 的 `uid:exp`，
  按定义不含点，因此首次切分必然正确。

服务器上 2000 次模拟复现：修复前 `verify_failures=240`（恰等于 `mac_contains_dot=240`）；
修复后 5000 次模拟 `failures=0`；客户端 `remote_check` 连续 8 次全部通过。

### 5.5 验收③：离线回退

```bash
./travel_system.exe --module=diary --server=http://127.0.0.1:9
# 结果：exit=0，界面正常出 30 篇（本地 .tdat 兜底），
#       状态栏提示「本地文件存储（服务器不可用：…）」
```

---

## 六、回滚方式

### 6.1 客户端回滚到纯本地（最快，零风险）

不需要重新编译，任一方式即可：

```bash
# 方式 A：指向一个不存在的端口，程序自动走本地文件
./build/bin/travel_system.exe --module=diary --server=http://127.0.0.1:9

# 方式 B：环境变量
TS_SERVER_URL=http://127.0.0.1:9 ./build/bin/travel_system.exe

# 方式 C：改 config/server.json
{ "baseUrl": "http://127.0.0.1:9", "enabled": false, "timeoutMs": 2000 }
```

本地 `data/users/users.csv` 与 `data/diaries.tdat` 在服务器模式下**一直保持同步写入**，
所以切回本地后数据是完整的。

### 6.2 服务端回滚

```bash
# 停服务并取消开机自启（保留数据文件，可随时再启动）
systemctl stop travel-system.service
systemctl disable travel-system.service

# 备份数据库再动手（务必先备份）
cp /opt/travel_system/data/travel.db /opt/travel_system/data/travel.db.bak.$(date +%F)

# 彻底移除（确认不再需要后）
rm -f /etc/systemd/system/travel-system.service
systemctl daemon-reload
rm -rf /opt/travel_system
```

### 6.3 代码回滚

本次改造集中在少数文件，用 git 回退即可：

```bash
git revert <本次提交哈希>     # 生成一个反向提交，保留历史
# 或
git checkout <改造前的提交> -- src/ui/member_b_main_window.cpp \
                               src/ui/diary_main_window.cpp \
                               src/ui/main.cpp \
                               src/services/user_service.cpp \
                               src/services/diary_service.cpp \
                               include/ui/diary_main_window.h \
                               CMakeLists.txt
```

---

## 七、已知限制

1. **明文 HTTP**：当前是 `http://`，口令与令牌在公网以明文传输。课程演示可接受；
   生产环境应加 HTTPS（Nginx + 证书，或 Caddy 自动签发），服务端代码无需改动。
2. **`import` 接口无鉴权**：`/api/users/import` 与 `/api/diaries/import` 是为迁移开的
   一次性通道。长期公网运行时建议迁移后加内网白名单或直接注释掉这两条路由。
3. **单机 SQLite**：`WAL` 模式下适合「少量用户 + 读多写少」。若后续要多人高并发，
   再换 PostgreSQL（表结构与接口可保持不变，只需替换 `Store` 的实现）。
4. **自检账号会留在服务器**：`remote_check` 每次生成 `selfcheck_<时间戳>` 账号与一篇
   同名日记，验证后应清理。清理 SQL（先备份 `travel.db`）：

   ```sql
   DELETE FROM diaries WHERE author_name LIKE 'selfcheck_%';
   DELETE FROM users   WHERE name LIKE 'selfcheck_%' OR name LIKE 'regprobe%';
   ```
5. **Windows 中文回显乱码**：在 cmd 里 `curl` 看中文 JSON 会显示 `????`，是终端编码问题，
   SQLite 内始终是 UTF-8，客户端界面显示正常。

---

## 八、日常运维命令

```bash
# 服务状态 / 日志
systemctl status travel-system.service --no-pager
tail -n 100 /var/log/travel_system.log
journalctl -u travel-system -n 100 --no-pager

# 数据备份（建议每天一次 cron）
cp /opt/travel_system/data/travel.db /opt/backup/travel.db.$(date +%F)

# 手工体检
curl -s http://47.93.87.66:8710/api/health

# 客户端自检（本地执行，走与 GUI 相同的 RemoteStore 代码路径）
./build/bin/remote_check.exe --server=http://47.93.87.66:8710
```
