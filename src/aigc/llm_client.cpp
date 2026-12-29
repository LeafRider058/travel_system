#include "aigc/llm_client.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QHash>
#include <QStandardPaths>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <cstdlib>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace travel::aigc {

namespace {

QString trimTrailingSlash(QString s) {
    s = s.trimmed();
    while (s.endsWith(QLatin1Char('/'))) {
        s.chop(1);
    }
    return s;
}

bool endsWithVersionSegment(const QString& base) {
    static const QRegularExpression kVerRe(QStringLiteral("/v\\d+$"));
    return kVerRe.match(base).hasMatch();
}

QString extractApiErrorText(const QByteArray& body) {
    if (body.isEmpty()) return QString();
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(body, &perr);
    if (perr.error == QJsonParseError::NoError && doc.isObject()) {
        QJsonObject obj = doc.object();
        if (obj.contains("error")) {
            QJsonValue ev = obj["error"];
            if (ev.isObject()) {
                QJsonObject eo = ev.toObject();
                const QString msg = eo["message"].toString();
                const QString status = eo["status"].toString().isEmpty() ? eo["type"].toString()
                                                                         : eo["status"].toString();
                if (!msg.isEmpty()) {
                    return status.isEmpty() ? msg : (status + QStringLiteral(": ") + msg);
                }
            } else if (ev.isString()) {
                return ev.toString();
            }
        }
        if (obj.contains("message") && obj["message"].isString()) {
            return obj["message"].toString();
        }
    }
    return QString::fromUtf8(body.left(280));
}

struct HttpResult {
    bool ok = false;
    int httpStatus = 0;
    int elapsedMs = 0;
    QByteArray body;
    QString errorText;
};

HttpResult runHttpSync(const QNetworkRequest& req, const QByteArray* postPayload, int timeoutMs) {
    HttpResult res;
    QNetworkAccessManager mgr;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QElapsedTimer sw;
    sw.start();

    QNetworkReply* reply = postPayload ? mgr.post(req, *postPayload) : mgr.get(req);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        res.errorText = QStringLiteral("请求超时（%1 秒），请检查网络连接或自定义代理/中转地址").arg(timeoutMs / 1000);
        reply->abort();
        loop.quit();
    });
    timer.start(timeoutMs);
    loop.exec();

    res.elapsedMs = static_cast<int>(sw.elapsed());
    res.httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    res.body = reply->readAll();
    if (reply->error() == QNetworkReply::NoError && res.httpStatus >= 200 && res.httpStatus < 300) {
        res.ok = true;
    } else if (res.errorText.isEmpty()) {
        const QString apiMsg = extractApiErrorText(res.body);
        if (!apiMsg.isEmpty()) {
            res.errorText = QStringLiteral("HTTP %1 · %2").arg(res.httpStatus).arg(apiMsg);
        } else {
            res.errorText = QStringLiteral("HTTP %1 · %2").arg(res.httpStatus).arg(reply->errorString());
        }
    }
    reply->deleteLater();
    return res;
}

void waitQuietlyMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

QString findWorkBuddyConfigPath(const QString& projectRoot = QString()) {
    QStringList candidates;
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString envCfg = env.value(QStringLiteral("WORKBUDDY_BRIDGE_CONFIG")).trimmed();
    if (!envCfg.isEmpty()) candidates.append(envCfg);

    candidates.append(QDir::current().absoluteFilePath(QStringLiteral("config/workbuddy.json")));
    if (!projectRoot.isEmpty()) {
        candidates.append(QDir(projectRoot).absoluteFilePath(QStringLiteral("config/workbuddy.json")));
    }
    if (QCoreApplication::instance() != nullptr) {
        const QString appDir = QCoreApplication::applicationDirPath();
        candidates << QDir(appDir).absoluteFilePath(QStringLiteral("config/workbuddy.json"))
                   << QDir(appDir).absoluteFilePath(QStringLiteral("../config/workbuddy.json"))
                   << QDir(appDir).absoluteFilePath(QStringLiteral("../../config/workbuddy.json"))
                   << QDir(appDir).absoluteFilePath(QStringLiteral("../../../config/workbuddy.json"));
    }
    for (const QString& c : candidates) {
        if (!c.isEmpty() && QFileInfo::exists(c)) {
            return QFileInfo(c).canonicalFilePath();
        }
    }
    return QString();
}

