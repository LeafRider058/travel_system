@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

echo ========================================================
echo   智游 · 个性化旅游系统  全栈前后端一键启动（含管理员模式）
echo ========================================================
echo.

set "PY_EXE="
if defined TS_PYTHON if exist "%TS_PYTHON%" set "PY_EXE=%TS_PYTHON%"
if not defined PY_EXE (
    for %%P in ("D:\miniconda\python.exe" "D:\miniconda3\python.exe" "%LOCALAPPDATA%\Python\bin\python.exe" "C:\miniconda3\python.exe" "C:\ProgramData\miniconda3\python.exe" "%USERPROFILE%\miniconda3\python.exe" "%USERPROFILE%\anaconda3\python.exe") do (
        if not defined PY_EXE if exist %%~P set "PY_EXE=%%~P"
    )
)
if not defined PY_EXE (
    where python >nul 2>nul && set "PY_EXE=python"
)

if not defined PY_EXE (
    echo [错误] 未找到 Python 3 环境，请先安装 Python 或设置 TS_PYTHON 环境变量。
    pause
    exit /b 1
)

if not exist "server\data" mkdir "server\data"

echo [1/3] 启动互通平台后端服务（0.0.0.0:8710，支持本机与局域网多机互联）...
start "智游互通平台后端 (0.0.0.0:8710)" /min "%PY_EXE%" "%~dp0server\server.py" --host 0.0.0.0 --port 8710 --web-port 0 --db "%~dp0server\data\travel.db"

timeout /t 2 /nobreak >nul

echo [2/3] 在浏览器打开 Web 用户社区平台（/community）与管理员后台（/admin）...
echo       用户社区：      http://127.0.0.1:8710/community
echo       管理员后台：    http://127.0.0.1:8710/admin
echo       默认管理员账号：admin    默认密码：admin123456
echo       默认演示账号：  xiaoyu   默认密码：demo1234
start "" "http://127.0.0.1:8710/community"
start "" "http://127.0.0.1:8710/admin"

echo [3/3] 启动 Qt 6 桌面客户端并直连本地后端...
if exist "%~dp0build\bin\travel_system.exe" (
    start "" "%~dp0build\bin\travel_system.exe" --server=http://127.0.0.1:8710
) else (
    echo [提示] 未检测到 build\bin\travel_system.exe，请先完成 CMake 构建，当前可直接使用 Web 管理后台。
)

endlocal
