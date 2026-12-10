### 相关的Issue

新增全栈管理员模式（独立 Web 管理后台 + Qt 桌面端原生管理控制台 + Python/SQLite 管理员治理后端）。

### 原因（目的、解决的问题等）

提供需要特定管理员账号密码校验才能进入的完整前后端管理员模式，实现读取用户完整数据、账号封禁/禁言/解封、评论封禁屏蔽/恢复/彻底删除、评论区违禁词设置与实时拦截打码、全站违规扫描与操作审计日志等治理能力。

### 描述（做了什么，变更了什么）

1. **后端数据库与 `/api/admin/*` 治理 API**（`server/schema.sql`、`server/server.py`、`server/deploy.sh`）：
   - 自动初始化默认管理员账号（`admin` / `admin123456`，支持 `--admin-user` / `--admin-password` 及环境变量覆盖），新增 `POST /api/admin/login` 专属鉴权入口（普通用户 403 拒绝）；
   - 升级 `users`（`status`/`ban_reason`/`ban_until`/`last_login_at`）与 `diary_comments`（`author_uid`/`status`/`moderation_reason`/`moderated_by`/`moderated_at`），新增 `banned_words` 与 `admin_audit_logs` 表及旧库无损迁移逻辑；
   - 实现账号封禁（立刻阻断已有 Token 与新登录）、禁言（阻断发评/发游记）、到期自动解封、深度读取用户档案、评论封禁屏蔽/恢复/级联删除、违禁词库 CRUD（`block` 禁止发布 / `mask` 替换 `***` + 防插空格绕过）、全站存量评论违禁词扫描、审计日志与 JSON 快照导出。
2. **独立 Web 管理后台前端**（`server/web/admin.html`、`server/web/admin.css`、`server/web/admin.js`、`server/web/index.html`）：
   - 零外部依赖响应式单页控制台（`/admin`），含专属管理员登录门禁、运营概览、用户列表与完整数据侧滑抽屉、封禁/禁言弹窗、评论审核与一键扫描、违禁词管理与实时测试器、游记管理及审计日志。
3. **Qt 6 桌面客户端原生管理员模式与实时审核联动**（`src/ui/remote_store.{h,cpp}`、`src/ui/diary_main_window.cpp`、`include/ui/diary_main_window.h`、`src/ui/admin_console_page.{h,cpp}`、`src/ui/unified_app_window.{h,cpp}`、`src/ui/app_icons.h`、`src/ui/auth_page.cpp`、`src/ui/main.cpp`、`CMakeLists.txt`）：
   - 扩展 `RemoteStore` 全部管理员 REST 接口与精准错误透传；评论/游记提交先过服务端禁言与违禁词校验，被拒提示真实原因且不污染本地；前台优雅渲染被管理员屏蔽的评论；
   - 新增原生 `AdminConsolePage` 四大管理板块，并在侧栏为管理员动态解锁专属 **「🛡 管理后台」**（非管理员自动隐藏与拦截），同时在登录页与管理页提供一键直达 Web 管理后台入口。
4. **自动化测试与文档**（`tests/test_admin_backend.py`、`docs/18_admin_console.md`）。

### 测试用例（新增、改动、可能影响的功能）

1. `tests/test_admin_backend.py` 全栈后端端到端验收 **9/9 PASS**。
2. `cmake --build build --parallel` 全目标零警告零错误，`ctest` **7/7 (100% PASS)**。
3. `remote_check.exe` 服务器存储往返自检 **PASS**；桌面端 `--login=admin:admin123456 --page=7` 浅色/深色实景截图验收通过。
