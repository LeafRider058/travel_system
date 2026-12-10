### 相关的Issue

实现管理员删除/屏蔽评论时的全端实时刷新，并将系统升级为在线优先的多端互通用户平台（桌面端 + Web 社区 + 局域网多机互联）。

### 原因（目的、解决的问题等）

1. 让管理员删除/屏蔽/恢复评论以及其他用户的评论互动能够在桌面端与 Web 端自动实时刷新；
2. 打破本地单机 CSV/TDAT 孤岛，使所有用户的账号、画像、游记、评论、关注与私信统一沉淀在共享平台后端，真正实现多用户互通与管理员实时读取治理。

### 描述（做了什么，变更了什么）

1. **后端实时同步引擎与用户互通 API**（`server/schema.sql`、`server/server.py`、`config/server.json`）：
   - 新增 `user_follows`（关注关系）与 `user_messages`（站内私信，受禁言与违禁词规则保护）表；
   - 新增 O(1) 轻量版本号接口 `GET /api/sync/version`（`usersRev`/`diariesRev`/`commentsRev`/`bannedWordsRev`/`messagesRev`）及局域网地址发现接口 `GET /api/server-info`；
   - 新增旅友广场 `/api/community/users`、公开主页 `/api/community/users/<uid>`、关注 `/api/users/<uid>/follow` 与私信 `/api/messages*` 接口；
   - `config/server.json` 默认启用在线互通模式（`http://127.0.0.1:8710`，客户端启动时若未运行自动以 `0.0.0.0:8710` 静默拉起）。
2. **独立 Web 旅友社区平台 & Web 后台实时刷新**（`server/web/community.{html,css,js}`、`server/web/index.html`、`server/web/admin.js`）：
   - 新增 `/community` 独立 Web 社区前端（注册/登录、游记与实时评论、旅友广场、关注、实时私信、发布游记），与 Qt 客户端及 `/admin` 共用同一套真实账号；
   - Web 社区与 Web 后台均接入 `/api/sync/version` 心跳，管理员删评/屏蔽后无需手动刷新即可实时同步。
3. **Qt 桌面端实时评论刷新 + 原生「🌐 旅友广场」 + 服务器一键切换**（`src/ui/remote_store.{h,cpp}`、`include/ui/diary_main_window.h`、`src/ui/diary_main_window.cpp`、`src/ui/admin_console_page.{h,cpp}`、`src/ui/community_hub_page.{h,cpp}`、`src/ui/user_session.{h,cpp}`、`src/ui/auth_page.cpp`、`src/ui/unified_app_window.{h,cpp}`、`src/ui/app_icons.h`、`src/ui/main.cpp`、`CMakeLists.txt`、`启动管理员前后端.bat`）：
   - 修复 `DiaryMainWindow::reloadDiaries()` 原地保序与滚动条保持，叠加「管理后台信号瞬时刷新 + 切页刷新 + 2.5s 异步 `/api/sync/version` 实时监听」三重保障；
   - 新增桌面端原生 **「🌐 旅友广场」**（旅友名录检索、公开主页、互相关注、实时私信、局域网共享地址展示）与登录页/旅友广场 **「⚙ 切换服务器」**，支持多机互联；
   - 更新文档 `docs/18_admin_console.md` 与端到端测试 `tests/test_admin_backend.py`。

### 测试用例（新增、改动、可能影响的功能）

1. `tests/test_admin_backend.py` 全部 **10/10 PASS**（含 `/api/sync/version` 删评实时递增、旅友广场、关注、私信违禁词拦截与未读计数、`/community` 资源校验）。
2. `cmake --build build --parallel` 全目标零错误零警告，`ctest` **7/7 (100% PASS)**。
3. 桌面端 `--page=8`（旅友广场）、`--page=7`（管理后台）、登录页实景截图验收通过。