QString extractEmbeddedWorkBuddyScript() {
    const QString resPath = QStringLiteral(":/workbuddy/workbuddy_bridge.mjs");
    if (!QFile::exists(resPath)) return QString();

    QFile resFile(resPath);
    if (!resFile.open(QIODevice::ReadOnly)) return QString();
    const QByteArray embeddedBytes = resFile.readAll();
    resFile.close();
    if (embeddedBytes.isEmpty()) return QString();

    const QByteArray embeddedHash =
        QCryptographicHash::hash(embeddedBytes, QCryptographicHash::Sha256);

    QString targetDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (targetDir.isEmpty()) {
        targetDir = QDir::tempPath() + QStringLiteral("/travel_system_workbuddy");
    } else {
        targetDir += QStringLiteral("/workbuddy");
    }
    if (!QDir().mkpath(targetDir)) {
        targetDir = QDir::tempPath() + QStringLiteral("/travel_system_workbuddy");
        QDir().mkpath(targetDir);
    }

    const QString outPath = targetDir + QStringLiteral("/workbuddy_bridge.mjs");
    bool needsWrite = true;
    if (QFileInfo::exists(outPath)) {
        QFile existing(outPath);
        if (existing.open(QIODevice::ReadOnly)) {
            const QByteArray diskHash =
                QCryptographicHash::hash(existing.readAll(), QCryptographicHash::Sha256);
            existing.close();
            if (diskHash == embeddedHash) needsWrite = false;
        }
    }
    if (needsWrite) {
        QFile out(outPath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QString();
        if (out.write(embeddedBytes) != embeddedBytes.size()) return QString();
        out.close();
    }
    return QFileInfo(outPath).canonicalFilePath();
}

QString findWorkBuddyScriptPath(QString* outProjectRoot = nullptr) {
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString envScript = env.value(QStringLiteral("WORKBUDDY_BRIDGE_SCRIPT")).trimmed();
    if (!envScript.isEmpty() && QFileInfo::exists(envScript)) {
        const QFileInfo fi(envScript);
        if (outProjectRoot) {
            QDir dir = fi.absoluteDir();
            if (dir.dirName().compare(QStringLiteral("tools"), Qt::CaseInsensitive) == 0) {
                dir.cdUp();
            }
            *outProjectRoot = dir.canonicalPath();
        }
        return fi.canonicalFilePath();
    }

    QStringList roots;
    roots.append(QDir::currentPath());
    if (QCoreApplication::instance() != nullptr) {
        const QString appDir = QCoreApplication::applicationDirPath();
        roots << appDir
              << QDir(appDir).absoluteFilePath(QStringLiteral(".."))
              << QDir(appDir).absoluteFilePath(QStringLiteral("../.."))
              << QDir(appDir).absoluteFilePath(QStringLiteral("../../.."));
    }
    roots << QDir::current().absoluteFilePath(QStringLiteral(".."))
          << QDir::current().absoluteFilePath(QStringLiteral("../.."));

    for (const QString& r : roots) {
        const QString clean = QDir(r).canonicalPath();
        if (clean.isEmpty()) continue;
        for (const QString& rel : {QStringLiteral("/tools/workbuddy_bridge.mjs"),
                                   QStringLiteral("/workbuddy_bridge.mjs")}) {
            const QString candidate = clean + rel;
            if (QFileInfo::exists(candidate)) {
                if (outProjectRoot) *outProjectRoot = clean;
                return QFileInfo(candidate).canonicalFilePath();
            }
        }
    }

    // 兜底：从可执行文件内嵌 Qt 资源释放（无 tools/ 目录也能开箱即用）
    const QString extracted = extractEmbeddedWorkBuddyScript();
    if (!extracted.isEmpty()) {
        if (outProjectRoot) {
            const QString appDir = (QCoreApplication::instance() != nullptr)
                                       ? QCoreApplication::applicationDirPath()
                                       : QDir::currentPath();
            *outProjectRoot = QFileInfo::exists(appDir + QStringLiteral("/config/workbuddy.json"))
                                  ? appDir
                                  : QFileInfo(extracted).absolutePath();
        }
        return extracted;
    }
    return QString();
}

bool isWorkBuddyEnvFlagTrue(const char* name) {
    const char* raw = std::getenv(name);
    if (!raw || raw[0] == '\0') return false;
    const QString v = QString::fromUtf8(raw).trimmed().toLower();
    return v == QLatin1String("1") || v == QLatin1String("true") ||
           v == QLatin1String("on") || v == QLatin1String("yes");
}

bool isNode18Plus(const QString& exe) {
    if (exe.isEmpty() || !QFileInfo::exists(exe)) return false;
    QProcess check;
    check.setProgram(exe);
    check.setArguments({QStringLiteral("--version")});
#ifdef Q_OS_WIN
    check.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    check.start();
    if (!check.waitForFinished(2000)) {
        check.kill();
        return false;
    }
    if (check.exitStatus() != QProcess::NormalExit || check.exitCode() != 0) {
        return false;
    }
    const QString out = QString::fromUtf8(check.readAllStandardOutput()).trimmed();
    static const QRegularExpression kVerRe(QStringLiteral("^v?(\\d+)\\."));
    const QRegularExpressionMatch m = kVerRe.match(out);
    if (!m.hasMatch()) return false;
    return m.captured(1).toInt() >= 18;
}

QString findNodeExecutable() {
    if (isWorkBuddyEnvFlagTrue("WORKBUDDY_DISABLE_NODE")) return QString();

    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    QStringList candidates;

    const QString overrideNode = env.value(QStringLiteral("WORKBUDDY_NODE_EXE")).trimmed();
    if (!overrideNode.isEmpty()) candidates.append(overrideNode);

    const QString fromPath = QStandardPaths::findExecutable(QStringLiteral("node"));
    if (!fromPath.isEmpty()) candidates.append(fromPath);

#ifdef Q_OS_WIN
    const QString home = QDir::homePath();
    const QString localAppData = env.value(QStringLiteral("LOCALAPPDATA")).trimmed();
    const QString appData = env.value(QStringLiteral("APPDATA")).trimmed();
    const QString programFiles = env.value(QStringLiteral("ProgramFiles")).trimmed();
    const QString programFilesX86 = env.value(QStringLiteral("ProgramFiles(x86)")).trimmed();

    if (!programFiles.isEmpty()) candidates << (programFiles + QStringLiteral("/nodejs/node.exe"));
    if (!programFilesX86.isEmpty()) candidates << (programFilesX86 + QStringLiteral("/nodejs/node.exe"));
    candidates << QStringLiteral("C:/Program Files/nodejs/node.exe")
               << QStringLiteral("D:/nodejs/node.exe")
               << (home + QStringLiteral("/.volta/bin/node.exe"))
               << (home + QStringLiteral("/scoop/shims/node.exe"));
    if (!localAppData.isEmpty()) {
        candidates << (localAppData + QStringLiteral("/Programs/nodejs/node.exe"))
                   << (localAppData + QStringLiteral("/Volta/bin/node.exe"));
    }
    if (!appData.isEmpty()) {
        candidates << (appData + QStringLiteral("/nvm/current/node.exe"));
    }
#endif

    candidates.removeDuplicates();
    for (const QString& exe : candidates) {
        if (isNode18Plus(exe)) {
            return QFileInfo(exe).canonicalFilePath();
        }
    }
    return QString();
}

#ifdef Q_OS_WIN
QString resolveVersionedWindowsWorkBuddyExe(const QString& executable) {
    const QFileInfo fi(executable);
    const QString installDir = fi.absolutePath();
    if (QFileInfo::exists(installDir + QStringLiteral("/resources/app.asar"))) {
        return fi.canonicalFilePath();
    }
    const QString versionsDir = installDir + QStringLiteral("/versions");
    static const QStringList kVerExeNames{
        QStringLiteral("WorkBuddy-app.exe"),
        QStringLiteral("WorkBuddyAI-app.exe"),
        QStringLiteral("WorkBuddy.exe"),
        QStringLiteral("WorkBuddyAI.exe"),
    };

    // 1. activation.record 第 4 行记录当前激活版本号
    QFile rec(installDir + QStringLiteral("/activation.record"));
    if (rec.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromUtf8(rec.readAll()).split(QRegularExpression(QStringLiteral("\\r?\\n")));
        rec.close();
        if (lines.size() > 3) {
            const QString ver = lines[3].trimmed();
            static const QRegularExpression kVerRe(QStringLiteral("^\\d[\\w.\\-+]*$"));
            if (kVerRe.match(ver).hasMatch()) {
                for (const QString& name : kVerExeNames) {
                    const QString cand = versionsDir + QLatin1Char('/') + ver + QLatin1Char('/') + name;
                    if (QFileInfo::exists(cand)) return QFileInfo(cand).canonicalFilePath();
                }
            }
        }
    }

    QDir vd(versionsDir);
    if (!vd.exists()) return fi.exists() ? fi.canonicalFilePath() : executable;
    const QStringList entries = vd.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

    // 2. .versioned-layout-complete.json 标记的完整版本
    for (const QString& entry : entries) {
        QFile layout(versionsDir + QLatin1Char('/') + entry + QStringLiteral("/.versioned-layout-complete.json"));
        if (!layout.open(QIODevice::ReadOnly)) continue;
        const QJsonObject obj = QJsonDocument::fromJson(layout.readAll()).object();
        layout.close();
        const QString ver = obj.value(QStringLiteral("version")).toString().trimmed();
        const QString base = QFileInfo(obj.value(QStringLiteral("executable")).toString().trimmed()).fileName();
        if (ver.isEmpty() || base.isEmpty()) continue;
        if (!kVerExeNames.contains(base, Qt::CaseInsensitive)) continue;
        const QString cand = versionsDir + QLatin1Char('/') + ver + QLatin1Char('/') + base;
        if (QFileInfo::exists(cand)) return QFileInfo(cand).canonicalFilePath();
    }

    // 3. 回退到最新带 resources/app.asar 的版本目录
    QStringList sorted = entries;
    std::sort(sorted.begin(), sorted.end(), [](const QString& a, const QString& b) {
        return a.compare(b, Qt::CaseInsensitive) > 0;
    });
    for (const QString& entry : sorted) {
        if (entry.startsWith(QLatin1Char('.'))) continue;
        const QString vDir = versionsDir + QLatin1Char('/') + entry;
        if (!QFileInfo::exists(vDir + QStringLiteral("/resources/app.asar"))) continue;
        for (const QString& name : kVerExeNames) {
            const QString cand = vDir + QLatin1Char('/') + name;
            if (QFileInfo::exists(cand)) return QFileInfo(cand).canonicalFilePath();
        }
    }
    return fi.exists() ? fi.canonicalFilePath() : executable;
}

QString findRunningWorkBuddyExecutable() {
    static const QStringList kProcNames{
        QStringLiteral("workbuddy-app.exe"),
        QStringLiteral("workbuddyai-app.exe"),
        QStringLiteral("workbuddy.exe"),
        QStringLiteral("workbuddyai.exe"),
    };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return QString();

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    QString found;
    if (Process32FirstW(snap, &pe)) {
        do {
            const QString name = QString::fromWCharArray(pe.szExeFile).toLower();
            if (!kProcNames.contains(name)) continue;
            HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!proc) continue;
            wchar_t pathBuf[MAX_PATH * 2]{};
            DWORD pathLen = static_cast<DWORD>(sizeof(pathBuf) / sizeof(pathBuf[0]));
            if (QueryFullProcessImageNameW(proc, 0, pathBuf, &pathLen) && pathLen > 0) {
                const QString exePath = QString::fromWCharArray(pathBuf, static_cast<int>(pathLen));
                if (QFileInfo::exists(exePath)) {
                    found = resolveVersionedWindowsWorkBuddyExe(exePath);
                    CloseHandle(proc);
                    break;
                }
            }
            CloseHandle(proc);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

QString queryRegSzValue(HKEY key, const wchar_t* valueName) {
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(key, valueName, nullptr, &type, nullptr, &size) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || size < sizeof(wchar_t)) {
        return QString();
    }
    std::wstring buf(size / sizeof(wchar_t) + 1, L'\0');
    if (RegQueryValueExW(key, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &size) != ERROR_SUCCESS) {
        return QString();
    }
    return QString::fromWCharArray(buf.c_str()).trimmed();
}

QString findWorkBuddyFromRegistry() {
    struct HiveEntry {
        HKEY root;
        const wchar_t* path;
    };
    static const HiveEntry kHives[] = {
        {HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"},
    };
    static const QStringList kAppNames{
        QStringLiteral("WorkBuddy.exe"),
        QStringLiteral("WorkBuddyAI.exe"),
    };
    static const QStringList kVerExeNames{
        QStringLiteral("workbuddy-app.exe"),
        QStringLiteral("workbuddyai-app.exe"),
        QStringLiteral("workbuddy.exe"),
        QStringLiteral("workbuddyai.exe"),
    };

    for (const auto& h : kHives) {
        HKEY rootKey = nullptr;
        if (RegOpenKeyExW(h.root, h.path, 0, KEY_READ, &rootKey) != ERROR_SUCCESS) continue;
        DWORD index = 0;
        wchar_t subName[256]{};
        DWORD subLen = 256;
        while (RegEnumKeyExW(rootKey, index++, subName, &subLen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
            const QString keyName = QString::fromWCharArray(subName, static_cast<int>(subLen));
            subLen = 256;
            HKEY subKey = nullptr;
            if (RegOpenKeyExW(rootKey, subName, 0, KEY_READ, &subKey) != ERROR_SUCCESS) continue;
            const QString displayName = queryRegSzValue(subKey, L"DisplayName");
            if (keyName.contains(QStringLiteral("WorkBuddy"), Qt::CaseInsensitive) ||
                displayName.contains(QStringLiteral("WorkBuddy"), Qt::CaseInsensitive)) {
                QString displayIcon = queryRegSzValue(subKey, L"DisplayIcon");
                if (!displayIcon.isEmpty()) {
                    if (displayIcon.startsWith(QLatin1Char('"'))) {
                        const int endQ = displayIcon.indexOf(QLatin1Char('"'), 1);
                        if (endQ > 1) displayIcon = displayIcon.mid(1, endQ - 1);
                    }
                    const int comma = displayIcon.lastIndexOf(QLatin1Char(','));
                    if (comma > 0) displayIcon = displayIcon.left(comma).trimmed();
                    const QFileInfo iconInfo(displayIcon);
                    if (iconInfo.exists() && kVerExeNames.contains(iconInfo.fileName().toLower())) {
                        RegCloseKey(subKey);
                        RegCloseKey(rootKey);
                        return resolveVersionedWindowsWorkBuddyExe(displayIcon);
                    }
                }
                QString installLoc = queryRegSzValue(subKey, L"InstallLocation");
                installLoc.remove(QLatin1Char('"'));
                installLoc = installLoc.trimmed();
                if (!installLoc.isEmpty()) {
                    for (const QString& appName : kAppNames) {
                        const QString cand = installLoc + QLatin1Char('\\') + appName;
                        if (QFileInfo::exists(cand)) {
                            RegCloseKey(subKey);
                            RegCloseKey(rootKey);
                            return resolveVersionedWindowsWorkBuddyExe(cand);
                        }
                    }
                }
            }
            RegCloseKey(subKey);
        }
        RegCloseKey(rootKey);
    }
    return QString();
}
#endif

QString findWorkBuddyElectronExecutable() {
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString overrideExe = env.value(QStringLiteral("WORKBUDDY_APP_EXECUTABLE")).trimmed();
    if (!overrideExe.isEmpty() && QFileInfo::exists(overrideExe)) {
#ifdef Q_OS_WIN
        return resolveVersionedWindowsWorkBuddyExe(overrideExe);
#else
        return QFileInfo(overrideExe).canonicalFilePath();
#endif
    }

#ifdef Q_OS_WIN
    const QString running = findRunningWorkBuddyExecutable();
    if (!running.isEmpty()) return running;

    const QStringList bases = {
        env.value(QStringLiteral("LOCALAPPDATA")).trimmed(),
        env.value(QStringLiteral("ProgramFiles")).trimmed(),
        env.value(QStringLiteral("ProgramFiles(x86)")).trimmed(),
    };
    static const QStringList kSubs{
        QStringLiteral("/Programs/WorkBuddy/"),
        QStringLiteral("/WorkBuddy/"),
        QStringLiteral("/Programs/WorkBuddyAI/"),
        QStringLiteral("/WorkBuddyAI/"),
    };
    static const QStringList kApps{
        QStringLiteral("WorkBuddy.exe"),
        QStringLiteral("WorkBuddyAI.exe"),
    };
    for (const QString& base : bases) {
        if (base.isEmpty()) continue;
        for (const QString& sub : kSubs) {
            for (const QString& app : kApps) {
                const QString cand = base + sub + app;
                if (QFileInfo::exists(cand)) {
                    return resolveVersionedWindowsWorkBuddyExe(cand);
                }
            }
        }
    }
    const QString fromReg = findWorkBuddyFromRegistry();
    if (!fromReg.isEmpty()) return fromReg;
#elif defined(Q_OS_MAC)
    const QStringList roots{
        QStringLiteral("/Applications"),
        QDir::homePath() + QStringLiteral("/Applications"),
    };
    for (const QString& root : roots) {
        for (const QString& bundle : {QStringLiteral("WorkBuddy.app"), QStringLiteral("WorkBuddy AI.app")}) {
            const QString plistPath = root + QLatin1Char('/') + bundle + QStringLiteral("/Contents/Info.plist");
            QFile pf(plistPath);
            if (!pf.open(QIODevice::ReadOnly)) continue;
            const QString plist = QString::fromUtf8(pf.readAll());
            pf.close();
            static const QRegularExpression kExecRe(
                QStringLiteral("<key>\\s*CFBundleExecutable\\s*</key>\\s*<string>([^<]+)</string>"));
            const QRegularExpressionMatch m = kExecRe.match(plist);
            if (m.hasMatch()) {
                const QString bin = root + QLatin1Char('/') + bundle + QStringLiteral("/Contents/MacOS/") + m.captured(1).trimmed();
                if (QFileInfo::exists(bin)) return QFileInfo(bin).canonicalFilePath();
            }
        }
    }
#else
    const QStringList cands{
        QStringLiteral("/opt/WorkBuddy/workbuddy"),
        QStringLiteral("/opt/WorkBuddy/WorkBuddy"),
        QStringLiteral("/usr/bin/workbuddy"),
        QDir::homePath() + QStringLiteral("/.local/share/WorkBuddy/workbuddy"),
    };
    for (const QString& c : cands) {
        if (QFileInfo::exists(c)) return QFileInfo(c).canonicalFilePath();
    }
#endif
    return QString();
}

bool isWorkBuddyAutoStartDisabledByEnv() {
    const char* raw = std::getenv("WORKBUDDY_BRIDGE_AUTOSTART");
    if (!raw || raw[0] == '\0') return false;
    const QString v = QString::fromUtf8(raw).trimmed().toLower();
    return v == QLatin1String("0") || v == QLatin1String("false") ||
           v == QLatin1String("off") || v == QLatin1String("no");
}

bool probeWorkBuddyHealthz(const QString& host, int port, int timeoutMs) {
    const QString healthUrl = QStringLiteral("http://%1:%2/healthz").arg(host).arg(port);
    QNetworkRequest req{QUrl(healthUrl)};
    const HttpResult hr = runHttpSync(req, nullptr, timeoutMs);
    // HTTP 200 表示完全健康；HTTP 503 表示接入层已启动并正常返回本机 WorkBuddy 状态，无需重复拉起
    return hr.httpStatus > 0;
}

bool spawnWorkBuddyBridgeDetached(const QString& runtimeExe,
                                  const QString& scriptPath,
                                  const QString& workDir,
                                  const QString& host,
                                  int port,
                                  bool electronAsNode,
                                  const QString& configPath,
                                  QString* errOut) {
#ifdef Q_OS_WIN
    auto quoteArg = [](const QString& a) -> QString {
        QString s = a;
        s.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        return QStringLiteral("\"") + s + QStringLiteral("\"");
    };
    QString cmdLine = QStringLiteral("%1 %2 --host %3 --port %4")
                          .arg(quoteArg(QDir::toNativeSeparators(runtimeExe)),
                               quoteArg(QDir::toNativeSeparators(scriptPath)),
                               host)
                          .arg(port);
    if (!configPath.isEmpty()) {
        cmdLine += QStringLiteral(" --config %1").arg(quoteArg(QDir::toNativeSeparators(configPath)));
    }
    std::wstring cmdBuf = cmdLine.toStdWString();
    cmdBuf.push_back(L'\0');
    const std::wstring appPath = QDir::toNativeSeparators(runtimeExe).toStdWString();
    const std::wstring cwdPath = QDir::toNativeSeparators(workDir).toStdWString();

    std::vector<wchar_t> envBlock;
    LPVOID envPtr = nullptr;
    DWORD creationFlags = CREATE_NO_WINDOW | DETACHED_PROCESS;
    if (electronAsNode) {
        const QProcessEnvironment sysEnv = QProcessEnvironment::systemEnvironment();
        QStringList entries;
        for (const QString& key : sysEnv.keys()) {
            if (key.compare(QStringLiteral("ELECTRON_RUN_AS_NODE"), Qt::CaseInsensitive) == 0) continue;
            entries.append(key + QLatin1Char('=') + sysEnv.value(key));
        }
        entries.append(QStringLiteral("ELECTRON_RUN_AS_NODE=1"));
        std::sort(entries.begin(), entries.end(), [](const QString& a, const QString& b) {
            return a.compare(b, Qt::CaseInsensitive) < 0;
        });
        for (const QString& entry : entries) {
            const std::wstring w = entry.toStdWString();
            envBlock.insert(envBlock.end(), w.begin(), w.end());
            envBlock.push_back(L'\0');
        }
        envBlock.push_back(L'\0');
        envPtr = envBlock.data();
        creationFlags |= CREATE_UNICODE_ENVIRONMENT;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};

    const BOOL ok = CreateProcessW(
        appPath.c_str(),
        cmdBuf.data(),
        nullptr,
        nullptr,
        FALSE,
        creationFlags,
        envPtr,
        cwdPath.empty() ? nullptr : cwdPath.c_str(),
        &si,
        &pi);
    if (!ok) {
        if (errOut) {
            *errOut = QStringLiteral("后台启动本机 WorkBuddy 接入层失败（Win32 错误码 %1）")
                          .arg(static_cast<unsigned long>(GetLastError()));
        }
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    QStringList args{
        scriptPath,
        QStringLiteral("--host"), host,
        QStringLiteral("--port"), QString::number(port),
    };
    if (!configPath.isEmpty()) {
        args << QStringLiteral("--config") << configPath;
    }
    QProcess proc;
    proc.setProgram(runtimeExe);
    proc.setArguments(args);
    proc.setWorkingDirectory(workDir);
    if (electronAsNode) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("ELECTRON_RUN_AS_NODE"), QStringLiteral("1"));
        proc.setProcessEnvironment(env);
    }
    qint64 pid = 0;
    if (!proc.startDetached(&pid)) {
        if (errOut) {
            *errOut = QStringLiteral("后台启动本机 WorkBuddy 接入层失败（%1 %2）").arg(runtimeExe, scriptPath);
        }
        return false;
    }
    return true;
#endif
}

QString providerKeyName(ChatProvider p) {
    switch (p) {
        case ChatProvider::GoogleGemini: return QStringLiteral("gemini");
        case ChatProvider::AnthropicClaude: return QStringLiteral("anthropic");
        case ChatProvider::OpenAI: return QStringLiteral("openai");
        case ChatProvider::DeepSeek: return QStringLiteral("deepseek");
        case ChatProvider::DashScopeQwen: return QStringLiteral("dashscope");
        case ChatProvider::VolcengineDoubao: return QStringLiteral("doubao");
        case ChatProvider::MoonshotKimi: return QStringLiteral("moonshot");
        case ChatProvider::ZhipuGlm: return QStringLiteral("zhipu");
        case ChatProvider::TencentHunyuan: return QStringLiteral("hunyuan");
        case ChatProvider::BaiduQianfan: return QStringLiteral("qianfan");
        case ChatProvider::MiniMax: return QStringLiteral("minimax");
        case ChatProvider::LingyiYi: return QStringLiteral("yi");
        case ChatProvider::SiliconFlow: return QStringLiteral("siliconflow");
        case ChatProvider::XaiGrok: return QStringLiteral("grok");
        case ChatProvider::OpenRouter: return QStringLiteral("openrouter");
        case ChatProvider::OllamaLocal: return QStringLiteral("ollama");
        case ChatProvider::OpenAICompatible: return QStringLiteral("custom");
        case ChatProvider::WorkBuddyLocal: return QStringLiteral("workbuddy");
    }
    return QStringLiteral("gemini");
}

ChatProvider parseProviderKey(const QString& raw) {
    const QString s = raw.trimmed().toLower();
    if (s.contains("gemini") || s.contains("google")) return ChatProvider::GoogleGemini;
    if (s.contains("anthropic") || s.contains("claude")) return ChatProvider::AnthropicClaude;
    if (s == QStringLiteral("openai") || s.contains("chatgpt")) return ChatProvider::OpenAI;
    if (s.contains("deepseek")) return ChatProvider::DeepSeek;
    if (s.contains("dashscope") || s.contains("qwen") || s.contains("wanx")) return ChatProvider::DashScopeQwen;
    if (s.contains("doubao") || s.contains("volc") || s.contains("ark")) return ChatProvider::VolcengineDoubao;
    if (s.contains("moonshot") || s.contains("kimi")) return ChatProvider::MoonshotKimi;
    if (s.contains("zhipu") || s.contains("glm")) return ChatProvider::ZhipuGlm;
    if (s.contains("hunyuan") || s.contains("tencent")) return ChatProvider::TencentHunyuan;
    if (s.contains("qianfan") || s.contains("baidu") || s.contains("ernie")) return ChatProvider::BaiduQianfan;
    if (s.contains("minimax")) return ChatProvider::MiniMax;
    if (s == QStringLiteral("yi") || s.contains("lingyi")) return ChatProvider::LingyiYi;
    if (s.contains("silicon")) return ChatProvider::SiliconFlow;
    if (s.contains("grok") || s.contains("xai")) return ChatProvider::XaiGrok;
    if (s.contains("openrouter")) return ChatProvider::OpenRouter;
    if (s.contains("ollama")) return ChatProvider::OllamaLocal;
    if (s.contains("workbuddy")) return ChatProvider::WorkBuddyLocal;
    return ChatProvider::OpenAICompatible;
}

}  // namespace

std::vector<ChatProvider> LlmClient::allChatProviders() {
    return {
        ChatProvider::GoogleGemini,
        ChatProvider::AnthropicClaude,
        ChatProvider::OpenAI,
        ChatProvider::DeepSeek,
        ChatProvider::DashScopeQwen,
        ChatProvider::VolcengineDoubao,
        ChatProvider::MoonshotKimi,
        ChatProvider::ZhipuGlm,
        ChatProvider::TencentHunyuan,
        ChatProvider::BaiduQianfan,
        ChatProvider::MiniMax,
        ChatProvider::LingyiYi,
        ChatProvider::SiliconFlow,
        ChatProvider::XaiGrok,
        ChatProvider::OpenRouter,
        ChatProvider::OllamaLocal,
        ChatProvider::OpenAICompatible,
        ChatProvider::WorkBuddyLocal,
    };
}

bool LlmClient::providerRequiresApiKey(ChatProvider provider) {
    return provider != ChatProvider::OllamaLocal && provider != ChatProvider::WorkBuddyLocal;
}

QString LlmClient::sanitizeApiKey(const QString& raw) {
    QString s = raw.trimmed();
    // 清除浏览器复制常见的不可见零宽字符、BOM、换行与全角空格
    static const QRegularExpression kInvisibleRe(QStringLiteral("[\\r\\n\\t\\x{200B}\\x{200C}\\x{200D}\\x{FEFF}\\x{3000}]"));
    s.remove(kInvisibleRe);
    s = s.trimmed();
    if ((s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"'))) ||
        (s.startsWith(QLatin1Char('\'')) && s.endsWith(QLatin1Char('\'')))) {
        s = s.mid(1, s.size() - 2).trimmed();
    }
    if (s.startsWith(QStringLiteral("Bearer "), Qt::CaseInsensitive)) {
        s = s.mid(7).trimmed();
    }
    return s;
}

bool LlmClient::isOfficialDefaultBaseUrl(const QString& url) {
    const QString u = url.trimmed().toLower();
    if (u.isEmpty()) return true;
    static const char* kOfficialHosts[] = {
        "generativelanguage.googleapis.com",
        "api.anthropic.com",
        "api.openai.com",
        "api.deepseek.com",
        "dashscope.aliyuncs.com",
        "ark.cn-beijing.volces.com",
        "api.moonshot.cn",
        "open.bigmodel.cn",
        "api.hunyuan.cloud.tencent.com",
        "qianfan.baidubce.com",
        "api.minimax.chat",
        "api.minimaxi.com",
        "api.lingyiwanwu.com",
        "api.siliconflow.cn",
        "api.x.ai",
        "openrouter.ai",
        "127.0.0.1:11434",
        "localhost:11434",
        "127.0.0.1:18765",
        "localhost:18765",
        "image.pollinations.ai",
    };
    for (const char* host : kOfficialHosts) {
        if (u.contains(QString::fromLatin1(host))) return true;
    }
    const QUrl wbUrl(loadWorkBuddyBridgeSettings().baseUrl);
    const QString wbHost = wbUrl.host().toLower();
    if (!wbHost.isEmpty()) {
        const QString wbHostPort = wbUrl.port() > 0 ? QStringLiteral("%1:%2").arg(wbHost).arg(wbUrl.port()) : wbHost;
        if (u.contains(wbHostPort)) return true;
    }
    return false;
}

WorkBuddyBridgeSettings LlmClient::loadWorkBuddyBridgeSettings() {
    WorkBuddyBridgeSettings out;
    auto getEnvStr = [](const char* name) -> QString {
        const char* v = std::getenv(name);
        return (v && v[0] != '\0') ? QString::fromUtf8(v).trimmed() : QString();
    };

    QString host = QStringLiteral("127.0.0.1");
    int port = 18765;

    QString cfgPath = QStringLiteral("config/workbuddy.json");
    if (!QFileInfo::exists(cfgPath)) {
        QString projRoot;
        if (!findWorkBuddyScriptPath(&projRoot).isEmpty() && !projRoot.isEmpty()) {
            const QString rootCfg = projRoot + QStringLiteral("/config/workbuddy.json");
            if (QFileInfo::exists(rootCfg)) cfgPath = rootCfg;
        }
    }
    QFile f(cfgPath);
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
        const QString fh = obj.value(QStringLiteral("host")).toString().trimmed();
        if (!fh.isEmpty()) host = (fh == QStringLiteral("localhost")) ? QStringLiteral("127.0.0.1") : fh;
        const int fp = obj.value(QStringLiteral("port")).toInt(0);
        if (fp > 0 && fp <= 65535) port = fp;
        const QString ft = obj.value(QStringLiteral("proxyToken")).toString().trimmed();
        if (!ft.isEmpty() && !(ft.startsWith(QLatin1Char('<')) && ft.endsWith(QLatin1Char('>')))) {
            out.proxyToken = ft;
        }
        out.chatModel = obj.value(QStringLiteral("chatModel")).toString().trimmed();
        out.aigcModel = obj.value(QStringLiteral("aigcModel")).toString().trimmed();
        const int tm = obj.value(QStringLiteral("chatTimeoutMs")).toInt(0);
        if (tm >= 1000 && tm <= 600000) out.timeoutMs = tm;
    }

    const QString envHost = getEnvStr("WORKBUDDY_BRIDGE_HOST");
    if (!envHost.isEmpty()) host = (envHost == QStringLiteral("localhost")) ? QStringLiteral("127.0.0.1") : envHost;
    const QString envPort = getEnvStr("WORKBUDDY_BRIDGE_PORT");
    if (!envPort.isEmpty()) {
        bool ok = false;
        const int ep = envPort.toInt(&ok);
        if (ok && ep > 0 && ep <= 65535) port = ep;
    }
    const QString envUrl = getEnvStr("WORKBUDDY_BRIDGE_URL");
    if (!envUrl.isEmpty()) {
        out.baseUrl = trimTrailingSlash(envUrl);
    } else {
        out.baseUrl = QStringLiteral("http://%1:%2/v1").arg(host).arg(port);
    }

    const QString envToken = getEnvStr("WORKBUDDY_BRIDGE_TOKEN");
    if (!envToken.isEmpty()) out.proxyToken = envToken;
    const QString envChatModel = getEnvStr("WORKBUDDY_CHAT_MODEL");
    if (!envChatModel.isEmpty()) out.chatModel = envChatModel;
    const QString envAigcModel = getEnvStr("WORKBUDDY_AIGC_MODEL");
    if (!envAigcModel.isEmpty()) out.aigcModel = envAigcModel;
    const QString envTimeout = getEnvStr("WORKBUDDY_TIMEOUT_MS");
    if (!envTimeout.isEmpty()) {
        bool ok = false;
        const int et = envTimeout.toInt(&ok);
        if (ok && et >= 1000 && et <= 600000) out.timeoutMs = et;
    }
    return out;
}

bool LlmClient::ensureWorkBuddyBridgeRunning(const QString& baseUrl,
                                             QString* outError,
                                             bool autoStart) {
    const QString effective = baseUrl.trimmed().isEmpty()
                                  ? loadWorkBuddyBridgeSettings().baseUrl
                                  : baseUrl.trimmed();
    const QUrl url(effective);
    QString host = url.host().trimmed().toLower();
    if (host.isEmpty()) host = QStringLiteral("127.0.0.1");

    // 仅对本机回环地址执行自动探测与拉起；若用户指向远端地址则直接放行
    const bool isLoopback = (host == QLatin1String("127.0.0.1") ||
                             host == QLatin1String("localhost") ||
                             host == QLatin1String("::1"));
    if (!isLoopback) {
        return true;
    }
    if (host == QLatin1String("localhost")) host = QStringLiteral("127.0.0.1");
    const int port = (url.port(-1) > 0) ? url.port(-1) : 18765;

    // 1. 已在运行直接复用
    if (probeWorkBuddyHealthz(host, port, 1200)) {
        return true;
    }

    if (!autoStart || isWorkBuddyAutoStartDisabledByEnv()) {
        if (outError) {
            *outError = QStringLiteral("无法连接本机 WorkBuddy 接入层（%1），请启动 node tools/workbuddy_bridge.mjs")
                            .arg(effective);
        }
        return false;
    }

    // 2. 自动定位或释放内嵌的 workbuddy_bridge.mjs（无 tools/ 目录也可运行）
    QString projectRoot;
    const QString scriptPath = findWorkBuddyScriptPath(&projectRoot);
    if (scriptPath.isEmpty()) {
        if (outError) {
            *outError = QStringLiteral("未找到本机 WorkBuddy 接入层脚本 workbuddy_bridge.mjs，且内嵌资源释放失败；请检查目录写入权限或设置 WORKBUDDY_BRIDGE_SCRIPT");
        }
        return false;
    }
    const QString configPath = findWorkBuddyConfigPath(projectRoot);

    // 3. 构造运行时候选：支持 Node.js 18+ 与 WorkBuddy 自带 Electron 运行时（ELECTRON_RUN_AS_NODE=1）
    //    即使下载用户未安装 Node.js，只要本机安装了 WorkBuddy 桌面端即可零依赖一键启动。
    struct RuntimeCandidate {
        QString exe;
        bool electronAsNode = false;
    };
    std::vector<RuntimeCandidate> runtimes;
    const QString nodeExe = findNodeExecutable();
    const QString wbElectron = findWorkBuddyElectronExecutable();
    const bool preferElectron = isWorkBuddyEnvFlagTrue("WORKBUDDY_PREFER_ELECTRON");
    if (preferElectron) {
        if (!wbElectron.isEmpty()) runtimes.push_back({wbElectron, true});
        if (!nodeExe.isEmpty()) runtimes.push_back({nodeExe, false});
    } else {
        if (!nodeExe.isEmpty()) runtimes.push_back({nodeExe, false});
        if (!wbElectron.isEmpty()) runtimes.push_back({wbElectron, true});
    }

    if (runtimes.empty()) {
        if (outError) {
            *outError = QStringLiteral("未检测到本机安装的 WorkBuddy 桌面客户端（也未检测到 Node.js 18+）。请先在本机安装并登录 WorkBuddy 客户端，或在顶部切换其他模型 / 填写自定义接口地址。");
        }
        return false;
    }

    // 4. 依次尝试静默后台启动并轮询 /healthz 等待就绪（通常 < 1s）
    const QString workDir = projectRoot.isEmpty() ? QFileInfo(scriptPath).absolutePath() : projectRoot;
    QString lastSpawnErr;
    for (size_t i = 0; i < runtimes.size(); ++i) {
        const auto& rt = runtimes[i];
        const bool hasFallback = (i + 1 < runtimes.size());
        QString spawnErr;
        if (!spawnWorkBuddyBridgeDetached(rt.exe, scriptPath, workDir, host, port,
                                          rt.electronAsNode, configPath, &spawnErr)) {
            lastSpawnErr = spawnErr;
            continue;
        }
        const int waitBudgetMs = hasFallback ? 6000 : 10000;
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < waitBudgetMs) {
            waitQuietlyMs(150);
            if (probeWorkBuddyHealthz(host, port, 1200)) {
                return true;
            }
        }
        lastSpawnErr = QStringLiteral("已自动启动本机 WorkBuddy 接入层，但 %1 在 %2 秒内未就绪；请检查端口 %3 是否被占用")
                           .arg(effective)
                           .arg(waitBudgetMs / 1000.0, 0, 'f', 1)
                           .arg(port);
    }

    if (outError) {
        *outError = lastSpawnErr.isEmpty()
                        ? QStringLiteral("无法启动本机 WorkBuddy 接入层（%1），请确认已安装并登录 WorkBuddy 客户端").arg(effective)
                        : lastSpawnErr;
    }
    return false;
}

QString LlmClient::buildZhipuJwtToken(const QString& apiKey) {
    const QString clean = sanitizeApiKey(apiKey);
    const int dot = clean.indexOf(QLatin1Char('.'));
    if (dot <= 0 || dot >= clean.size() - 1) return QString();
    const QString id = clean.left(dot);
    const QString secret = clean.mid(dot + 1);

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 expMs = nowMs + 3600LL * 1000LL;

    const QByteArray headerJson = R"({"alg":"HS256","sign_type":"SIGN"})";
    QJsonObject payloadObj;
    payloadObj["api_key"] = id;
    payloadObj["exp"] = expMs;
    payloadObj["timestamp"] = nowMs;
    const QByteArray payloadJson = QJsonDocument(payloadObj).toJson(QJsonDocument::Compact);

    const QByteArray headerB64 = headerJson.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    const QByteArray payloadB64 = payloadJson.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    const QByteArray signingInput = headerB64 + "." + payloadB64;
    const QByteArray sig = QMessageAuthenticationCode::hash(signingInput, secret.toUtf8(), QCryptographicHash::Sha256);
    const QByteArray sigB64 = sig.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    return QString::fromLatin1(signingInput + "." + sigB64);
}

bool LlmClient::detectChatProvider(const QString& apiKey,
                                   const QString& baseUrl,
                                   ChatProvider* outProvider,
                                   QString* outReason) {
    const QString key = sanitizeApiKey(apiKey);
    const QString url = baseUrl.trimmed().toLower();

    auto setRes = [&](ChatProvider p, const QString& why) {
        if (outProvider) *outProvider = p;
        if (outReason) *outReason = why;
        return true;
    };

    // 1. 若当前 URL 是空或某家官方默认地址（而非第三方自定义中转站），优先依据新粘贴的 API Key 特征识别！
    //    防止上次保存的 Gemini 官方地址“锁死”后续粘贴的智谱 / Claude / 百度等新密钥。
    const bool urlIsOfficialOrEmpty = isOfficialDefaultBaseUrl(url);
    if (!key.isEmpty() && urlIsOfficialOrEmpty) {
        if (key.startsWith(QStringLiteral("AIza"))) {
            return setRes(ChatProvider::GoogleGemini, QStringLiteral("根据密钥特征 AIza... 识别为 Google Gemini"));
        }
        if (key.startsWith(QStringLiteral("sk-ant-"))) {
            return setRes(ChatProvider::AnthropicClaude, QStringLiteral("根据密钥特征 sk-ant-... 识别为 Anthropic Claude"));
        }
        if (key.startsWith(QStringLiteral("sk-or-"))) {
            return setRes(ChatProvider::OpenRouter, QStringLiteral("根据密钥特征 sk-or-... 识别为 OpenRouter"));
        }
        if (key.startsWith(QStringLiteral("xai-"))) {
            return setRes(ChatProvider::XaiGrok, QStringLiteral("根据密钥特征 xai-... 识别为 xAI Grok"));
        }
        if (key.startsWith(QStringLiteral("bce-v3/"))) {
            return setRes(ChatProvider::BaiduQianfan, QStringLiteral("根据密钥特征 bce-v3/... 识别为百度千帆 V2"));
        }
        static const QRegularExpression kZhipuKeyRe(QStringLiteral("^[0-9a-fA-F]{24,48}\\.[A-Za-z0-9_-]{10,64}$"));
        if (kZhipuKeyRe.match(key).hasMatch()) {
            return setRes(ChatProvider::ZhipuGlm, QStringLiteral("根据密钥格式识别为智谱清言 BigModel"));
        }
        if (key.startsWith(QStringLiteral("sk-proj-"))) {
            return setRes(ChatProvider::OpenAI, QStringLiteral("根据密钥特征 sk-proj-... 识别为 OpenAI"));
        }
    }

    // 2. 依据官方或中转 URL 精确识别
    if (!url.isEmpty()) {
        if (url.contains("googleapis.com") || url.contains("gemini")) {
            return setRes(ChatProvider::GoogleGemini, QStringLiteral("根据接口地址识别为 Google Gemini 原生 API"));
        }
        if (url.contains("anthropic.com") || url.contains("claude")) {
            return setRes(ChatProvider::AnthropicClaude, QStringLiteral("根据接口地址识别为 Anthropic Claude 原生 API"));
        }
        if (url.contains("deepseek.com")) {
            return setRes(ChatProvider::DeepSeek, QStringLiteral("根据接口地址识别为 DeepSeek"));
        }
        if (url.contains("dashscope.aliyuncs.com")) {
            return setRes(ChatProvider::DashScopeQwen, QStringLiteral("根据接口地址识别为阿里云百炼 · 通义千问"));
        }
        if (url.contains("volces.com")) {
            return setRes(ChatProvider::VolcengineDoubao, QStringLiteral("根据接口地址识别为字节火山方舟 · 豆包"));
        }
        if (url.contains("moonshot.cn")) {
            return setRes(ChatProvider::MoonshotKimi, QStringLiteral("根据接口地址识别为月之暗面 · Kimi"));
        }
        if (url.contains("bigmodel.cn")) {
            return setRes(ChatProvider::ZhipuGlm, QStringLiteral("根据接口地址识别为智谱清言 · GLM"));
        }
        if (url.contains("hunyuan.cloud.tencent.com")) {
            return setRes(ChatProvider::TencentHunyuan, QStringLiteral("根据接口地址识别为腾讯混元"));
        }
        if (url.contains("qianfan.baidubce.com")) {
            return setRes(ChatProvider::BaiduQianfan, QStringLiteral("根据接口地址识别为百度千帆 · 文心一言"));
        }
        if (url.contains("minimax.chat") || url.contains("minimaxi.com")) {
            return setRes(ChatProvider::MiniMax, QStringLiteral("根据接口地址识别为 MiniMax"));
        }
        if (url.contains("lingyiwanwu.com")) {
            return setRes(ChatProvider::LingyiYi, QStringLiteral("根据接口地址识别为零一万物"));
        }
        if (url.contains("siliconflow.cn")) {
            return setRes(ChatProvider::SiliconFlow, QStringLiteral("根据接口地址识别为硅基流动 SiliconFlow"));
        }
        if (url.contains("api.x.ai")) {
            return setRes(ChatProvider::XaiGrok, QStringLiteral("根据接口地址识别为 xAI Grok"));
        }
        if (url.contains("openrouter.ai")) {
            return setRes(ChatProvider::OpenRouter, QStringLiteral("根据接口地址识别为 OpenRouter"));
        }
        if (url.contains("localhost:11434") || url.contains("127.0.0.1:11434")) {
            return setRes(ChatProvider::OllamaLocal, QStringLiteral("根据本地端口 11434 识别为本地 Ollama（免 Key）"));
        }
        const QUrl wbUrl(loadWorkBuddyBridgeSettings().baseUrl);
        const QString wbHostPort = wbUrl.port() > 0
                                       ? QStringLiteral("%1:%2").arg(wbUrl.host().toLower()).arg(wbUrl.port())
                                       : wbUrl.host().toLower();
        if (url.contains("workbuddy") || url.contains("127.0.0.1:18765") || url.contains("localhost:18765") ||
            (!wbHostPort.isEmpty() && url.contains(wbHostPort))) {
            return setRes(ChatProvider::WorkBuddyLocal, QStringLiteral("根据本机反代地址识别为本机 WorkBuddy 接入层"));
        }
        if (url.contains("api.openai.com")) {
            return setRes(ChatProvider::OpenAI, QStringLiteral("根据接口地址识别为 OpenAI 官方 API"));
        }
    }
    return false;
}

bool LlmClient::detectAigcProvider(const QString& apiKey,
                                   const QString& baseUrl,
                                   AigcProvider* outProvider,
                                   QString* outReason) {
    const QString key = sanitizeApiKey(apiKey);
    const QString url = baseUrl.trimmed().toLower();
    auto setRes = [&](AigcProvider p, const QString& why) {
        if (outProvider) *outProvider = p;
        if (outReason) *outReason = why;
        return true;
    };

    if (key.isEmpty() && url.isEmpty()) {
        return setRes(AigcProvider::PollinationsFreeAI, QStringLiteral("未填密钥，自动选用免 Key 实时扩散生图"));
    }

    // 1. 优先识别高辨识度 API Key（当 URL 为空或官方默认地址时，绝不被历史残留的 Gemini/OpenAI 地址拦截！）
    const bool urlIsOfficialOrEmpty = isOfficialDefaultBaseUrl(url);
    static const QRegularExpression kZhipuKeyRe(QStringLiteral("^[0-9a-fA-F]{24,48}\\.[A-Za-z0-9_-]{10,64}$"));
    if (!key.isEmpty() && urlIsOfficialOrEmpty) {
        if (kZhipuKeyRe.match(key).hasMatch()) {
            if (url.contains("bigmodel.cn") && url.contains("images")) {
                return setRes(AigcProvider::ZhipuCogView, QStringLiteral("智能识别：智谱 CogView 生图接口"));
            }
            return setRes(AigcProvider::ZhipuCogVideoX, QStringLiteral("智能识别：智谱 CogVideoX-Flash 真 AI 视频 MP4（免费）"));
        }
        if (key.startsWith(QStringLiteral("AIza"))) {
            return setRes(AigcProvider::GeminiNativeImage, QStringLiteral("智能识别：Google Gemini 原生图像生成接口"));
        }
        if (key.startsWith(QStringLiteral("sk-proj-"))) {
            return setRes(AigcProvider::OpenAICompatible, QStringLiteral("智能识别：OpenAI 图像生成接口"));
        }
    }

    // 2. 依据接口 URL 识别
    if (url.contains("bigmodel.cn")) {
        if (url.contains("images")) {
            return setRes(AigcProvider::ZhipuCogView, QStringLiteral("智能识别：智谱 CogView 生图接口"));
        }
        return setRes(AigcProvider::ZhipuCogVideoX, QStringLiteral("智能识别：智谱 CogVideoX 真 AI 视频 MP4（免费）"));
    }
    if (url.contains("googleapis.com") || url.contains("gemini")) {
        return setRes(AigcProvider::GeminiNativeImage, QStringLiteral("智能识别：Google Gemini 原生图像生成接口"));
    }
    if (url.contains("dashscope.aliyuncs.com")) {
        if (url.contains("video")) {
            return setRes(AigcProvider::DashScopeWanxVideo, QStringLiteral("智能识别：阿里云通义万相 Wanx 真 AI 视频接口"));
        }
        return setRes(AigcProvider::DashScopeWanx, QStringLiteral("智能识别：阿里云百炼通义万相 Wanx 生图接口"));
    }
    if (url.contains("volces.com") || url.contains("seedream") || url.contains("seedance")) {
        if (url.contains("contents/generations") || url.contains("seedance")) {
            return setRes(AigcProvider::VolcengineSeedance, QStringLiteral("智能识别：字节豆包 Seedance 真 AI 视频接口"));
        }
        return setRes(AigcProvider::VolcengineSeedream, QStringLiteral("智能识别：字节火山方舟豆包 Seedream 生图接口"));
    }
    if (url.contains("siliconflow.cn")) {
        if (url.contains("video")) {
            return setRes(AigcProvider::SiliconFlowWanVideo, QStringLiteral("智能识别：硅基流动 Wan2.1 真 AI 视频接口"));
        }
        return setRes(AigcProvider::SiliconFlowFlux, QStringLiteral("智能识别：硅基流动 FLUX 生图接口"));
    }
    const QUrl wbUrl(loadWorkBuddyBridgeSettings().baseUrl);
    const QString wbHostPort = wbUrl.port() > 0
                                   ? QStringLiteral("%1:%2").arg(wbUrl.host().toLower()).arg(wbUrl.port())
                                   : wbUrl.host().toLower();
    if (url.contains("workbuddy") || url.contains("127.0.0.1:18765") || url.contains("localhost:18765") ||
        (!wbHostPort.isEmpty() && url.contains(wbHostPort))) {
        return setRes(AigcProvider::WorkBuddyLocal, QStringLiteral("智能识别：本机 WorkBuddy 反向代理接入层"));
    }
    if (url.contains("openai.com") || !url.isEmpty()) {
        return setRes(AigcProvider::OpenAICompatible, QStringLiteral("智能识别：OpenAI / 兼容中转生图接口"));
    }
    return false;
}

QString LlmClient::defaultAigcBaseUrl(AigcProvider provider) {
    switch (provider) {
        case AigcProvider::PollinationsFreeAI: return QStringLiteral("https://image.pollinations.ai");
        case AigcProvider::ZhipuCogVideoX: return QStringLiteral("https://open.bigmodel.cn/api/paas/v4/videos/generations");
        case AigcProvider::DashScopeWanxVideo:
            return QStringLiteral("https://dashscope.aliyuncs.com/api/v1/services/aigc/video-generation/video-synthesis");
        case AigcProvider::SiliconFlowWanVideo: return QStringLiteral("https://api.siliconflow.cn/v1/video/submit");
        case AigcProvider::VolcengineSeedance:
            return QStringLiteral("https://ark.cn-beijing.volces.com/api/v3/contents/generations/tasks");
        case AigcProvider::GeminiNativeImage: return QStringLiteral("https://generativelanguage.googleapis.com");
        case AigcProvider::ZhipuCogView: return QStringLiteral("https://open.bigmodel.cn/api/paas/v4/images/generations");
        case AigcProvider::DashScopeWanx:
            return QStringLiteral("https://dashscope.aliyuncs.com/api/v1/services/aigc/text2image/image-synthesis");
        case AigcProvider::VolcengineSeedream: return QStringLiteral("https://ark.cn-beijing.volces.com/api/v3/images/generations");
        case AigcProvider::SiliconFlowFlux: return QStringLiteral("https://api.siliconflow.cn/v1/images/generations");
        case AigcProvider::OpenAICompatible: return QStringLiteral("https://api.openai.com/v1/images/generations");
        case AigcProvider::WorkBuddyLocal: return loadWorkBuddyBridgeSettings().baseUrl;
    }
    return QString();
}

QStringList LlmClient::presetAigcModels(AigcProvider provider) {
    switch (provider) {
        case AigcProvider::PollinationsFreeAI:
            return {QStringLiteral("flux + 2.5D物理动效 (免Key)"), QStringLiteral("turbo + 2.5D物理动效 (免Key)")};
        case AigcProvider::ZhipuCogVideoX:
            return {QStringLiteral("cogvideox-flash"), QStringLiteral("cogvideox-2"), QStringLiteral("cogvideox")};
        case AigcProvider::DashScopeWanxVideo:
            return {QStringLiteral("wanx2.1-t2v-turbo"), QStringLiteral("wanx2.1-t2v-plus")};
        case AigcProvider::SiliconFlowWanVideo:
            return {QStringLiteral("Wan-AI/Wan2.1-T2V-14B-Turbo"), QStringLiteral("Wan-AI/Wan2.1-T2V-14B")};
        case AigcProvider::VolcengineSeedance:
            return {QStringLiteral("doubao-seedance-1-0-lite-t2v-250428"), QStringLiteral("doubao-seedance-1-0-pro-250528")};
        case AigcProvider::GeminiNativeImage:
            return {QStringLiteral("gemini-2.5-flash-image"),
                    QStringLiteral("gemini-3.1-flash-image"),
                    QStringLiteral("gemini-2.0-flash-preview-image-generation")};
        case AigcProvider::ZhipuCogView:
            return {QStringLiteral("cogview-3-flash"), QStringLiteral("cogview-4-250304"), QStringLiteral("cogview-3-plus")};
        case AigcProvider::DashScopeWanx:
            return {QStringLiteral("wanx2.1-t2i-turbo"), QStringLiteral("wanx2.1-t2i-plus"), QStringLiteral("wanx-v1")};
        case AigcProvider::VolcengineSeedream:
            return {QStringLiteral("doubao-seedream-3-0-t2i-250415"), QStringLiteral("doubao-seedream-3-0-t2i")};
        case AigcProvider::SiliconFlowFlux:
            return {QStringLiteral("black-forest-labs/FLUX.1-schnell"),
                    QStringLiteral("black-forest-labs/FLUX.1-dev"),
                    QStringLiteral("Kwai-Kolors/Kolors")};
        case AigcProvider::OpenAICompatible:
            return {QStringLiteral("gpt-image-1"), QStringLiteral("dall-e-3"), QStringLiteral("dall-e-2")};
        case AigcProvider::WorkBuddyLocal: {
            QStringList models{
                QStringLiteral("hunyuan-image-alpha"),
                QStringLiteral("hunyuan-image-v3.0"),
                QStringLiteral("hy-image-3.5"),
                QStringLiteral("kling-video-v3"),
                QStringLiteral("minimax-video-h3"),
                QStringLiteral("deepseek-v4.1-flash"),
                QStringLiteral("hy4.1-flash"),
            };
            const QString configured = loadWorkBuddyBridgeSettings().aigcModel;
            if (!configured.isEmpty()) {
                models.removeAll(configured);
                models.prepend(configured);
            }
            return models;
        }
    }
    return {QStringLiteral("flux")};
}

QString LlmClient::aigcProviderDisplayName(AigcProvider provider) {
    switch (provider) {
        case AigcProvider::PollinationsFreeAI: return QStringLiteral("免Key 实时AI生图 + 2.5D物理动效");
        case AigcProvider::ZhipuCogVideoX: return QStringLiteral("🎬 智谱 CogVideoX-Flash (免费真视频MP4)");
        case AigcProvider::DashScopeWanxVideo: return QStringLiteral("🎬 阿里云通义万相 Wanx 2.1 (真视频MP4)");
        case AigcProvider::SiliconFlowWanVideo: return QStringLiteral("🎬 硅基流动 Wan2.1 (真视频MP4)");
        case AigcProvider::VolcengineSeedance: return QStringLiteral("🎬 字节豆包 Seedance (真视频MP4)");
        case AigcProvider::GeminiNativeImage: return QStringLiteral("Google Gemini 原生AI生图 + 2.5D动效");
        case AigcProvider::ZhipuCogView: return QStringLiteral("智谱 CogView-3-Flash (免费AI生图)");
        case AigcProvider::DashScopeWanx: return QStringLiteral("阿里云通义万相 Wanx (AI生图)");
        case AigcProvider::VolcengineSeedream: return QStringLiteral("字节豆包 Seedream (火山方舟生图)");
        case AigcProvider::SiliconFlowFlux: return QStringLiteral("硅基流动 FLUX (AI生图)");
        case AigcProvider::OpenAICompatible: return QStringLiteral("OpenAI 兼容 (DALL-E / 中转)");
        case AigcProvider::WorkBuddyLocal: return QStringLiteral("本机 WorkBuddy 接入层 (生图/生视频/分镜)");
    }
    return QStringLiteral("免Key 实时AI生图 + 2.5D物理动效");
}

ModelListResult LlmClient::listAigcModels(AigcProvider provider,
                                          const QString& baseUrl,
                                          const QString& apiKey) {
    ModelListResult out;
    if (provider == AigcProvider::PollinationsFreeAI) {
        out.ok = true;
        out.models = presetAigcModels(provider);
        out.message = QStringLiteral("Pollinations 免费扩散引擎已就绪（免 Key 直连）");
        return out;
    }
    const QString key = (provider == AigcProvider::WorkBuddyLocal && sanitizeApiKey(apiKey).isEmpty())
                            ? loadWorkBuddyBridgeSettings().proxyToken
                            : sanitizeApiKey(apiKey);
    if (provider != AigcProvider::WorkBuddyLocal && key.isEmpty()) {
        out.message = QStringLiteral("请先填入 API Key 再拉取在线视觉模型列表");
        return out;
    }

    // 防止残留的其他厂商官方默认地址（例如从 Gemini 切到智谱时留下的 googleapis.com）导致发错域名引发 HTTP 401！
    const QString defUrl = defaultAigcBaseUrl(provider);
    QString effectiveBase = baseUrl.trimmed();
    if (effectiveBase.isEmpty()) {
        effectiveBase = defUrl;
    } else if (isOfficialDefaultBaseUrl(effectiveBase)) {
        const QString defHost = QUrl(defUrl).host().toLower();
        const QString effHost = QUrl(effectiveBase).host().toLower();
        if (!defHost.isEmpty() && effHost != defHost) {
            effectiveBase = defUrl;
        }
    }

    if (provider == AigcProvider::GeminiNativeImage) {
        const QString url = buildGeminiModelsUrl(effectiveBase);
        QNetworkRequest req{QUrl(url)};
        req.setRawHeader("x-goog-api-key", key.toUtf8());
        HttpResult hr = runHttpSync(req, nullptr, 15000);
        out.httpStatus = hr.httpStatus;
        out.elapsedMs = hr.elapsedMs;
        if (!hr.ok) {
            out.message = hr.errorText;
            return out;
        }
        QJsonArray arr = QJsonDocument::fromJson(hr.body).object()["models"].toArray();
        QStringList imgModels;
        QStringList otherGemini;
        for (const QJsonValue& mv : arr) {
            QString name = mv.toObject()["name"].toString();
            if (name.startsWith(QStringLiteral("models/"))) name = name.mid(7);
            const QString lower = name.toLower();
            if (lower.contains("image") && lower.contains("gemini")) {
                imgModels.append(name);
            } else if (lower.contains("gemini") && lower.contains("flash")) {
                otherGemini.append(name);
            }
        }
        auto descCmp = [](const QString& a, const QString& b) { return a > b; };
        std::sort(imgModels.begin(), imgModels.end(), descCmp);
        out.models = imgModels + presetAigcModels(provider) + otherGemini;
        out.models.removeDuplicates();
        out.ok = true;
        out.message = QStringLiteral("Gemini 视觉接口连通（%1 ms），已识别 %2 个图像生成模型")
                          .arg(hr.elapsedMs)
                          .arg(imgModels.size());
        return out;
    }

    // 其余 OpenAI 兼容视觉接口尝试 GET /models 并筛选图像/视频模型
    QString cleanBase = trimTrailingSlash(effectiveBase);
    for (const QString& suffix : {QStringLiteral("/images/generations"),
                                  QStringLiteral("/videos/generations"),
                                  QStringLiteral("/video/submit"),
                                  QStringLiteral("/contents/generations/tasks")}) {
        if (cleanBase.endsWith(suffix)) cleanBase.chop(suffix.size());
    }
    const QString url = buildOpenAiModelsUrl(cleanBase);
    if (provider == AigcProvider::WorkBuddyLocal) {
        QString bridgeErr;
        if (!ensureWorkBuddyBridgeRunning(cleanBase, &bridgeErr)) {
            out.models = presetAigcModels(provider);
            out.httpStatus = 0;
            out.message = bridgeErr;
            return out;
        }
        QNetworkRequest req{QUrl(url)};
        if (!key.isEmpty()) {
            req.setRawHeader("Authorization", QByteArray("Bearer ") + key.toUtf8());
        }
        HttpResult hr = runHttpSync(req, nullptr, 15000);
        out.httpStatus = hr.httpStatus;
        out.elapsedMs = hr.elapsedMs;
        if (!hr.ok) {
            out.models = presetAigcModels(provider);
            if (hr.httpStatus == 0) {
                out.message = QStringLiteral("无法连接本机 WorkBuddy 接入层（%1），请确认 Node.js 可用且端口未被占用（%2）")
                                  .arg(cleanBase, hr.errorText);
            } else {
                out.message = QStringLiteral("本机 WorkBuddy 接入层返回异常：%1").arg(hr.errorText);
            }
            return out;
        }
        QJsonArray arr = QJsonDocument::fromJson(hr.body).object()["data"].toArray();
        QStringList mediaModels;
        QStringList chatModels;
        for (const QJsonValue& mv : arr) {
            const QJsonObject mo = mv.toObject();
            const QString id = mo["id"].toString().trimmed();
            if (id.isEmpty()) continue;
            const QJsonArray caps = mo["capabilities"].toArray();
            bool isMedia = false;
            for (const QJsonValue& cv : caps) {
                const QString c = cv.toString();
                if (c == QLatin1String("text-to-image") || c == QLatin1String("text-to-video")) {
                    isMedia = true;
                    break;
                }
            }
            if (isMedia) mediaModels.append(id);
            else chatModels.append(id);
        }
        out.models = mediaModels + chatModels;
        out.models.removeDuplicates();
        out.ok = true;
        out.message = QStringLiteral("本机 WorkBuddy 接入层连通（%1 ms），已拉取 %2 个媒体模型与 %3 个分镜对话模型")
                          .arg(hr.elapsedMs)
                          .arg(mediaModels.size())
                          .arg(chatModels.size());
        return out;
    }
    const bool isZhipu = (provider == AigcProvider::ZhipuCogVideoX || provider == AigcProvider::ZhipuCogView);
    auto doModelsReq = [&](const QString& token) {
        QNetworkRequest req{QUrl(url)};
        req.setRawHeader("Authorization", QByteArray("Bearer ") + token.toUtf8());
        return runHttpSync(req, nullptr, 15000);
    };
    HttpResult hr = doModelsReq(key);
    if (!hr.ok && hr.httpStatus == 401 && isZhipu) {
        const QString jwt = buildZhipuJwtToken(key);
        if (!jwt.isEmpty()) hr = doModelsReq(jwt);
    }
    // 智谱部分账号/免费档不支持 /models 枚举，回退用极轻量 glm-4-flash 对话探测验证密钥有效性
    if (!hr.ok && isZhipu) {
        const QString chatUrl = buildOpenAiChatUrl(cleanBase);
        auto doPing = [&](const QString& token) {
            QNetworkRequest preq{QUrl(chatUrl)};
            preq.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            preq.setRawHeader("Authorization", QByteArray("Bearer ") + token.toUtf8());
            QJsonObject msg;
            msg["role"] = "user";
            msg["content"] = "hi";
            QJsonObject pb;
            pb["model"] = "glm-4-flash";
            pb["messages"] = QJsonArray{msg};
            pb["max_tokens"] = 1;
            QByteArray pl = QJsonDocument(pb).toJson(QJsonDocument::Compact);
            return runHttpSync(preq, &pl, 15000);
        };
        HttpResult pr = doPing(key);
        if (!pr.ok && pr.httpStatus == 401) {
            const QString jwt = buildZhipuJwtToken(key);
            if (!jwt.isEmpty()) pr = doPing(jwt);
        }
        if (pr.ok) {
            out.ok = true;
            out.httpStatus = pr.httpStatus;
            out.elapsedMs = pr.elapsedMs;
            out.models = presetAigcModels(provider);
            out.message = QStringLiteral("智谱 BigModel 密钥验证通过（%1 ms），已载入官方视觉模型（含免费 cogvideox-flash / cogview-3-flash）")
                              .arg(pr.elapsedMs);
            return out;
        }
        hr = pr;
    }

    out.httpStatus = hr.httpStatus;
    out.elapsedMs = hr.elapsedMs;
    if (!hr.ok) {
        out.models = presetAigcModels(provider);
        if (hr.httpStatus == 401 && isZhipu) {
            out.message = QStringLiteral("智谱鉴权失败（%1）· 请检查：① Key 是否为智谱开放平台标准「通用 API Key」（编程套餐 Key 需改接口地址为 /api/coding/paas/v4 且不支持视频）；② 账号是否已实名且 Key 未删除")
                              .arg(hr.errorText);
        } else {
            out.message = QStringLiteral("该平台未开放 /models 枚举（%1），已载入官方视觉模型清单").arg(hr.errorText);
        }
        return out;
    }
    QJsonArray arr = QJsonDocument::fromJson(hr.body).object()["data"].toArray();
    QStringList visual;
    for (const QJsonValue& mv : arr) {
        const QString id = mv.toObject()["id"].toString().trimmed();
        const QString lower = id.toLower();
        if (lower.contains("flux") || lower.contains("dall") || lower.contains("image") ||
            lower.contains("cogview") || lower.contains("cogvideo") || lower.contains("wanx") ||
            lower.contains("wan2") || lower.contains("seedance") || lower.contains("video") ||
            lower.contains("seedream") || lower.contains("kolors") || lower.contains("sdxl")) {
            visual.append(id);
        }
    }
    out.models = presetAigcModels(provider) + visual;
    out.models.removeDuplicates();
    out.ok = true;
    out.message = QStringLiteral("接口连通（%1 ms），已载入 %2 个视觉生成模型")
                      .arg(hr.elapsedMs)
                      .arg(out.models.size());
    return out;
}

QString LlmClient::defaultBaseUrl(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::GoogleGemini:
            return QStringLiteral("https://generativelanguage.googleapis.com");
        case ChatProvider::AnthropicClaude:
            return QStringLiteral("https://api.anthropic.com");
        case ChatProvider::OpenAI:
            return QStringLiteral("https://api.openai.com/v1");
        case ChatProvider::DeepSeek:
            return QStringLiteral("https://api.deepseek.com/v1");
        case ChatProvider::DashScopeQwen:
            return QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1");
        case ChatProvider::VolcengineDoubao:
            return QStringLiteral("https://ark.cn-beijing.volces.com/api/v3");
        case ChatProvider::MoonshotKimi:
            return QStringLiteral("https://api.moonshot.cn/v1");
        case ChatProvider::ZhipuGlm:
            return QStringLiteral("https://open.bigmodel.cn/api/paas/v4");
        case ChatProvider::TencentHunyuan:
            return QStringLiteral("https://api.hunyuan.cloud.tencent.com/v1");
        case ChatProvider::BaiduQianfan:
            return QStringLiteral("https://qianfan.baidubce.com/v2");
        case ChatProvider::MiniMax:
            return QStringLiteral("https://api.minimax.chat/v1");
        case ChatProvider::LingyiYi:
            return QStringLiteral("https://api.lingyiwanwu.com/v1");
        case ChatProvider::SiliconFlow:
            return QStringLiteral("https://api.siliconflow.cn/v1");
        case ChatProvider::XaiGrok:
            return QStringLiteral("https://api.x.ai/v1");
        case ChatProvider::OpenRouter:
            return QStringLiteral("https://openrouter.ai/api/v1");
        case ChatProvider::OllamaLocal:
            return QStringLiteral("http://localhost:11434/v1");
        case ChatProvider::OpenAICompatible:
            return QStringLiteral("https://api.openai.com/v1");
        case ChatProvider::WorkBuddyLocal:
            return loadWorkBuddyBridgeSettings().baseUrl;
    }
    return QStringLiteral("https://generativelanguage.googleapis.com");
}

