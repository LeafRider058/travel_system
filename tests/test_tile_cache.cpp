// tests/test_tile_cache.cpp
// 瓦片缓存淘汰逻辑的回归测试。
//
// 重点验证三件事：
//   1. 未超上限时一张都不删（不能误伤正在用的缓存）
//   2. 超上限后删到 70%（不是删光，避免下次全部重新下载）
//   3. 删的是最旧的（LRU 语义，最新渲染过的必须留住）
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QString>
#include <QTemporaryDir>
#include <chrono>
#include <cstdio>
#include <filesystem>

#include "map_tiles.h"

namespace fs = std::filesystem;

namespace {

int gFailures = 0;

void check(bool ok, const char* what) {
    if (ok) {
        std::fprintf(stderr, "PASS  %s\n", what);
    } else {
        ++gFailures;
        std::fprintf(stderr, "FAIL  %s\n", what);
    }
}

int countTiles() {
    return QDir(QStringLiteral("cache/tiles"))
        .entryList(QStringList{QStringLiteral("*.png")}, QDir::Files)
        .size();
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    // 沙箱：绝不碰真实的 cache/tiles，否则测试会删掉用户已经下载好的瓦片
    QTemporaryDir sandbox;
    if (!sandbox.isValid()) {
        std::fprintf(stderr, "FAIL  cannot create sandbox\n");
        return 1;
    }
    QDir::setCurrent(sandbox.path());
    QDir().mkpath(QStringLiteral("cache/tiles"));

    constexpr int kTotal = 120;
    const auto base = fs::file_time_type::clock::now();
    for (int i = 0; i < kTotal; ++i) {
        const QString path = QStringLiteral("cache/tiles/test_%1.png").arg(i);
        QFile f(path);
        if (f.open(QIODevice::WriteOnly)) {
            f.write("x");
            f.close();
        }
        // i 越小 = 越旧。保持 1 小时间隔，避开排序精度问题
        fs::last_write_time(path.toStdString(), base - std::chrono::hours(kTotal - i));
    }
    check(countTiles() == kTotal, "120 tiles created");

    // 未超上限：反复调用也不应删任何东西
    for (int i = 0; i < 64 * 2; ++i) {
        travel::ui::pruneTileCacheIfNeeded(1000);
    }
    check(countTiles() == kTotal, "under limit: nothing pruned");

    // 超上限：120 > 100，应删到 70
    for (int i = 0; i < 64; ++i) {
        travel::ui::pruneTileCacheIfNeeded(100);
    }
    const int after = countTiles();
    check(after == 70, "over limit: pruned down to 70%");
    check(after > 0, "over limit: never wipes the cache");

    // LRU：最旧的必须被删，最新的必须留着
    check(!QFile::exists(QStringLiteral("cache/tiles/test_0.png")), "oldest tile evicted");
    check(QFile::exists(QStringLiteral("cache/tiles/test_119.png")), "newest tile kept");
    check(!QFile::exists(QStringLiteral("cache/tiles/test_10.png")), "clearly stale tile evicted");
    check(QFile::exists(QStringLiteral("cache/tiles/test_60.png")), "recent tile kept");

    if (gFailures > 0) {
        std::fprintf(stderr, "tile cache tests: %d FAILED\n", gFailures);
        return 1;
    }
    std::fprintf(stderr, "tile cache tests: all passed\n");
    return 0;
}
