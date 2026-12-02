// tools/seed_users.cpp
// 成员 B：生成初始多用户数据集 data/users/users.csv
//
// 课程要求「支持多用户；用户 >= 10 人」。这里生成 12 个演示账号，
// 覆盖不同兴趣画像（自然山水 / 人文古迹 / 主题乐园 / 博物馆 / 亲子），
// 并写入若干收藏与浏览历史，使推荐引擎与「猜你喜欢」有初始依据。
//
// 密码：全部为 demo1234，用 UserService 的「每用户独立盐 + 迭代哈希」存摘要，
//       **CSV 中不出现明文密码**。演示时用 用户名 + demo1234 登录。
//
// 用法：
//   seed_users.exe [输出路径]       默认 data/users/users.csv
//   seed_users.exe --print          打印 CSV 到标准输出（不落盘，便于核对）
//
// 退出码：0 成功；1 写文件失败。

#include <cstdio>
#include <string>

#include "ds/array_list.h"
#include "services/user_service.h"
#include "storage/attraction_catalog.h"
#include "storage/user_store.h"

namespace {

struct SeedUser {
    const char* name;
    const char* tags;       // ';' 分隔的兴趣标签
    const char* favorites;  // 收藏的景点 QID，';' 分隔
    const char* history;    // 浏览过的景点 QID，';' 分隔（最近的在前）
};

// 12 个演示账号：兴趣画像互有区分，便于观察推荐结果的差异
const SeedUser kSeedUsers[] = {
    // 兴趣标签全部取自数据集真实的 category / tags 词表，保证兴趣加权真的能命中
    {"xiaoyu", "山;湖泊", "Q36034;Q502371", "Q4111;Q36034"},
    {"chenmo", "博物館;宮殿", "Q80290;Q71229", "Q80290;Q71229"},
    {"linxi", "主題公園;游乐园", "Q865312;Q605959", "Q865312"},
    {"zhaolei", "山;保护区", "Q36034;Q4111", "Q622616;Q4111"},
    {"sunqi", "古老城镇;島嶼", "Q500061;Q1025339", "Q500061"},
    {"wangfang", "動物園;水族館", "Q220083;Q2859205", "Q1067861;Q220083"},
    {"liuyang", "博物館", "Q855376", "Q80290;Q855376"},
    {"hejing", "山;湖泊", "Q112568;Q201294", "Q112568"},
    {"tangyu", "宮殿;寺庙", "Q71229;Q125445", "Q71229"},
    {"zhouwei", "島嶼;湖泊", "Q1025339;Q502371", "Q1025339"},
    {"xuqing", "文物保护单位;觀光洞穴", "Q273834;Q308805", "Q273834"},
    {"maliang", "山;国家5A级旅游景区", "Q120314;Q4034", "Q120314"},
};

const char* const kPassword = "demo1234";

void splitQids(const std::string& text, ts::ArrayList<std::string>* out) {
    out->clear();
    std::string current;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == ';') {
            if (!current.empty()) out->pushBack(current);
            current.clear();
            continue;
        }
        current.push_back(text[i]);
    }
}

}  // namespace

int main(int argc, char** argv) {
    const std::string defaultPath = "data/users/users.csv";
    std::string outPath = defaultPath;
    bool printOnly = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--print") {
            printOnly = true;
        } else if (!arg.empty() && arg[0] != '-') {
            outPath = arg;
        }
    }

    // 真实景点目录用于把 QID 映射成 uid（收藏/历史存 uid，避免依赖外部主键）
    ts::AttractionCatalog catalog;
    const bool catalogOk = catalog.load("data/raw/attractions.csv");
    if (!catalogOk) {
        std::printf("[WARN] 未找到 data/raw/attractions.csv，收藏与历史将留空\n");
    }

    ts::UserService service;
    ts::ArrayList<std::string> tags;
    ts::ArrayList<std::string> qids;

    const int kUserCount = static_cast<int>(sizeof(kSeedUsers) / sizeof(kSeedUsers[0]));
    for (int i = 0; i < kUserCount; ++i) {
        const SeedUser& seed = kSeedUsers[i];
        int uid = -1;
        const ts::UserResult result = service.registerUser(seed.name, kPassword, &uid);
        if (result != ts::UserResult::Ok) {
            std::printf("[ERROR] 注册失败 %s：%s\n", seed.name, ts::userResultMessage(result));
            return 1;
        }

        // 兴趣标签
        splitQids(seed.tags, &tags);
        service.setInterests(uid, tags);

        // 收藏
        splitQids(seed.favorites, &qids);
        for (int j = 0; j < qids.size(); ++j) {
            const ts::PoiCandidate* poi = catalog.byQid(qids[j]);
            if (poi != nullptr) service.addFavorite(uid, poi->uid);
        }

        // 浏览历史（数组最后一个元素是最近浏览，故倒序写入）
        splitQids(seed.history, &qids);
        for (int j = qids.size() - 1; j >= 0; --j) {
            const ts::PoiCandidate* poi = catalog.byQid(qids[j]);
            if (poi != nullptr) service.recordVisit(uid, poi->uid);
        }
    }

    // 让收藏与历史跨不同用户有区分度：给部分用户补一条最近浏览
    if (catalogOk && catalog.size() > 0) {
        const ts::UserRecord* record = service.findByName("xiaoyu");
        if (record != nullptr) service.recordVisit(record->uid, catalog.items()[0].uid);
    }

    const ts::ArrayList<std::string> lines = service.toCsvLines();
    if (printOnly) {
        for (int i = 0; i < lines.size(); ++i) std::printf("%s\n", lines[i].c_str());
        return 0;
    }

    std::string error;
    if (!ts::saveUsers(service, outPath, &error)) {
        std::printf("[ERROR] %s\n", error.c_str());
        return 1;
    }

    // 自检：重新读回并核对用户数与登录
    ts::UserService reloaded;
    const int loaded = ts::loadUsers(&reloaded, outPath, &error);
    int loginOk = 0;
    for (int i = 0; i < reloaded.userCount(); ++i) {
        int uid = -1;
        if (reloaded.login(reloaded.users()[i].name, kPassword, &uid) == ts::UserResult::Ok) {
            ++loginOk;
        }
    }
    std::printf("已生成 %s\n", outPath.c_str());
    std::printf("  写入用户数      : %d\n", service.userCount());
    std::printf("  读回用户数      : %d\n", loaded);
    std::printf("  密码校验通过    : %d / %d\n", loginOk, loaded);
    int tagTotal = 0;
    int favoriteTotal = 0;
    for (int i = 0; i < service.userCount(); ++i) {
        tagTotal += service.users()[i].interestTags.size();
        favoriteTotal += service.users()[i].favorites.size();
    }
    const double divisor = service.userCount() == 0 ? 1.0 : static_cast<double>(service.userCount());
    std::printf("  平均兴趣标签数  : %.1f\n", static_cast<double>(tagTotal) / divisor);
    std::printf("  平均收藏数      : %.1f\n", static_cast<double>(favoriteTotal) / divisor);
    return (loaded == service.userCount() && loginOk == loaded) ? 0 : 1;
}
