# 管理员模式前后端说明（Web 管理后台 + Qt 桌面端控制台 + 后端治理 API）

> 本文记录「智游 · 个性化旅游系统」全栈管理员模式的设计与使用方式。
> 管理员输入特定账号密码通过权限校验后，可在 **独立 Web 管理后台（`/admin`）** 或 **Qt 桌面端原生管理控制台** 进入管理员模式，统一完成全站用户数据读取、账号封禁/禁言、评论封禁屏蔽/删除、评论区违禁词配置与审计追溯。

---

## 一、默认管理员账号与启动方式

### 1.1 启动后端服务（同时提供 REST API 与独立 Web 管理后台）

```bash
python3 server/server.py --host 0.0.0.0 --port 8710 --db server/data/travel.db
```

- **默认管理员账号**：`admin`
- **默认管理员密码**：`admin123456`
- **自定义管理员账号与口令**：支持启动参数或环境变量覆盖，首次启动自动写入 SQLite（PBKDF2-HMAC-SHA256 12 万轮加盐摘要，无明文存储）：
  - 命令行：`--admin-user <用户名> --admin-password <密码>`
  - 环境变量：`TS_ADMIN_USER` / `TS_ADMIN_PASSWORD`

### 1.2 双端独立工作台与清晰边界（v2.2）

系统对 **用户端** 与 **管理员端** 实行彻底的入口与工作区隔离，互不混杂：

1. **桌面端登录门三分流（`AuthPage`）**：
   - `👤 用户登录` / `✨ 注册账号`：纯用户端通道（仅含演示账号一键填充与服务器切换，不混入管理后台入口）；普通用户登录后进入纯净的 **用户端工作台（`智游 · TravelAI`）**，侧栏只展示 7 个面向旅友的核心功能，完全隐藏任何管理员菜单；
   - `🛡 管理员入口`（`--auth=admin`）：独立管理员专属认证通道（紫色主题），若误用普通用户账号尝试登录将被立即拦截；也提供「🌐 在浏览器打开独立 Web 管理后台 (`/admin`)」快捷按钮；
   - 管理员验证通过后**自动进入独立管理员工作台（`智游 · Admin`）**：
     - 侧栏整体切换为专属 **4 大治理模块导航**（`👥 用户数据与封禁`、`💬 评论审核与删除`、`🚫 评论区违禁词`、`📜 操作审计日志`）以及 `👁 预览用户端视图`、`🌐 打开 Web 管理后台`、`🚪 退出管理员模式`；
     - 管理员点击「预览用户端视图」时，主内容区顶部会固定展示深紫色返回横幅（`🛡 当前正以管理员身份预览用户端视图 · [返回管理员控制台 →]`），既可体验真实前台又随时一键回到后台；普通用户永远不可见该横幅。
2. **个人中心彻底去后台化（`PersonalCenterPage`）**：移除历史遗留的「用户管理」旧表格，个人中心纯粹承担用户资料、兴趣画像、收藏足迹与系统偏好设置，全部用户治理统一收口到管理员工作台与 `/admin`。
3. **独立 Web 双端分离**：
   - **Web 用户端（`/community`）**：面向旅友的纯社区前端（游记、实时评论、旅友广场、关注、私信），顶部栏不再暴露「管理后台」链接；
   - **Web 管理员端（`/admin`）**：独立管理员登录门与运营控制台（普通用户登录返回 HTTP 403），侧栏底部提供「👁 用户社区」新标签页预览入口；
   - 官网首页（`/`）清晰区分「👤 Web 用户端」与「🛡 Web 管理员端」两个独立入口。

---

## 二、数据库表与升级策略（`server/schema.sql` & `server/server.py`）

- `users` 新增治理字段：`status`（`active` / `muted` / `banned`）、`ban_reason`、`ban_until`（0 为永久，否则为到期 Unix 时间戳，到期自动解封）、`last_login_at`。
- `diary_comments` 新增审核字段：`author_uid`、`status`（`normal` / `hidden`）、`moderation_reason`、`moderated_by`、`moderated_at`。
- 新增 `banned_words` 表：记录评论区违禁词、`mode`（`block` 禁止发布 / `mask` 自动替换为 `***`）、`category`、`hit_count`、`created_by`、`created_at`（首次初始化预置 8 条常见广告/诈骗示范违禁词）。
- 新增 `admin_audit_logs` 表：完整记录管理员登录、封禁/禁言/解封、评论屏蔽/恢复/删除、违禁词增删改、数据导出等操作日志。
- 旧库启动时由 `Store._migrate()` 自动 `ALTER TABLE` 补齐缺失列并建索引，兼容既有 SQLite 数据零破坏升级。

---

## 三、管理员专属后端 API（`/api/admin/*`）

除 `/api/admin/login` 外，其余接口均强制校验 Bearer Token 且 `role == 'admin'`，普通用户访问一律返回 `HTTP 403`：