QString LlmClient::defaultModel(ChatProvider provider) {
    const QStringList list = presetModels(provider);
    return list.isEmpty() ? QStringLiteral("gemini-2.5-flash") : list.first();
}

QStringList LlmClient::presetModels(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::GoogleGemini:
            return {QStringLiteral("gemini-3.5-flash-lite"),
                    QStringLiteral("gemini-3.1-flash-lite"),
                    QStringLiteral("gemini-2.5-flash"),
                    QStringLiteral("gemini-2.5-pro"),
                    QStringLiteral("gemini-2.0-flash")};
        case ChatProvider::AnthropicClaude:
            return {QStringLiteral("claude-sonnet-4-5"),
                    QStringLiteral("claude-opus-4-1"),
                    QStringLiteral("claude-3-7-sonnet-latest"),
                    QStringLiteral("claude-3-5-haiku-latest")};
        case ChatProvider::OpenAI:
            return {QStringLiteral("gpt-4o-mini"),
                    QStringLiteral("gpt-4o"),
                    QStringLiteral("gpt-4.1-mini"),
                    QStringLiteral("gpt-4.1"),
                    QStringLiteral("o4-mini")};
        case ChatProvider::DeepSeek:
            return {QStringLiteral("deepseek-chat"), QStringLiteral("deepseek-reasoner")};
        case ChatProvider::DashScopeQwen:
            return {QStringLiteral("qwen-plus"), QStringLiteral("qwen-max"),
                    QStringLiteral("qwen-turbo"), QStringLiteral("qwen-long")};
        case ChatProvider::VolcengineDoubao:
            return {QStringLiteral("doubao-1-5-pro-32k-250115"),
                    QStringLiteral("doubao-1-5-lite-32k-250115"),
                    QStringLiteral("deepseek-r1-250120")};
        case ChatProvider::MoonshotKimi:
            return {QStringLiteral("moonshot-v1-8k"),
                    QStringLiteral("moonshot-v1-32k"),
                    QStringLiteral("moonshot-v1-128k"),
                    QStringLiteral("kimi-latest")};
        case ChatProvider::ZhipuGlm:
            return {QStringLiteral("glm-4-flash"), QStringLiteral("glm-4-plus"),
                    QStringLiteral("glm-4-air"), QStringLiteral("glm-z1-flash")};
        case ChatProvider::TencentHunyuan:
            return {QStringLiteral("hunyuan-turbos-latest"),
                    QStringLiteral("hunyuan-pro"),
                    QStringLiteral("hunyuan-lite")};
        case ChatProvider::BaiduQianfan:
            return {QStringLiteral("ernie-4.5-turbo-128k"),
                    QStringLiteral("ernie-4.0-8k"),
                    QStringLiteral("ernie-speed-128k")};
        case ChatProvider::MiniMax:
            return {QStringLiteral("MiniMax-Text-01"), QStringLiteral("abab6.5s-chat")};
        case ChatProvider::LingyiYi:
            return {QStringLiteral("yi-lightning"), QStringLiteral("yi-large"), QStringLiteral("yi-medium")};
        case ChatProvider::SiliconFlow:
            return {QStringLiteral("Qwen/Qwen2.5-7B-Instruct"),
                    QStringLiteral("deepseek-ai/DeepSeek-V3"),
                    QStringLiteral("deepseek-ai/DeepSeek-R1"),
                    QStringLiteral("THUDM/glm-4-9b-chat")};
        case ChatProvider::XaiGrok:
            return {QStringLiteral("grok-3-mini"), QStringLiteral("grok-3"), QStringLiteral("grok-2-latest")};
        case ChatProvider::OpenRouter:
            return {QStringLiteral("google/gemini-2.5-flash"),
                    QStringLiteral("anthropic/claude-sonnet-4"),
                    QStringLiteral("openai/gpt-4o-mini"),
                    QStringLiteral("deepseek/deepseek-chat-v3-0324")};
        case ChatProvider::OllamaLocal:
            return {QStringLiteral("qwen2.5:7b"), QStringLiteral("deepseek-r1:7b"),
                    QStringLiteral("llama3.2"), QStringLiteral("gemma3:4b")};
        case ChatProvider::OpenAICompatible:
            return {QStringLiteral("gpt-4o-mini"), QStringLiteral("gemini-2.5-flash"),
                    QStringLiteral("claude-sonnet-4-5"), QStringLiteral("deepseek-chat")};
        case ChatProvider::WorkBuddyLocal: {
            QStringList models{
                QStringLiteral("deepseek-v4.1-flash"),
                QStringLiteral("hy4.1-flash"),
                QStringLiteral("glm-5.3-flash"),
                QStringLiteral("kimi-k3.2-flash"),
                QStringLiteral("qwen4-max"),
                QStringLiteral("minimax-m4"),
            };
            const QString configured = loadWorkBuddyBridgeSettings().chatModel;
            if (!configured.isEmpty()) {
                models.removeAll(configured);
                models.prepend(configured);
            }
            return models;
        }
    }
    return {QStringLiteral("gemini-2.5-flash")};
}

