// src/ui/local_backend.cpp
#include "local_backend.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include "remote_store.h"

namespace travel::ui {

namespace {

bool probeUrl(const QString& baseUrl, int timeoutMs) {
    travel::net::RemoteConfig cfg;
    cfg.baseUrl = baseUrl;
    cfg.enabled = true;
    cfg.timeoutMs = timeoutMs;
    travel::net::RemoteStore probeStore(cfg);
    return probeStore.probe();
}

void waitQuietly(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// 校验该解释器确实是 Python 3.10+ 且具备 sqlite3（避免误命中 PATH 里的 C:\Python27\python.exe）
bool isPython310Plus(const QString& exe) {
    if (exe.isEmpty() || !QFileInfo::exists(exe)) return false;
    QProcess check;
    check.start(exe, {QStringLiteral("-c"),
                      QStringLiteral("import sys, sqlite3; sys.exit(0 if sys.version_info >= (3, 10) else 1)")});
    if (!check.waitForFinished(2000)) {
        check.kill();
        return false;
    }
    return check.exitStatus() == QProcess::NormalExit && check.exitCode() == 0;
}

}  // namespace

QString LocalBackend::findProjectRoot() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir::currentPath(),
        appDir,
        QDir(appDir).absoluteFilePath(QStringLiteral("..")),
        QDir(appDir).absoluteFilePath(QStringLiteral("../..")),
        QDir(appDir).absoluteFilePath(QStringLiteral("../../..")),
    };
    for (const QString& dir : candidates) {
        const QString clean = QDir(dir).canonicalPath();
        if (clean.isEmpty()) continue;
        if (QFileInfo::exists(clean + QStringLiteral("/server/server.py"))) {
            return clean;
        }
    }
    return QString();
}

QString LocalBackend::findPythonExecutable() {
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString home = QDir::homePath();
    QStringList candidates;

    const QString overridePy = env.value(QStringLiteral("TS_PYTHON")).trimmed();
    if (!overridePy.isEmpty()) candidates.append(overridePy);

    // 优先检测常见 Python 3 安装路径（避免 PATH 中 C:\Python27 或 WindowsApps 假存根抢占）
    candidates << QStringLiteral("D:/miniconda/python.exe")
               << QStringLiteral("D:/miniconda3/python.exe")
               << home + QStringLiteral("/AppData/Local/Python/bin/python.exe")
               << home + QStringLiteral("/AppData/Local/Python/bin/python3.exe")
               << QStringLiteral("C:/miniconda3/python.exe")
               << QStringLiteral("C:/ProgramData/miniconda3/python.exe")
               << QStringLiteral("C:/ProgramData/anaconda3/python.exe")
               << home + QStringLiteral("/miniconda3/python.exe")
               << home + QStringLiteral("/anaconda3/python.exe")
               << home + QStringLiteral("/AppData/Local/Programs/Python/Python313/python.exe")
               << home + QStringLiteral("/AppData/Local/Programs/Python/Python312/python.exe")
               << home + QStringLiteral("/AppData/Local/Programs/Python/Python311/python.exe")
               << home + QStringLiteral("/AppData/Local/Programs/Python/Python310/python.exe");

    for (const QString& name : {QStringLiteral("python3"), QStringLiteral("python")}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty() && !found.contains(QStringLiteral("WindowsApps"), Qt::CaseInsensitive)) {
            candidates.append(found);
        }
    }

    for (const QString& exe : candidates) {
        if (isPython310Plus(exe)) {
            // Windows 上若同目录有 pythonw.exe，使用它静默拉起后端（不弹黑框控制台）
#ifdef Q_OS_WIN
            const QFileInfo fi(exe);
            const QString pyw = fi.absolutePath() + QStringLiteral("/pythonw.exe");
            if (QFileInfo::exists(pyw)) return pyw;
#endif
            return exe;
        }
    }
    return QString();
}

bool LocalBackend::isLoopbackUrl(const QString& baseUrl, int* outPort) {
    const QUrl url(baseUrl.trimmed());
    const QString host = url.host().toLower();
    const bool local = (host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost"));
    if (local && outPort != nullptr) {
        const int p = url.port(-1);
        *outPort = (p > 0) ? p : kDefaultPort;
    }
    return local;
}

bool LocalBackend::isRunning(int port) {
    return probeUrl(QStringLiteral("http://127.0.0.1:%1").arg(port), 250);
}

bool LocalBackend::ensureRunning(QString* outBaseUrl, QString* outError, int port) {
    const QString baseUrl = QStringLiteral("http://127.0.0.1:%1").arg(port);
    if (outBaseUrl != nullptr) *outBaseUrl = baseUrl;

    // 1. 已经在跑就直接复用
    if (probeUrl(baseUrl, 500)) {
        return true;
    }

    // 2. 自动定位 server/server.py 与 Python 解释器
    const QString root = findProjectRoot();
    if (root.isEmpty()) {
        if (outError != nullptr) {
            *outError = QStringLiteral("未找到 server/server.py，请在项目根目录启动程序或手动运行后端");
        }
        return false;
    }
    const QString py = findPythonExecutable();
    if (py.isEmpty()) {
        if (outError != nullptr) {
            *outError = QStringLiteral("未检测到 Python 3 环境，请先手动运行：python server/server.py");
        }
        return false;
    }

    const QString serverScript = root + QStringLiteral("/server/server.py");
    const QString dbDir = root + QStringLiteral("/server/data");
    QDir().mkpath(dbDir);
    const QString dbPath = dbDir + QStringLiteral("/travel.db");

    // 监听 0.0.0.0，既服务本机（127.0.0.1），也支持局域网内其他电脑/手机直连实现多端用户互通
    QStringList args = {
        serverScript,
        QStringLiteral("--host"), QStringLiteral("0.0.0.0"),
        QStringLiteral("--port"), QString::number(port),
        QStringLiteral("--web-port"), QStringLiteral("0"),
        QStringLiteral("--db"), dbPath,
    };

    qint64 pid = 0;
    if (!QProcess::startDetached(py, args, root, &pid)) {
        if (outError != nullptr) {
            *outError = QStringLiteral("拉起本地后端失败（%1 %2）").arg(py, serverScript);
        }
        return false;
    }

    // 3. 轮询 /api/health 直至就绪（通常 < 500ms）
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 5000) {
        waitQuietly(150);
        if (probeUrl(baseUrl, 400)) {
            return true;
        }
    }

    if (outError != nullptr) {
        *outError = QStringLiteral("本地后端启动超时（%1），请检查端口 %2 是否被占用")
                        .arg(baseUrl)
                        .arg(port);
    }
    return false;
}

}  // namespace travel::ui
