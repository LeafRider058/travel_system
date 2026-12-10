// src/ui/local_backend.h
// 本地后端服务（server/server.py）自动探测与一键启动助手
//
// 背景：config/server.json 在未部署新版远程服务器前可能处于 enabled=false，
// 直接双击桌面端后，若用户输入管理员账号（admin / admin123456）或点击
// 「Web 管理后台」，本助手会先探测 http://127.0.0.1:8710 是否已在运行，
// 若未运行则自动拉起仓库内的 server/server.py，保证前后端开箱即用。
#pragma once

#include <QString>

namespace travel::ui {

class LocalBackend {
public:
    static constexpr int kDefaultPort = 8710;

    // 定位包含 server/server.py 的项目根目录
    static QString findProjectRoot();

    // 探测本机可用的 Python 3 解释器（PATH / TS_PYTHON / 常见 Miniconda/Python 安装路径）
    static QString findPythonExecutable();

    // 判断给定 URL 是否指向本机（127.0.0.1 / localhost），同时解析端口号
    static bool isLoopbackUrl(const QString& baseUrl, int* outPort = nullptr);

    // 快速探测本地后端是否已在运行（不启动进程）
    static bool isRunning(int port = kDefaultPort);

    // 确保本地后端在 http://127.0.0.1:<port> 就绪：
    //   1) 已运行则立即返回 true；
    //   2) 未运行则以分离进程启动 server/server.py 并等待 /api/health 就绪（最多 5 秒）。
    static bool ensureRunning(QString* outBaseUrl = nullptr,
                              QString* outError = nullptr,
                              int port = kDefaultPort);
};

}  // namespace travel::ui