QString LlmClient::providerDisplayName(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::GoogleGemini: return QStringLiteral("Google Gemini (原生 API)");
        case ChatProvider::AnthropicClaude: return QStringLiteral("Anthropic Claude (原生 API)");
        case ChatProvider::OpenAI: return QStringLiteral("OpenAI (ChatGPT / GPT)");
        case ChatProvider::DeepSeek: return QStringLiteral("DeepSeek (深度求索)");
        case ChatProvider::DashScopeQwen: return QStringLiteral("阿里云百炼 · 通义千问");
        case ChatProvider::VolcengineDoubao: return QStringLiteral("字节火山方舟 · 豆包");
        case ChatProvider::MoonshotKimi: return QStringLiteral("月之暗面 · Kimi");
        case ChatProvider::ZhipuGlm: return QStringLiteral("智谱清言 · GLM");
        case ChatProvider::TencentHunyuan: return QStringLiteral("腾讯混元 (Hunyuan)");
        case ChatProvider::BaiduQianfan: return QStringLiteral("百度千帆 · 文心一言");
        case ChatProvider::MiniMax: return QStringLiteral("MiniMax (海螺大模型)");
        case ChatProvider::LingyiYi: return QStringLiteral("零一万物 (Yi)");
        case ChatProvider::SiliconFlow: return QStringLiteral("硅基流动 (SiliconFlow)");
        case ChatProvider::XaiGrok: return QStringLiteral("xAI Grok");
        case ChatProvider::OpenRouter: return QStringLiteral("OpenRouter (聚合全部模型)");
        case ChatProvider::OllamaLocal: return QStringLiteral("本地 Ollama (免 Key 离线)");
        case ChatProvider::OpenAICompatible: return QStringLiteral("自定义 OpenAI 兼容 / OneAPI");
        case ChatProvider::WorkBuddyLocal: return QStringLiteral("本机 WorkBuddy 接入层 (本地反代)");
    }
    return QStringLiteral("Google Gemini");
}

