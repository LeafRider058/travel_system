### 该问题是怎么引起的？

1. `config/server.json` 当前为 `"enabled": false`（离线本地模式），客户端直接读取 `data/users/users.csv`，而该文件仅有 12 个演示账号（`xiaoyu` 等，口令 `demo1234`），不包含管理员账号 `admin / admin123456`，导致输入 `admin / admin123456` 报错「用户名或口令错误」；
2. 点击登录页「Web 管理后台」时未自动拉起本地后端，直接跳往尚未升级的远端地址或 `file:///`（`window.location.origin === "null"`）导致接口不可达；
3. 本机 `PATH` 中 `C:\Python27\python.exe` 排在 Python 3 之前，导致简单查找 `python` 无法正确拉起 `server/server.py`；
4. 首次初始化的本地服务端数据库仅创建了 `admin`，未自动导入 12 个演示账号，导致切换服务端后 `xiaoyu / demo1234` 无法登录。

### 重现步骤

1. 直接双击 `智游·个性化旅游系统.lnk`（未手动启动 `server/server.py`），在登录界面输入 `admin` / `admin123456` 点击登录。
2. 登录框提示「用户名或口令错误」。

### 报错信息

`用户名或口令错误（还可尝试 4 次）` / Web 管理后台无法连接后端服务。
