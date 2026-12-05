// 服务器存储自检工具（remote_check）
//
// 功能：用与 GUI 完全相同的 travel::net::RemoteStore 代码路径，对一个正在运行的
//       服务器做一次端到端往返验证：
//         1) 健康检查
//         2) 注册一个新账号（若已存在则改为登录）
//         3) 写入兴趣画像 -> 回读校验
//         4) 发布一篇日记  -> 回读校验（内容长度一致）
//         5) 列出用户 / 统计
//
// 时间复杂度：O(1) 次 HTTP 往返；与账号/日记规模无关（服务器侧索引）。
// 空间复杂度：O(1)。
// 边界条件：服务器不可达、注册重名、口令过短、日记正文为空时均返回非 0 并以
//           中文说明原因，不静默通过。
//
// 用法：
//   remote_check [--server=http://47.93.87.66:8710] [--name=xxx] [--password=xxx]

#include <QCoreApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDateTime>
#include <QTextStream>

#include "remote_store.h"

namespace {

QTextStream& out() {
    static QTextStream stream(stdout);
    return stream;
}

int fail(const QString& message) {
    out() << "FAIL  " << message << "\n";
    out().flush();
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("remote_check"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("服务器存储端到端自检"));
    parser.addHelpOption();
    const QCommandLineOption serverOption(
        QStringLiteral("server"),
        QStringLiteral("服务器地址，默认取 RemoteConfig 的配置链"),
        QStringLiteral("url"));
    const QCommandLineOption nameOption(QStringLiteral("name"),
                                        QStringLiteral("测试账号名（默认自动生成）"),
                                        QStringLiteral("name"));
    const QCommandLineOption passwordOption(QStringLiteral("password"),
                                            QStringLiteral("测试账号口令（默认 abc12345）"),
                                            QStringLiteral("password"));
    parser.addOption(serverOption);
    parser.addOption(nameOption);
    parser.addOption(passwordOption);
    parser.process(app);

    if (parser.isSet(serverOption)) {
        travel::net::RemoteStore::setGlobalOverride(parser.value(serverOption));
    }

    travel::net::RemoteStore remote;
    out() << "服务器：" << remote.config().baseUrl << "\n";

    // ---- 1. 健康检查 ----
    QString error;
    if (!remote.probe(&error)) {
        return fail(QStringLiteral("健康检查失败：%1").arg(error));
    }
    out() << "OK    健康检查通过\n";

    // ---- 2. 注册或登录 ----
    const QString name = parser.isSet(nameOption)
                             ? parser.value(nameOption)
                             : QStringLiteral("selfcheck_%1")
                                   .arg(QDateTime::currentSecsSinceEpoch());
    const QString password =
        parser.isSet(passwordOption) ? parser.value(passwordOption) : QStringLiteral("abc12345");

    int uid = -1;
    if (remote.registerUser(name, password, &uid, &error)) {
        out() << "OK    注册新账号 " << name << "，uid=" << uid << "\n";
    } else {
        out() << "     注册未成功（" << error << "），尝试登录既有账号…\n";
        if (!remote.login(name, password, &uid, &error)) {
            return fail(QStringLiteral("注册与登录均失败：%1").arg(error));
        }
        out() << "OK    登录既有账号 " << name << "，uid=" << uid << "\n";
    }

    // ---- 3. 兴趣画像往返 ----
    const QStringList tags{QStringLiteral("自检"), QStringLiteral("湖泊")};
    if (!remote.pushInterests(uid, tags, &error)) {
        return fail(QStringLiteral("写入兴趣画像失败：%1").arg(error));
    }
    travel::net::RemoteUserInfo info;
    if (!remote.fetchUser(uid, &info, &error)) {
        return fail(QStringLiteral("回读用户资料失败：%1").arg(error));
    }
    // 标签在库里是无序集合（服务端按 tag 排序返回），校验时只比内容、不比顺序。
    QStringList wantTags = tags;
    QStringList gotTags = info.interests;
    wantTags.sort();
    gotTags.sort();
    if (gotTags != wantTags) {
        return fail(QStringLiteral("兴趣画像回读不一致：写入 [%1]，读回 [%2]")
                        .arg(tags.join(QStringLiteral(",")),
                             info.interests.join(QStringLiteral(","))));
    }
    out() << "OK    兴趣画像往返一致（" << tags.size() << " 个标签）\n";

    // ---- 4. 日记往返 ----
    travel::DiaryEntry entry;
    entry.title = QStringLiteral("服务器自检日记 %1")
                      .arg(QDateTime::currentDateTime().toString(QStringLiteral("MM-dd HH:mm:ss")))
                      .toStdString();
    entry.authorName = name.toStdString();
    entry.authorId = name.toStdString();
    entry.destination = std::string("自检目的地");
    entry.sourceInfo = std::string("remote_check");
    entry.content = std::string(600, 'A');  // 固定长度，便于核对压缩前后字节数
    entry.tags.push_back("自检");
    entry.views = 0;
    entry.createdAt = static_cast<int64_t>(QDateTime::currentSecsSinceEpoch());
    entry.compressionAlgo = travel::CompressionAlgo::Huffman;

    int diaryId = 0;
    if (!remote.pushDiary(entry, &diaryId, &error)) {
        return fail(QStringLiteral("写入日记失败：%1").arg(error));
    }
    out() << "OK    日记已写入服务器，id=" << diaryId << "\n";

    std::vector<travel::DiaryEntry> all;
    if (!remote.fetchDiaries(&all, &error)) {
        return fail(QStringLiteral("回读日记失败：%1").arg(error));
    }
    const travel::DiaryEntry* mine = nullptr;
    for (const travel::DiaryEntry& item : all) {
        if (item.id == diaryId) mine = &item;
    }
    if (mine == nullptr) {
        return fail(QStringLiteral("回读日记时找不到 id=%1").arg(diaryId));
    }
    if (mine->title != entry.title || mine->content.size() != entry.content.size()) {
        return fail(QStringLiteral("日记回读不一致：标题或正文长度不同（写入 %1 字节，读回 %2 字节）")
                        .arg(entry.content.size())
                        .arg(mine->content.size()));
    }
    out() << "OK    日记往返一致（正文 " << static_cast<int>(mine->content.size()) << " 字节，"
          << "服务器共 " << static_cast<int>(all.size()) << " 篇）\n";

    // ---- 5. 列表与统计 ----
    QVector<travel::net::RemoteUserSummary> users;
    if (!remote.listUsers(&users, &error)) {
        return fail(QStringLiteral("列出用户失败：%1").arg(error));
    }
    bool found = false;
    for (const travel::net::RemoteUserSummary& summary : users) {
        if (summary.uid == uid) found = true;
    }
    if (!found) {
        return fail(QStringLiteral("用户列表中没有 uid=%1").arg(uid));
    }
    out() << "OK    用户列表可见（共 " << users.size() << " 个账号）\n";

    int userCount = 0;
    int diaryCount = 0;
    if (!remote.stats(&userCount, &diaryCount, &error)) {
        return fail(QStringLiteral("读取统计失败：%1").arg(error));
    }
    out() << "OK    服务器统计：用户 " << userCount << "，日记 " << diaryCount << "\n";

    out() << "\n=== 自检全部通过 ===\n";
    out().flush();
    return 0;
}