ChatEndpointConfig LlmClient::loadSavedConfig() {
    ChatEndpointConfig cfg;
    cfg.provider = ChatProvider::GoogleGemini;
    cfg.apiBaseUrl = defaultBaseUrl(cfg.provider).toStdString();
    cfg.modelName = defaultModel(cfg.provider).toStdString();
    cfg.imageModelName = "gemini-2.5-flash-image";

    auto getEnvStr = [](const char* name) -> std::string {
        const char* v = std::getenv(name);
        return (v && v[0] != '\0') ? std::string(v) : std::string();
    };

    struct EnvMap {
        const char* envKey;
        const char* envBase;
        ChatProvider provider;
    };
    static const EnvMap kEnvs[] = {
        {"GEMINI_API_KEY", "GEMINI_BASE_URL", ChatProvider::GoogleGemini},
        {"GOOGLE_API_KEY", "GEMINI_BASE_URL", ChatProvider::GoogleGemini},
        {"ANTHROPIC_API_KEY", "ANTHROPIC_BASE_URL", ChatProvider::AnthropicClaude},
        {"DEEPSEEK_API_KEY", nullptr, ChatProvider::DeepSeek},
        {"DASHSCOPE_API_KEY", nullptr, ChatProvider::DashScopeQwen},
        {"ARK_API_KEY", nullptr, ChatProvider::VolcengineDoubao},
        {"MOONSHOT_API_KEY", nullptr, ChatProvider::MoonshotKimi},
        {"ZHIPU_API_KEY", nullptr, ChatProvider::ZhipuGlm},
        {"HUNYUAN_API_KEY", nullptr, ChatProvider::TencentHunyuan},
        {"QIANFAN_API_KEY", nullptr, ChatProvider::BaiduQianfan},
        {"MINIMAX_API_KEY", nullptr, ChatProvider::MiniMax},
        {"YI_API_KEY", nullptr, ChatProvider::LingyiYi},
        {"SILICONFLOW_API_KEY", nullptr, ChatProvider::SiliconFlow},
        {"XAI_API_KEY", nullptr, ChatProvider::XaiGrok},
        {"OPENROUTER_API_KEY", nullptr, ChatProvider::OpenRouter},
        {"OPENAI_API_KEY", "OPENAI_BASE_URL", ChatProvider::OpenAI},
    };
    for (const auto& em : kEnvs) {
        const std::string k = getEnvStr(em.envKey);
        if (!k.empty()) {
            cfg.provider = em.provider;
            cfg.apiKey = k;
            cfg.apiBaseUrl = defaultBaseUrl(em.provider).toStdString();
            cfg.modelName = defaultModel(em.provider).toStdString();
            if (em.envBase) {
                const std::string b = getEnvStr(em.envBase);
                if (!b.empty()) cfg.apiBaseUrl = b;
            }
            break;
        }
    }

    if (const QString wbUrl = getEnvStr("WORKBUDDY_BRIDGE_URL").empty() ? QString() : QString::fromStdString(getEnvStr("WORKBUDDY_BRIDGE_URL"));
        !wbUrl.isEmpty() && cfg.apiKey.empty()) {
        const WorkBuddyBridgeSettings wb = loadWorkBuddyBridgeSettings();
        cfg.provider = ChatProvider::WorkBuddyLocal;
        cfg.apiBaseUrl = wb.baseUrl.toStdString();
        cfg.modelName = wb.chatModel.isEmpty() ? defaultModel(ChatProvider::WorkBuddyLocal).toStdString()
                                               : wb.chatModel.toStdString();
        cfg.apiKey = wb.proxyToken.toStdString();
    }

    QFile f(QStringLiteral("config/secrets.json"));
    if (f.open(QIODevice::ReadOnly)) {
        QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
        if (obj.contains("chat_provider") || obj.contains("provider")) {
            const QString ps = obj.contains("chat_provider") ? obj["chat_provider"].toString()
                                                             : obj["provider"].toString();
            cfg.provider = parseProviderKey(ps);
            cfg.apiBaseUrl = defaultBaseUrl(cfg.provider).toStdString();
            cfg.modelName = defaultModel(cfg.provider).toStdString();
            if (cfg.provider == ChatProvider::WorkBuddyLocal) {
                const WorkBuddyBridgeSettings wb = loadWorkBuddyBridgeSettings();
                if (!wb.proxyToken.isEmpty()) cfg.apiKey = wb.proxyToken.toStdString();
                if (!wb.chatModel.isEmpty()) cfg.modelName = wb.chatModel.toStdString();
            }
        }
        if (obj.contains("api_key") && !obj["api_key"].toString().isEmpty()) {
            cfg.apiKey = obj["api_key"].toString().toStdString();
        }
        if (obj.contains("api_base_url") && !obj["api_base_url"].toString().isEmpty()) {
            cfg.apiBaseUrl = obj["api_base_url"].toString().toStdString();
        }
        if (obj.contains("chat_model") && !obj["chat_model"].toString().isEmpty()) {
            cfg.modelName = obj["chat_model"].toString().toStdString();
        } else if (obj.contains("model") && !obj["model"].toString().isEmpty()) {
            cfg.modelName = obj["model"].toString().toStdString();
        }
        if (obj.contains("image_model") && !obj["image_model"].toString().isEmpty()) {
            cfg.imageModelName = obj["image_model"].toString().toStdString();
        }
    }
    return cfg;
}