| 方法 | 路径 | 功能 |
| :--- | :--- | :--- |
| POST | `/api/admin/login` | 管理员专属登录（严格校验 `role == 'admin'`） |
| GET | `/api/admin/me` | 校验当前管理员会话 |
| GET | `/api/admin/dashboard` | 全站运营概览（用户/封禁/禁言/游记/评论/屏蔽/违禁词命中/高频违禁词/近期日志） |
| GET | `/api/admin/users` | 搜索与筛选全站用户（`?q=&status=&role=`） |
| GET | `/api/admin/users/<uid>` | **深度读取任意用户完整数据**（基本资料、兴趣标签、收藏列表、浏览足迹、全部游记、全部评论） |
| POST | `/api/admin/users/<uid>/ban` | **封禁 / 禁言 / 解封账号**（支持永久或按小时限时；封禁立即令已有 Token 与重新登录失效，禁言拦截发评/发游记） |
| POST | `/api/admin/users/<uid>/role` | 提升管理员 / 降级普通用户（保护至少保留一名管理员） |
| POST | `/api/admin/users/<uid>/reset-password` | 重置任意用户密码 |
| DELETE | `/api/admin/users/<uid>` | 永久删除账号 |
| GET | `/api/admin/comments` | 搜索与筛选全站评论（管理员可见原文及命中违禁词标记） |
| POST | `/api/admin/comments/<cid>/status` | **封禁屏蔽（`hidden`）或恢复展示（`normal`）评论**；屏蔽后前台自动显示占位提示 |
| DELETE | `/api/admin/comments/<cid>` | **彻底删除评论及其楼中楼回复与赞踩** |
| POST | `/api/admin/comments/scan` | **全站存量评论违禁词扫描**（`preview` 预览 / `hide` 批量屏蔽 / `mask` 批量打码） |
| GET / POST | `/api/admin/banned-words` | 查看 / 批量新增评论区违禁词 |
| PUT / DELETE | `/api/admin/banned-words/<wid>` | 切换拦截/打码策略、修改分类或删除违禁词 |
| POST | `/api/admin/banned-words/test` | 违禁词引擎实时检测模拟器（支持忽略大小写与插空格/零宽字符绕过） |
| GET / DELETE | `/api/admin/diaries` / `/api/admin/diaries/<id>` | 全站游记列表检索与删除 |
| GET | `/api/admin/logs` | 管理员操作审计日志查询 |
| GET | `/api/admin/export` | 一键导出平台运营数据 JSON 快照 |

---

## 四、实时评论同步与多端用户互通平台（v2.1）

1. **实时评论状态刷新（`/api/sync/version`）**：
   - 服务端维护轻量级内存版本号 `{usersRev, diariesRev, commentsRev, bannedWordsRev, messagesRev}`，管理员在桌面端或 Web 后台执行删除评论、屏蔽/恢复评论、封禁用户，或其他用户发布游记/评论/点赞/私信时立即自增。
   - 桌面端游记社区、管理后台与 Web 社区（`/community`）、Web 后台（`/admin`）均以 2.5~3 秒异步心跳监听版本号，一旦变化即原地实时刷新当前游记的评论状态并保持滚动位置，同一桌面窗口内删评更通过信号 0ms 瞬时刷新。
2. **云端优先多用户互通平台（阿里云 `47.93.87.66:8710` + Web `/community` + `/admin`）**：
   - `config/server.json` 默认直连已升级至 v2.1 的云端共享服务器 `http://47.93.87.66:8710`（`enabled: true`），所有人在任意电脑或手机上的新注册用户、收藏、足迹、游记、评论、关注与私信均实时写入同一云端库，不再困于本机 `127.0.0.1` 或本地单机 CSV/TDAT；
   - 新增桌面端 **「🌐 旅友广场」**（`src/ui/community_hub_page.{h,cpp}`）与独立 **Web 旅友社区平台（`http://47.93.87.66:8710/community`）**、**Web 管理后台（`http://47.93.87.66:8710/admin`）**，支持真实旅友名录检索、公开主页查看、互相关注（`user_follows`）、站内私信实时聊天（`user_messages`，受禁言与违禁词规则保护）；
   - 登录页与旅友广场均提供 **「⚙ 切换服务器」**，支持在云端主机、局域网主机或本机调试后端之间自由切换；页面首次刷新即锚定 `/api/sync/version`，消除刚打开页面前 3 秒的同步盲窗。

---

## 五、测试与验收结果

1. **全栈后端与平台互通自动化测试（`tests/test_admin_backend.py`）**：**10/10** 场景全部通过（Web 管理后台与社区资源可达、管理员登录鉴权、演示账号兼容与 403 越权拦截、深度读取用户数据、账号封禁/禁言/解封、违禁词防绕过拦截与打码、评论屏蔽/恢复/全站扫描/级联删除、审计日志与数据导出、`/api/sync/version` 实时版本号递增、旅友广场/关注/站内私信互通）。
2. **核心 C++ 与 UI 单元测试（`ctest`）**：**7/7 (100% PASS)**。
3. **桌面端双模式实景截图验收**：覆盖「用户登录页 / 管理员登录页（`--auth=admin`）/ 独立管理员工作台（`--login=admin:admin123456` 自动直达）/ 纯净用户端工作台（`--login=xiaoyu:demo1234`）/ 纯净个人中心（`--page=5`）/ 管理员预览用户端顶部返回横幅（`--login=admin:admin123456 --page=0`）」共 6 个状态，双端视觉与权限边界完全清晰。
