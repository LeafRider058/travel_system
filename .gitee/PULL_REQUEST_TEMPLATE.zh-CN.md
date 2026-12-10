### 相关的Issue

在云端服务器 `http://47.93.87.66:8710` 升级至 v2.1 后，将客户端默认配置切回公网云端实现全员自动实时互通，并修复云端实景联调中发现的登录分流、公网地址展示与懒加载重入错位问题。

### 原因（目的、解决的问题等）

1. 让所有拉取仓库的电脑默认直连同一台云端服务器 `http://47.93.87.66:8710`，任意端注册新用户、发评论、发私信或管理员删评/封禁均在 2.5~3 秒内全员实时同步；
2. 消除云端首次刷新前 3 秒版本号盲窗，并根治联网嵌套 `QEventLoop` 引发的页面懒加载重入错位。

### 描述（做了什么，变更了什么）

1. **默认配置切回云端 v2.1 平台（`config/server.json`、`docs/18_admin_console.md`）**：
   - 将 `baseUrl` 切回 `http://47.93.87.66:8710`、`enabled: true`、`timeoutMs: 8000`。
2. **修复登录页分流与普通演示账号选择（`src/ui/auth_page.cpp`）**：
   - `👤 用户登录` 固定进入用户端（管理员通过该页登录仍可通过顶部紫色条一键回控制台），`🛡 管理员入口` 专属直达管理员工作台；
   - 「填入演示账号」优先选用普通用户账号（`chenmo / demo1234`），兼容云端历史管理员 `xiaoyu`。
3. **修复云端地址展示与同步锚定（`src/ui/community_hub_page.cpp`、`src/ui/admin_console_page.cpp`）**：
   - 连接公网服务器时展示真实公网地址 `http://47.93.87.66:8710/community`，仅在连接本机环回地址时展示局域网 IP；
   - `AdminConsolePage::refreshAll()` 与 `CommunityHubPage::refreshAll()` 启动时立即拉取并锚定 `/api/sync/version`，消除刚打开页面后首轮 3 秒漏刷窗口。
4. **根治懒加载重入与 `QStackedWidget` 页序错位（`src/ui/unified_app_window.{h,cpp}`）**：
   - 新增 `pageCreating_` 构造重入锁（预热定时器检测构造中自动顺延），并改为通过 `pageWidget(index)` + `stack_->indexOf(target)` 精确切页，彻底避免联网嵌套 `QEventLoop` 导致页面索引偏移。

### 测试用例（新增、改动、可能影响的功能）

1. `cmake --build build --parallel` 零错误零警告；`ctest --test-dir build --output-on-failure` **7/7 (100% PASS)**；
2. `tests/test_admin_backend.py` **10/10 PASS**；
3. 直连线上云端 `http://47.93.87.66:8710` 实景截图验证通过：管理员工作台（`admin` UID #27，15 用户 / 30 游记 / 65 评论 / 8 违禁词）与用户端旅友广场（`chenmo` UID #2，公网地址与全站旅友名录正确渲染）。