bool LlmClient::saveConfigToLocal(const ChatEndpointConfig& cfg) {
    QDir().mkpath(QStringLiteral("config"));
    QJsonObject obj;
    QFile existing(QStringLiteral("config/secrets.json"));
    if (existing.open(QIODevice::ReadOnly)) {
        obj = QJsonDocument::fromJson(existing.readAll()).object();
        existing.close();
    }
    obj["provider"] = providerKeyName(cfg.provider);
    obj["chat_provider"] = providerKeyName(cfg.provider);
    obj["api_key"] = QString::fromStdString(cfg.apiKey);
    obj["api_base_url"] = QString::fromStdString(cfg.apiBaseUrl);
    obj["chat_model"] = QString::fromStdString(cfg.modelName);
    obj["model"] = QString::fromStdString(cfg.modelName);
    if (!cfg.imageModelName.empty()) {
        obj["image_model"] = QString::fromStdString(cfg.imageModelName);
    }
    QFile out(QStringLiteral("config/secrets.json"));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    out.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    out.close();
    return true;
}

QString LlmClient::buildGeminiGenerateUrl(const QString& baseUrl, const QString& model) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::GoogleGemini);
    QString m = model.trimmed();
    if (m.startsWith(QStringLiteral("models/"))) {
        m = m.mid(7);
    }
    if (m.isEmpty()) m = defaultModel(ChatProvider::GoogleGemini);

    if (base.contains(QStringLiteral(":generateContent"))) {
        return base;
    }
    if (base.endsWith(QStringLiteral("/v1beta")) || base.endsWith(QStringLiteral("/v1"))) {
        return QStringLiteral("%1/models/%2:generateContent").arg(base, m);
    }
    return QStringLiteral("%1/v1beta/models/%2:generateContent").arg(base, m);
}

QString LlmClient::buildGeminiModelsUrl(const QString& baseUrl) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::GoogleGemini);
    if (base.endsWith(QStringLiteral("/v1beta")) || base.endsWith(QStringLiteral("/v1"))) {
        return base + QStringLiteral("/models");
    }
    return base + QStringLiteral("/v1beta/models");
}

QString LlmClient::buildAnthropicMessagesUrl(const QString& baseUrl) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::AnthropicClaude);
    if (base.endsWith(QStringLiteral("/messages"))) {
        return base;
    }
    if (endsWithVersionSegment(base)) {
        return base + QStringLiteral("/messages");
    }
    return base + QStringLiteral("/v1/messages");
}

QString LlmClient::buildAnthropicModelsUrl(const QString& baseUrl) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::AnthropicClaude);
    if (base.endsWith(QStringLiteral("/messages"))) {
        base.chop(QStringLiteral("/messages").size());
        return base + QStringLiteral("/models");
    }
    if (endsWithVersionSegment(base)) {
        return base + QStringLiteral("/models");
    }
    return base + QStringLiteral("/v1/models");
}

QString LlmClient::buildOpenAiChatUrl(const QString& baseUrl) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::OpenAI);
    if (base.endsWith(QStringLiteral("/chat/completions"))) {
        return base;
    }
    if (endsWithVersionSegment(base)) {
        return base + QStringLiteral("/chat/completions");
    }
    return base + QStringLiteral("/v1/chat/completions");
}

QString LlmClient::buildOpenAiModelsUrl(const QString& baseUrl) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::OpenAI);
    if (base.endsWith(QStringLiteral("/chat/completions"))) {
        base.chop(QStringLiteral("/chat/completions").size());
        return base + QStringLiteral("/models");
    }
    if (endsWithVersionSegment(base)) {
        return base + QStringLiteral("/models");
    }
    return base + QStringLiteral("/v1/models");
}

void LlmClient::splitInlineThinking(const QString& raw,
                                    QString* thinkingOut,
                                    QString* contentOut) {
    QString thinking;
    QString content;

    struct TagPair {
        QString open;
        QString close;
        Qt::CaseSensitivity cs;
    };
    static const TagPair kPairs[] = {
        {QStringLiteral("<think>"), QStringLiteral("</think>"), Qt::CaseInsensitive},
        {QStringLiteral("<thought>"), QStringLiteral("</thought>"), Qt::CaseInsensitive},
        {QStringLiteral("<|thought|>"), QStringLiteral("<|thought|>"), Qt::CaseSensitive},
    };

    int pos = 0;
    const int n = raw.size();
    while (pos < n) {
        int nextOpen = -1;
        int pairIdx = -1;
        for (int p = 0; p < 3; ++p) {
            const int idx = raw.indexOf(kPairs[p].open, pos, kPairs[p].cs);
            if (idx >= 0 && (nextOpen < 0 || idx < nextOpen)) {
                nextOpen = idx;
                pairIdx = p;
            }
        }
        if (nextOpen < 0) {
            content += raw.mid(pos);
            break;
        }
        content += raw.mid(pos, nextOpen - pos);
        const int bodyStart = nextOpen + kPairs[pairIdx].open.size();
        const int closePos = raw.indexOf(kPairs[pairIdx].close, bodyStart, kPairs[pairIdx].cs);
        if (closePos < 0) {
            // 未闭合思考标签（常见于被截断回复）：剩余部分归入思考区
            const QString seg = raw.mid(bodyStart).trimmed();
            if (!seg.isEmpty()) {
                if (!thinking.isEmpty()) thinking += QStringLiteral("\n\n");
                thinking += seg;
            }
            break;
        }
        const QString seg = raw.mid(bodyStart, closePos - bodyStart).trimmed();
        if (!seg.isEmpty()) {
            if (!thinking.isEmpty()) thinking += QStringLiteral("\n\n");
            thinking += seg;
        }
        pos = closePos + kPairs[pairIdx].close.size();
    }

    if (thinkingOut != nullptr) *thinkingOut = thinking.trimmed();
    if (contentOut != nullptr) *contentOut = content.trimmed();
}

bool LlmClient::parseGeminiTextResponse(const QByteArray& jsonBytes,
                                        QString* textOut,
                                        QString* errOut,
                                        QString* thinkingOut) {
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) *errOut = QStringLiteral("Gemini 返回非标准 JSON：%1").arg(QString::fromUtf8(jsonBytes.left(200)));
        return false;
    }
    QJsonObject root = doc.object();
    if (root.contains("error")) {
        if (errOut) *errOut = extractApiErrorText(jsonBytes);
        return false;
    }
    QJsonArray cands = root["candidates"].toArray();
    if (cands.isEmpty()) {
        const QString blockReason = root["promptFeedback"].toObject()["blockReason"].toString();
        if (errOut) {
            *errOut = blockReason.isEmpty()
                          ? QStringLiteral("Gemini 返回空候选列表")
                          : QStringLiteral("请求被安全策略拦截：%1").arg(blockReason);
        }
        return false;
    }
    QJsonArray parts = cands.first().toObject()["content"].toObject()["parts"].toArray();
    QStringList chunks;
    QStringList thoughtChunks;
    for (const QJsonValue& pv : parts) {
        const QJsonObject po = pv.toObject();
        const QString t = po["text"].toString();
        if (t.isEmpty()) continue;
        if (po["thought"].toBool(false)) {
            thoughtChunks.append(t);
        } else {
            chunks.append(t);
        }
    }
    QString joinedThinking = thoughtChunks.join(QStringLiteral("\n")).trimmed();
    QString joinedText = chunks.join(QStringLiteral("\n")).trimmed();
    if (!joinedText.isEmpty()) {
        QString inlineThink;
        QString cleanText;
        splitInlineThinking(joinedText, &inlineThink, &cleanText);
        if (!inlineThink.isEmpty()) {
            if (!joinedThinking.isEmpty()) joinedThinking += QStringLiteral("\n\n");
            joinedThinking += inlineThink;
            joinedText = cleanText;
        }
    }
    if (thinkingOut != nullptr) *thinkingOut = joinedThinking;
    if (joinedText.isEmpty() && joinedThinking.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("Gemini 响应中未包含文本内容");
        return false;
    }
    if (joinedText.isEmpty() && thinkingOut == nullptr) {
        joinedText = joinedThinking;
    }
    if (textOut) *textOut = joinedText;
    return true;
}

bool LlmClient::parseGeminiImageBase64(const QByteArray& jsonBytes,
                                       QByteArray* imgBytesOut,
                                       QString* mimeOut,
                                       QString* errOut) {
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) *errOut = QStringLiteral("Gemini 图像接口返回非标准 JSON");
        return false;
    }
    QJsonObject root = doc.object();
    if (root.contains("error")) {
        if (errOut) *errOut = extractApiErrorText(jsonBytes);
        return false;
    }
    QJsonArray cands = root["candidates"].toArray();
    for (const QJsonValue& cv : cands) {
        QJsonArray parts = cv.toObject()["content"].toObject()["parts"].toArray();
        for (const QJsonValue& pv : parts) {
            QJsonObject po = pv.toObject();
            QJsonObject inlineObj = po.contains("inlineData") ? po["inlineData"].toObject()
                                                              : po["inline_data"].toObject();
            if (inlineObj.contains("data") && !inlineObj["data"].toString().isEmpty()) {
                QByteArray decoded = QByteArray::fromBase64(inlineObj["data"].toString().toLatin1());
                if (decoded.size() > 500) {
                    if (imgBytesOut) *imgBytesOut = decoded;
                    if (mimeOut) {
                        *mimeOut = inlineObj.contains("mimeType") ? inlineObj["mimeType"].toString()
                                                                  : inlineObj["mime_type"].toString();
                    }
                    return true;
                }
            }
        }
    }
    if (errOut) {
        QString fallbackTxt;
        if (parseGeminiTextResponse(jsonBytes, &fallbackTxt, nullptr) && !fallbackTxt.isEmpty()) {
            *errOut = QStringLiteral("模型返回文本而非图像（请确认模型支持 IMAGE 模态）：%1").arg(fallbackTxt.left(120));
        } else {
            *errOut = QStringLiteral("Gemini 响应中未找到 inlineData 图像数据");
        }
    }
    return false;
}

