### 相关的Issue

修复管理员账号（`admin / admin123456`）在默认离线模式下登录失败、未自动启动本地后端、演示账号在服务端缺失以及 `file:///` 直开 Web 后台报错的问题。

### 原因（目的、解决的问题等）

确保无论用户直接双击桌面快捷方式、点击 Web 管理后台，还是双击 `启动管理员前后端.bat`，输入 `admin / admin123456` 或演示账号 `xiaoyu / demo1234` 都能一步成功登录并进入完整可用的前后端管理员模式。

### 描述（做了什么，变更了什么）

1. **新增本地后端自动探测与静默拉起模块**（`src/ui/local_backend.{h,cpp}`、`CMakeLists.txt`）：
   - 自动校验并跳过 `C:\Python27\python.exe` 与 WindowsApps 假存根，定位真实 Python 3.10+（Windows 下自动使用 `pythonw.exe` 无黑框静默启动 `server/server.py`）；
   - `server/server.py` 兼容 `pythonw.exe` 无 stdout/stderr 场景，并在首次建库时自动导入 `data/users/users.csv` 中的 12 个演示账号（`xiaoyu` 等，口令 `demo1234` 保持可用，且普通用户角色不越权管理员）。
2. **无缝升级登录与双端同步**（`src/ui/user_session.{h,cpp}`、`src/ui/member_b_main_window.cpp`、`src/ui/diary_main_window.cpp`、`src/ui/auth_page.cpp`、`src/ui/admin_console_page.{h,cpp}`）：
   - 离线态下输入 `admin / admin123456` 或点击「🛡 Web 管理后台」时自动拉起并切换至 `http://127.0.0.1:8710`，实时同步用户表与游记库并直接进入管理员模式；
   - 修复 Web 管理后台 `server/web/admin.js` 在 `file:///` 打开时的默认接口地址与中文错误提示；
   - 优化 `AdminConsolePage` 引导卡片宽度与按钮文案，避免文字截断，并新增根目录一键启动脚本 `启动管理员前后端.bat`；在 `.gitignore` 中忽略 `server/data/` 运行时库文件。

### 测试用例（新增、改动、可能影响的功能）

1. `tests/test_admin_backend.py` 全部 **9/9 PASS**（新增验证 `xiaoyu / demo1234` 正常登录且访问 `/api/admin/login` 返回 403）。
2. `ctest` 全部 **7/7 (100% PASS)**（`data/users/users.csv` 与 `test_member_b` 保持 100% 兼容）。
3. 零配置（不传 `--server`，未预启后端）实测 `travel_system.exe --forget-login --login=admin:admin123456 --page=7` 成功自动拉起本地后端、校验通过并完整渲染 13 名用户与管理控制台。