bool LlmClient::parseAnthropicTextResponse(const QByteArray& jsonBytes,
                                           QString* textOut,
                                           QString* errOut,
                                           QString* thinkingOut) {
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) *errOut = QStringLiteral("Claude 返回非标准 JSON：%1").arg(QString::fromUtf8(jsonBytes.left(200)));
        return false;
    }
    QJsonObject root = doc.object();
    if (root.contains("error") || root["type"].toString() == QStringLiteral("error")) {
        if (errOut) *errOut = extractApiErrorText(jsonBytes);
        return false;
    }
    QJsonArray content = root["content"].toArray();
    QStringList chunks;
    QStringList thoughtChunks;
    for (const QJsonValue& cv : content) {
        QJsonObject co = cv.toObject();
        const QString ctype = co["type"].toString();
        if (ctype == QStringLiteral("text")) {
            const QString t = co["text"].toString();
            if (!t.isEmpty()) chunks.append(t);
        } else if (ctype == QStringLiteral("thinking")) {
            const QString th = co["thinking"].toString();
            if (!th.isEmpty()) thoughtChunks.append(th);
        }
    }
    QString joinedThinking = thoughtChunks.join(QStringLiteral("\n")).trimmed();
    QString joinedText = chunks.join(QStringLiteral("\n")).trimmed();
    if (!joinedText.isEmpty()) {
        QString inlineThink;
        QString cleanText;
        splitInlineThinking(joinedText, &inlineThink, &cleanText);
        if (!inlineThink.isEmpty()) {
            if (!joinedThinking.isEmpty()) joinedThinking += QStringLiteral("\n\n");
            joinedThinking += inlineThink;
            joinedText = cleanText;
        }
    }
    if (thinkingOut != nullptr) *thinkingOut = joinedThinking;
    if (joinedText.isEmpty() && joinedThinking.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("Claude 响应中未包含文本块");
        return false;
    }
    if (joinedText.isEmpty() && thinkingOut == nullptr) {
        joinedText = joinedThinking;
    }
    if (textOut) *textOut = joinedText;
    return true;
}

bool LlmClient::parseOpenAiTextResponse(const QByteArray& jsonBytes,
                                        QString* textOut,
                                        QString* errOut,
                                        QString* thinkingOut) {
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) *errOut = QStringLiteral("接口返回非标准 JSON：%1").arg(QString::fromUtf8(jsonBytes.left(200)));
        return false;
    }
    QJsonObject root = doc.object();
    if (root.contains("error")) {
        if (errOut) *errOut = extractApiErrorText(jsonBytes);
        return false;
    }
    QJsonArray choices = root["choices"].toArray();
    if (choices.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("响应中缺少 choices 字段");
        return false;
    }
    QJsonObject msg = choices.first().toObject()["message"].toObject();
    QString text = msg["content"].toString().trimmed();
    QString reasoning = msg["reasoning_content"].toString().trimmed();
    if (reasoning.isEmpty()) {
        reasoning = msg["reasoning"].toString().trimmed();
    }
    if (text.isEmpty()) {
        text = choices.first().toObject()["text"].toString().trimmed();
    }
    if (!text.isEmpty()) {
        QString inlineThink;
        QString cleanText;
        splitInlineThinking(text, &inlineThink, &cleanText);
        if (!inlineThink.isEmpty()) {
            if (!reasoning.isEmpty()) reasoning += QStringLiteral("\n\n");
            reasoning += inlineThink;
            text = cleanText;
        }
    }
    if (thinkingOut != nullptr) *thinkingOut = reasoning;
    if (text.isEmpty() && !reasoning.isEmpty()) {
        // 向后兼容：若调用方未传 thinkingOut 或模型只吐出了推理文本
        if (thinkingOut == nullptr) text = reasoning;
    }
    if (text.isEmpty() && reasoning.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("模型返回内容为空");
        return false;
    }
    if (textOut) *textOut = text;
    return true;
}

namespace {

// ---------------------------------------------------------------------------
// 回复缓存
//
// 对话场景里重复提问很常见：追问同一个问题、切走再切回来、网络失败后手动重试。
// 每次都打一次真实 API 既费钱又费时，所以按「配置 + 系统提示 + 对话历史」
// 算一个键做 LRU。只缓存成功的回复——失败结果一律不存，避免把偶发错误钉死。
// ---------------------------------------------------------------------------
constexpr int kReplyCacheMax = 32;

struct ReplyCacheStore {
    QHash<QString, ChatReply> map;
    QStringList order;  // 最近使用排在末尾
};

ReplyCacheStore& replyCacheStore() {
    static ReplyCacheStore store;
    return store;
}

QString replyCacheKey(const ChatEndpointConfig& cfg,
                      const QString& systemPrompt,
                      const std::vector<ChatMessage>& history) {
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(providerKeyName(cfg.provider).toUtf8());
    h.addData("|");
    h.addData(QByteArray::fromStdString(cfg.modelName));
    h.addData("|");
    h.addData(QByteArray::number(cfg.temperature, 'f', 3));
    h.addData("|");
    h.addData(systemPrompt.toUtf8());
    for (const auto& m : history) {
        h.addData("|");
        h.addData(QByteArray::fromStdString(m.role));
        h.addData(":");
        h.addData(QByteArray::fromStdString(m.content));
    }
    return QString::fromLatin1(h.result().toHex());
}

bool lookupReplyCache(const QString& key, ChatReply* out) {
    ReplyCacheStore& store = replyCacheStore();
    auto it = store.map.find(key);
    if (it == store.map.end()) return false;
    // 命中即刷新 LRU 顺序
    store.order.removeAll(key);
    store.order.append(key);
    if (out != nullptr) *out = it.value();
    return true;
}

void storeReplyCache(const QString& key, const ChatReply& reply) {
    if (!reply.ok || reply.replyText.trimmed().isEmpty()) return;
    ReplyCacheStore& store = replyCacheStore();
    store.map.insert(key, reply);
    store.order.removeAll(key);
    store.order.append(key);
    while (store.order.size() > kReplyCacheMax) {
        const QString victim = store.order.takeFirst();
        store.map.remove(victim);
    }
}

// 单次请求超时。首轮给足（长回复要时间），重试时缩短——
// 需要重试的多半是 429 / 5xx，这类响应通常很快就返回，没必要再等 45 秒。
int chatTimeoutFor(int attempt) {
    return attempt == 0 ? 45000 : 20000;
}

}  // namespace

void LlmClient::clearReplyCache() {
    ReplyCacheStore& store = replyCacheStore();
    store.map.clear();
    store.order.clear();
}

int LlmClient::replyCacheSize() {
    return replyCacheStore().map.size();
}

bool LlmClient::peekReplyCache(const ChatEndpointConfig& cfg,
                               const QString& systemPrompt,
                               const std::vector<ChatMessage>& history,
                               ChatReply* out) {
    return lookupReplyCache(replyCacheKey(cfg, systemPrompt, history), out);
}

void LlmClient::putReplyCache(const ChatEndpointConfig& cfg,
                              const QString& systemPrompt,
                              const std::vector<ChatMessage>& history,
                              const ChatReply& reply) {
    storeReplyCache(replyCacheKey(cfg, systemPrompt, history), reply);
}

bool LlmClient::isRetryableStatus(int httpStatus) {
    if (httpStatus == 0) return true;  // 网络层错误：超时、断连、DNS 失败
    if (httpStatus == 408 || httpStatus == 429) return true;
    if (httpStatus >= 500 && httpStatus < 600) return true;
    return false;
}

LlmClient::ChatHttpRequest LlmClient::buildChatHttpRequest(
    const ChatEndpointConfig& cfg,
    const QString& systemPrompt,
    const std::vector<ChatMessage>& history,
    bool streaming) {
    ChatHttpRequest out;
    QString apiKey = sanitizeApiKey(QString::fromStdString(cfg.apiKey));
    if (cfg.provider == ChatProvider::WorkBuddyLocal && apiKey.isEmpty()) {
        apiKey = loadWorkBuddyBridgeSettings().proxyToken;
    }
    const QString model = cfg.modelName.empty() ? defaultModel(cfg.provider)
                                                : QString::fromStdString(cfg.modelName).trimmed();
    const QString defBase = defaultBaseUrl(cfg.provider);
    QString baseUrl = cfg.apiBaseUrl.empty() ? defBase
                                             : QString::fromStdString(cfg.apiBaseUrl).trimmed();
    // 防止跨厂商切换时误传旧厂商的官方地址导致 HTTP 401
    if (cfg.provider != ChatProvider::OpenAICompatible && isOfficialDefaultBaseUrl(baseUrl)) {
        const QString defHost = QUrl(defBase).host().toLower();
        const QString curHost = QUrl(baseUrl).host().toLower();
        if (!defHost.isEmpty() && curHost != defHost) {
            baseUrl = defBase;
        }
    }
    out.model = model;
    out.apiKey = apiKey;

    if (providerRequiresApiKey(cfg.provider) && apiKey.isEmpty()) {
        out.error = QStringLiteral("未配置 API Key");
        return out;
    }

    // 协议 1：Google Gemini 原生 REST API
    if (cfg.provider == ChatProvider::GoogleGemini) {
        QString url = buildGeminiGenerateUrl(baseUrl, model);
        if (streaming) {
            // 流式端点：:generateContent → :streamGenerateContent?alt=sse
            url.replace(QStringLiteral(":generateContent"),
                        QStringLiteral(":streamGenerateContent?alt=sse"));
        }
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        req.setRawHeader("x-goog-api-key", apiKey.toUtf8());

        QJsonObject body;
        if (!systemPrompt.trimmed().isEmpty()) {
            QJsonObject sysPart;
            sysPart["text"] = systemPrompt;
            QJsonObject sysObj;
            sysObj["parts"] = QJsonArray{sysPart};
            body["systemInstruction"] = sysObj;
        }
        QJsonArray contents;
        for (const auto& m : history) {
            QJsonObject part;
            part["text"] = QString::fromStdString(m.content);
            QJsonObject turn;
            turn["role"] = (m.role == "assistant" || m.role == "model") ? QStringLiteral("model")
                                                                        : QStringLiteral("user");
            turn["parts"] = QJsonArray{part};
            contents.append(turn);
        }
        body["contents"] = contents;

        QJsonObject genCfg;
        genCfg["temperature"] = cfg.temperature;
        body["generationConfig"] = genCfg;

        out.request = req;
        out.payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
        return out;
    }

    // 协议 2：Anthropic Claude 原生 Messages API
    if (cfg.provider == ChatProvider::AnthropicClaude) {
        QNetworkRequest req{QUrl(buildAnthropicMessagesUrl(baseUrl))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        req.setRawHeader("x-api-key", apiKey.toUtf8());
        req.setRawHeader("anthropic-version", "2023-06-01");

        QJsonArray msgs;
        for (const auto& m : history) {
            QJsonObject turn;
            turn["role"] = (m.role == "assistant" || m.role == "model") ? QStringLiteral("assistant")
                                                                        : QStringLiteral("user");
            turn["content"] = QString::fromStdString(m.content);
            msgs.append(turn);
        }
        QJsonObject body;
        body["model"] = model;
        body["max_tokens"] = 2048;
        body["temperature"] = cfg.temperature;
        if (!systemPrompt.trimmed().isEmpty()) {
            body["system"] = systemPrompt;
        }
        body["messages"] = msgs;
        if (streaming) body["stream"] = true;

        out.request = req;
        out.payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
        return out;
    }

    // 协议 3：OpenAI 兼容协议
    QNetworkRequest req{QUrl(buildOpenAiChatUrl(baseUrl))};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    const QString bearer = apiKey.isEmpty() ? QStringLiteral("ollama") : apiKey;
    req.setRawHeader("Authorization", QByteArray("Bearer ") + bearer.toUtf8());
    if (cfg.provider == ChatProvider::OpenRouter) {
        req.setRawHeader("HTTP-Referer", "https://gitee.com/chen-yexiang/travel_system");
        req.setRawHeader("X-Title", "TravelAI Desktop");
    }

    QJsonArray msgs;
    if (!systemPrompt.trimmed().isEmpty()) {
        QJsonObject sys;
        sys["role"] = "system";
        sys["content"] = systemPrompt;
        msgs.append(sys);
    }
    for (const auto& m : history) {
        QJsonObject turn;
        turn["role"] = (m.role == "assistant" || m.role == "model") ? QStringLiteral("assistant")
                                                                    : QStringLiteral("user");
        turn["content"] = QString::fromStdString(m.content);
        msgs.append(turn);
    }

    QJsonObject body;
    body["model"] = model;
    body["messages"] = msgs;
    body["temperature"] = cfg.temperature;
    if (streaming) {
        body["stream"] = true;
        // 只有 OpenAI 官方支持 stream_options；别家带上可能报 400
        if (cfg.provider == ChatProvider::OpenAI) {
            QJsonObject so;
            so["include_usage"] = true;
            body["stream_options"] = so;
        }
    }

    out.request = req;
    out.payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return out;
}

bool LlmClient::parseStreamDeltaDetailed(ChatProvider provider,
                                         const QByteArray& jsonBytes,
                                         StreamDelta* out) {
    if (out != nullptr) *out = StreamDelta{};
    const QByteArray trimmed = jsonBytes.trimmed();
    if (trimmed.isEmpty()) return false;

    // OpenAI 系的结束标记不是 JSON
    if (trimmed == "[DONE]") {
        if (out != nullptr) out->done = true;
        return false;
    }

    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(trimmed, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const QJsonObject obj = doc.object();

    StreamDelta delta;
    if (provider == ChatProvider::GoogleGemini) {
        // {"candidates":[{"content":{"parts":[{"text":"…","thought":true}]}}]}
        const QJsonArray cands = obj.value("candidates").toArray();
        for (const auto& c : cands) {
            const QJsonArray parts =
                c.toObject().value("content").toObject().value("parts").toArray();
            for (const auto& p : parts) {
                const QJsonObject po = p.toObject();
                const QString t = po.value("text").toString();
                if (t.isEmpty()) continue;
                if (po.value("thought").toBool(false)) {
                    delta.thinking += t;
                } else {
                    delta.content += t;
                }
            }
        }
        if (out != nullptr) *out = delta;
        return !delta.content.isEmpty() || !delta.thinking.isEmpty();
    }

    if (provider == ChatProvider::AnthropicClaude) {
        // 事件流：message_start / content_block_start / content_block_delta / message_stop
        const QString type = obj.value("type").toString();
        if (type == QLatin1String("message_stop")) {
            if (out != nullptr) out->done = true;
            return false;
        }
        if (type != QLatin1String("content_block_delta")) return false;
        const QJsonObject dObj = obj.value("delta").toObject();
        const QString dtype = dObj.value("type").toString();
        if (dtype == QLatin1String("thinking_delta") || dObj.contains("thinking")) {
            delta.thinking = dObj.value("thinking").toString();
        }
        const QString txt = dObj.value("text").toString();
        if (!txt.isEmpty()) delta.content = txt;
        if (out != nullptr) *out = delta;
        return !delta.content.isEmpty() || !delta.thinking.isEmpty();
    }

    // OpenAI 兼容（含 DeepSeek-R1 / QwQ / Kimi / GLM / Ollama / WorkBuddyLocal 等）
    const QJsonArray choices = obj.value("choices").toArray();
    if (choices.isEmpty()) return false;
    const QJsonObject choice = choices.at(0).toObject();
    const QJsonObject dObj = choice.value("delta").toObject();
    const QJsonObject mObj = choice.value("message").toObject();

    delta.content = dObj.value("content").toString();
    if (delta.content.isEmpty()) {
        delta.content = mObj.value("content").toString();
    }

    delta.thinking = dObj.value("reasoning_content").toString();
    if (delta.thinking.isEmpty()) {
        delta.thinking = dObj.value("reasoning").toString();
    }
    if (delta.thinking.isEmpty()) {
        delta.thinking = mObj.value("reasoning_content").toString();
    }
    if (delta.thinking.isEmpty()) {
        delta.thinking = mObj.value("reasoning").toString();
    }

    if (choice.value("finish_reason").isString() &&
        !choice.value("finish_reason").toString().isEmpty()) {
        delta.done = true;
    }

    if (out != nullptr) *out = delta;
    return !delta.content.isEmpty() || !delta.thinking.isEmpty();
}

bool LlmClient::parseStreamDelta(ChatProvider provider,
                                 const QByteArray& jsonBytes,
                                 QString* textOut,
                                 bool* doneOut) {
    StreamDelta d;
    const bool hasAny = parseStreamDeltaDetailed(provider, jsonBytes, &d);
    if (doneOut != nullptr) *doneOut = d.done;
    if (!hasAny) return false;
    const QString merged = !d.content.isEmpty() ? d.content : d.thinking;
    if (merged.isEmpty()) return false;
    if (textOut != nullptr) *textOut = merged;
    return true;
}

ChatReply LlmClient::chat(const ChatEndpointConfig& cfg,
                          const QString& systemPrompt,
                          const std::vector<ChatMessage>& history) {
    ChatReply out;
    const ChatHttpRequest built = buildChatHttpRequest(cfg, systemPrompt, history, false);
    out.usedModel = built.model;
    if (!built.error.isEmpty()) {
        out.errorMessage = built.error;
        return out;
    }

    const QString cacheKey = replyCacheKey(cfg, systemPrompt, history);
    if (ChatReply cached; lookupReplyCache(cacheKey, &cached)) {
        cached.cacheHit = true;
        cached.elapsedMs = 0;
        return cached;
    }

    QElapsedTimer total;
    total.start();

    if (cfg.provider == ChatProvider::WorkBuddyLocal) {
        const QString wbBase = cfg.apiBaseUrl.empty()
                                   ? defaultBaseUrl(ChatProvider::WorkBuddyLocal)
                                   : QString::fromStdString(cfg.apiBaseUrl).trimmed();
        QString bridgeErr;
        if (!ensureWorkBuddyBridgeRunning(wbBase, &bridgeErr)) {
            out.elapsedMs = static_cast<int>(total.elapsed());
            out.httpStatus = 0;
            out.errorMessage = bridgeErr;
            return out;
        }
    }

    HttpResult hr;
    QString lastError;
    int httpStatus = 0;
    int retries = 0;

    // 首次 + 2 次退避重试。限流和服务端抖动靠这个吃掉，
    // 鉴权/参数错误直接放弃——重试也不会变好。
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (attempt > 0) {
            // chat() 设计为在工作线程调用；若在主线程直接调，
            // 这里的退避会短暂卡界面，所以 UI 侧一律走 LlmStreamSession。
            QThread::msleep(static_cast<unsigned long>(400 << (attempt - 1)));
            ++retries;
        }
        hr = runHttpSync(built.request, &built.payload, chatTimeoutFor(attempt));
        httpStatus = hr.httpStatus;

        // 智谱 BigModel：直传 Key 遇 401 时用标准 HS256 JWT 重试一次
        // （保留原有行为，与退避重试分开算）
        if (!hr.ok && hr.httpStatus == 401 && cfg.provider == ChatProvider::ZhipuGlm) {
            const QString jwt = buildZhipuJwtToken(built.apiKey);
            if (!jwt.isEmpty()) {
                QNetworkRequest req = built.request;
                req.setRawHeader("Authorization", QByteArray("Bearer ") + jwt.toUtf8());
                hr = runHttpSync(req, &built.payload, 45000);
                httpStatus = hr.httpStatus;
            }
        }

        if (hr.ok) break;
        lastError = hr.errorText;
        if (cfg.provider == ChatProvider::WorkBuddyLocal && (hr.httpStatus == 0 || hr.httpStatus == 503)) {
            break;
        }
        if (!isRetryableStatus(hr.httpStatus)) break;
    }

    out.elapsedMs = static_cast<int>(total.elapsed());
    out.httpStatus = httpStatus;
    out.retryCount = retries;
    if (!hr.ok) {
        out.errorMessage = lastError;
        return out;
    }

    switch (cfg.provider) {
        case ChatProvider::GoogleGemini:
            out.ok = parseGeminiTextResponse(hr.body, &out.replyText, &out.errorMessage,
                                             &out.thinkingText);
            break;
        case ChatProvider::AnthropicClaude:
            out.ok = parseAnthropicTextResponse(hr.body, &out.replyText, &out.errorMessage,
                                                &out.thinkingText);
            break;
        default:
            out.ok = parseOpenAiTextResponse(hr.body, &out.replyText, &out.errorMessage,
                                             &out.thinkingText);
            break;
    }

    if (out.ok) storeReplyCache(cacheKey, out);
    return out;
}

ModelListResult LlmClient::testConnectionAndListModels(const ChatEndpointConfig& cfg) {
    ModelListResult out;
    QString apiKey = sanitizeApiKey(QString::fromStdString(cfg.apiKey));
    if (cfg.provider == ChatProvider::WorkBuddyLocal && apiKey.isEmpty()) {
        apiKey = loadWorkBuddyBridgeSettings().proxyToken;
    }
    const QString defBase = defaultBaseUrl(cfg.provider);
    QString baseUrl = cfg.apiBaseUrl.empty() ? defBase
                                             : QString::fromStdString(cfg.apiBaseUrl).trimmed();
    if (cfg.provider != ChatProvider::OpenAICompatible && isOfficialDefaultBaseUrl(baseUrl)) {
        const QString defHost = QUrl(defBase).host().toLower();
        const QString curHost = QUrl(baseUrl).host().toLower();
        if (!defHost.isEmpty() && curHost != defHost) {
            baseUrl = defBase;
        }
    }
    if (providerRequiresApiKey(cfg.provider) && apiKey.isEmpty()) {
        out.message = QStringLiteral("请先输入 API Key 再测试连接（本地 Ollama 无需 Key）");
        return out;
    }

    if (cfg.provider == ChatProvider::GoogleGemini) {
        const QString url = buildGeminiModelsUrl(baseUrl);
        QNetworkRequest req{QUrl(url)};
        req.setRawHeader("x-goog-api-key", apiKey.toUtf8());
        HttpResult hr = runHttpSync(req, nullptr, 15000);
        out.httpStatus = hr.httpStatus;
        out.elapsedMs = hr.elapsedMs;
        if (!hr.ok) {
            out.message = hr.errorText;
            return out;
        }
        QJsonArray arr = QJsonDocument::fromJson(hr.body).object()["models"].toArray();
        QStringList freeFriendly;
        QStringList flashList;
        QStringList otherList;
        for (const QJsonValue& mv : arr) {
            QJsonObject mo = mv.toObject();
            QString name = mo["name"].toString();
            if (name.startsWith(QStringLiteral("models/"))) name = name.mid(7);
            if (!name.contains(QStringLiteral("gemini"), Qt::CaseInsensitive)) continue;
            // 仅保留支持 generateContent 对话的模型，排除纯嵌入/语音/生图专用模型
            QJsonArray methods = mo["supportedGenerationMethods"].toArray();
            if (!methods.isEmpty()) {
                bool canChat = false;
                for (const QJsonValue& mth : methods) {
                    if (mth.toString() == QStringLiteral("generateContent")) {
                        canChat = true;
                        break;
                    }
                }
                if (!canChat) continue;
            }
            const QString lower = name.toLower();
            if (lower.contains("embedding") || lower.contains("tts") || lower.contains("image") ||
                lower.contains("robotics") || lower.contains("computer-use")) {
                continue;
            }
            // 将免费额度最友好的 flash-lite 排最前，其次 flash，最后 Pro / 付费专属旗舰模型
            if (lower.contains("flash-lite")) {
                freeFriendly.append(name);
            } else if (lower.contains("flash")) {
                flashList.append(name);
            } else {
                otherList.append(name);
            }
        }
        auto descCmp = [](const QString& a, const QString& b) { return a > b; };
        std::sort(freeFriendly.begin(), freeFriendly.end(), descCmp);
        std::sort(flashList.begin(), flashList.end(), descCmp);
        out.models = freeFriendly + flashList + otherList;
        out.models.removeDuplicates();
        out.ok = true;
        out.message = QStringLiteral("Gemini API 连接成功（%1 ms），已拉取 %2 个可用对话模型（已优先置顶免费额度友好的 Flash-Lite）")
                          .arg(hr.elapsedMs)
                          .arg(out.models.size());
        return out;
    }

    if (cfg.provider == ChatProvider::AnthropicClaude) {
        const QString url = buildAnthropicModelsUrl(baseUrl);
        QNetworkRequest req{QUrl(url)};
        req.setRawHeader("x-api-key", apiKey.toUtf8());
        req.setRawHeader("anthropic-version", "2023-06-01");
        HttpResult hr = runHttpSync(req, nullptr, 15000);
        out.httpStatus = hr.httpStatus;
        out.elapsedMs = hr.elapsedMs;
        if (!hr.ok) {
            out.message = hr.errorText;
            return out;
        }
        QJsonArray arr = QJsonDocument::fromJson(hr.body).object()["data"].toArray();
        for (const QJsonValue& mv : arr) {
            const QString id = mv.toObject()["id"].toString().trimmed();
            if (!id.isEmpty()) out.models.append(id);
        }
        out.models.removeDuplicates();
        out.ok = true;
        out.message = QStringLiteral("Anthropic Claude 连接成功（%1 ms），已拉取 %2 个可用模型")
                          .arg(hr.elapsedMs)
                          .arg(out.models.size());
        return out;
    }

    if (cfg.provider == ChatProvider::WorkBuddyLocal) {
        QString bridgeErr;
        if (!ensureWorkBuddyBridgeRunning(baseUrl, &bridgeErr)) {
            out.httpStatus = 0;
            out.message = bridgeErr;
            return out;
        }
    }

    const QString url = (cfg.provider == ChatProvider::WorkBuddyLocal)
                            ? (buildOpenAiModelsUrl(baseUrl) + QStringLiteral("?type=chat"))
                            : buildOpenAiModelsUrl(baseUrl);
    const QString bearer = apiKey.isEmpty()
                               ? (cfg.provider == ChatProvider::WorkBuddyLocal ? QString() : QStringLiteral("ollama"))
                               : apiKey;
    auto doModelsGet = [&](const QString& tok) {
        QNetworkRequest req{QUrl(url)};
        if (!tok.isEmpty()) {
            req.setRawHeader("Authorization", QByteArray("Bearer ") + tok.toUtf8());
        }
        return runHttpSync(req, nullptr, 15000);
    };
    HttpResult hr = doModelsGet(bearer);
    if (!hr.ok && cfg.provider == ChatProvider::WorkBuddyLocal && hr.httpStatus == 404) {
        QNetworkRequest fallbackReq{QUrl(buildOpenAiModelsUrl(baseUrl))};
        if (!bearer.isEmpty()) fallbackReq.setRawHeader("Authorization", QByteArray("Bearer ") + bearer.toUtf8());
        hr = runHttpSync(fallbackReq, nullptr, 15000);
    }
    if (!hr.ok && hr.httpStatus == 401 && cfg.provider == ChatProvider::ZhipuGlm) {
        const QString jwt = buildZhipuJwtToken(apiKey);
        if (!jwt.isEmpty()) hr = doModelsGet(jwt);
    }
    // 智谱 /models 接口可能未对所有套餐开放：自动回退一次极轻量 chat/completions 探活验证密钥
    if (!hr.ok && cfg.provider == ChatProvider::ZhipuGlm) {
        const QString chatUrl = buildOpenAiChatUrl(baseUrl);
        const QString probeModel = cfg.modelName.empty() ? QStringLiteral("glm-4-flash")
                                                         : QString::fromStdString(cfg.modelName).trimmed();
        auto doZhipuPing = [&](const QString& tok) {
            QNetworkRequest preq{QUrl(chatUrl)};
            preq.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            preq.setRawHeader("Authorization", QByteArray("Bearer ") + tok.toUtf8());
            QJsonObject msg;
            msg["role"] = "user";
            msg["content"] = "hi";
            QJsonObject pb;
            pb["model"] = probeModel;
            pb["messages"] = QJsonArray{msg};
            pb["max_tokens"] = 1;
            QByteArray pl = QJsonDocument(pb).toJson(QJsonDocument::Compact);
            return runHttpSync(preq, &pl, 15000);
        };
        HttpResult pr = doZhipuPing(apiKey);
        if (!pr.ok && pr.httpStatus == 401) {
            const QString jwt = buildZhipuJwtToken(apiKey);
            if (!jwt.isEmpty()) pr = doZhipuPing(jwt);
        }
        if (pr.ok) {
            out.ok = true;
            out.httpStatus = pr.httpStatus;
            out.elapsedMs = pr.elapsedMs;
            out.models = presetModels(ChatProvider::ZhipuGlm);
            out.message = QStringLiteral("智谱清言 · GLM 连接成功（%1 ms），已载入官方对话模型清单（含免费 glm-4-flash）")
                              .arg(pr.elapsedMs);
            return out;
        }
        hr = pr;
    }

    out.httpStatus = hr.httpStatus;
    out.elapsedMs = hr.elapsedMs;
    if (!hr.ok) {
        if (hr.httpStatus == 401 && cfg.provider == ChatProvider::ZhipuGlm) {
            out.message = QStringLiteral("%1 · 请确认：若为智谱「编程套餐 Coding Plan」密钥，请将接口地址改为 https://open.bigmodel.cn/api/coding/paas/v4；若为标准 Key 请核对控制台是否已实名且密钥未停用")
                              .arg(hr.errorText);
        } else if (cfg.provider == ChatProvider::WorkBuddyLocal && hr.httpStatus == 0) {
            out.message = QStringLiteral("无法连接本机 WorkBuddy 接入层（%1），请确认 Node.js 可用且端口未被占用（%2）")
                              .arg(baseUrl, hr.errorText);
        } else {
            out.message = hr.errorText;
        }
        return out;
    }
    if (cfg.provider == ChatProvider::ZhipuGlm) {
        // 智谱 /models 常省略免费模型 glm-4-flash，先置顶官方常用模型再合并在线列表
        out.models = presetModels(ChatProvider::ZhipuGlm);
    }
    QJsonArray arr = QJsonDocument::fromJson(hr.body).object()["data"].toArray();
    for (const QJsonValue& mv : arr) {
        const QString id = mv.toObject()["id"].toString().trimmed();
        if (!id.isEmpty()) out.models.append(id);
    }
    out.models.removeDuplicates();
    out.ok = true;
    out.message = QStringLiteral("%1 连接成功（%2 ms），已拉取 %3 个可用模型")
                      .arg(providerDisplayName(cfg.provider))
                      .arg(hr.elapsedMs)
                      .arg(out.models.size());
    return out;
}

bool LlmClient::generateGeminiImage(const QString& baseUrl,
                                    const QString& model,
                                    const QString& apiKey,
                                    const QString& prompt,
                                    const QString& aspectRatio,
                                    const QString& savePath,
                                    QString* errOut) {
    const QString key = apiKey.trimmed();
    if (key.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("未提供 Gemini API Key");
        return false;
    }
    const QString m = model.trimmed().isEmpty() ? QStringLiteral("gemini-2.5-flash-image") : model.trimmed();
    const QString url = buildGeminiGenerateUrl(baseUrl, m);

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("x-goog-api-key", key.toUtf8());

    QJsonObject textPart;
    textPart["text"] = prompt;
    QJsonObject userTurn;
    userTurn["role"] = "user";
    userTurn["parts"] = QJsonArray{textPart};

    QJsonObject imageCfg;
    imageCfg["aspectRatio"] = aspectRatio.isEmpty() ? QStringLiteral("16:9") : aspectRatio;

    QJsonObject genCfg;
    genCfg["responseModalities"] = QJsonArray{"TEXT", "IMAGE"};
    genCfg["imageConfig"] = imageCfg;

    QJsonObject body;
    body["contents"] = QJsonArray{userTurn};
    body["generationConfig"] = genCfg;

    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    HttpResult hr = runHttpSync(req, &payload, 45000);
    if (!hr.ok) {
        if (errOut) *errOut = hr.errorText;
        return false;
    }

    QByteArray imgBytes;
    QString mime;
    if (!parseGeminiImageBase64(hr.body, &imgBytes, &mime, errOut)) {
        return false;
    }

    QImage img;
    if (!img.loadFromData(imgBytes) || img.isNull()) {
        if (errOut) *errOut = QStringLiteral("Gemini 返回的图像字节解码失败");
        return false;
    }
    QImage scaled = img.scaled(960, 540, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (scaled.width() > 960 || scaled.height() > 540) {
        scaled = scaled.copy((scaled.width() - 960) / 2, (scaled.height() - 540) / 2, 960, 540);
    }
    return scaled.save(savePath, "JPG", 92);
}

}  // namespace travel::aigc
