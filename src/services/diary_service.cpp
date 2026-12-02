#include "services/diary_service.h"

#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

#include "ds/min_heap.h"

namespace travel::services {

namespace {

void writeU32(std::ostream& os, uint32_t v) {
    os.write(reinterpret_cast<const char*>(&v), sizeof(v));
}

bool readU32(std::istream& is, uint32_t& v) {
    return static_cast<bool>(is.read(reinterpret_cast<char*>(&v), sizeof(v)));
}

void writeI64(std::ostream& os, int64_t v) {
    os.write(reinterpret_cast<const char*>(&v), sizeof(v));
}

bool readI64(std::istream& is, int64_t& v) {
    return static_cast<bool>(is.read(reinterpret_cast<char*>(&v), sizeof(v)));
}

void writeDouble(std::ostream& os, double v) {
    os.write(reinterpret_cast<const char*>(&v), sizeof(v));
}

bool readDouble(std::istream& is, double& v) {
    return static_cast<bool>(is.read(reinterpret_cast<char*>(&v), sizeof(v)));
}

void writeString(std::ostream& os, const std::string& s) {
    writeU32(os, static_cast<uint32_t>(s.size()));
    if (!s.empty()) {
        os.write(s.data(), static_cast<std::streamsize>(s.size()));
    }
}

bool readString(std::istream& is, std::string& s) {
    uint32_t len = 0;
    if (!readU32(is, len)) return false;
    s.resize(len);
    if (len > 0) {
        return static_cast<bool>(is.read(s.data(), static_cast<std::streamsize>(len)));
    }
    return true;
}

void writeStringVec(std::ostream& os, const std::vector<std::string>& vec) {
    writeU32(os, static_cast<uint32_t>(vec.size()));
    for (const auto& s : vec) {
        writeString(os, s);
    }
}

bool readStringVec(std::istream& is, std::vector<std::string>& vec) {
    uint32_t n = 0;
    if (!readU32(is, n)) return false;
    vec.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        if (!readString(is, vec[i])) return false;
    }
    return true;
}

}  // namespace

DiaryService::DiaryService() : idIndex_(64), titleHashIndex_(64), destinationIndex_(64) {}

void DiaryService::indexEntry(const DiaryEntry& entry) {
    titleHashIndex_.insertOrAssign(entry.title, entry.id);
    titleSkipIndex_.insertOrAssign(entry.title, entry.id);

    auto& destList = destinationIndex_.getOrCreate(entry.destination);
    bool exists = false;
    for (int id : destList) {
        if (id == entry.id) {
            exists = true;
            break;
        }
    }
    if (!exists) {
        destList.push_back(entry.id);
    }

    std::string combined = entry.title + " " + entry.destination + " " + entry.content;
    for (const auto& t : entry.tags) {
        combined += " " + t;
    }
    fullTextIndex_.addDocument(entry.id, combined);
}

void DiaryService::unindexEntry(const DiaryEntry& entry) {
    titleHashIndex_.erase(entry.title);
    titleSkipIndex_.erase(entry.title);

    if (auto* destList = destinationIndex_.find(entry.destination)) {
        for (size_t i = 0; i < destList->size(); ++i) {
            if ((*destList)[i] == entry.id) {
                destList->erase(destList->begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        if (destList->empty()) {
            destinationIndex_.erase(entry.destination);
        }
    }
    fullTextIndex_.removeDocument(entry.id);
}

int DiaryService::addDiary(DiaryEntry entry) {
    if (entry.id <= 0) {
        entry.id = nextId_++;
    } else if (entry.id >= nextId_) {
        nextId_ = entry.id + 1;
    }
    if (entry.createdAt == 0) {
        entry.createdAt = static_cast<int64_t>(std::time(nullptr));
    }

    // 计算压缩后字节数，供界面与报告实时展示
    entry.originalContentBytes = entry.content.size();
    auto compressed = core::compressData(entry.content, entry.compressionAlgo);
    entry.compressedContentBytes = compressed.size();

    if (const DiaryEntry* old = idIndex_.find(entry.id)) {
        unindexEntry(*old);
    }
    idIndex_.insertOrAssign(entry.id, entry);
    indexEntry(entry);
    return entry.id;
}

bool DiaryService::removeDiary(int diaryId) {
    const DiaryEntry* existing = idIndex_.find(diaryId);
    if (existing == nullptr) {
        return false;
    }
    DiaryEntry copy = *existing;
    unindexEntry(copy);
    return idIndex_.erase(diaryId);
}

bool DiaryService::recordView(int diaryId) {
    DiaryEntry* existing = idIndex_.find(diaryId);
    if (existing == nullptr) {
        return false;
    }
    existing->views += 1;
    return true;
}

bool DiaryService::rateDiary(int diaryId, double score) {
    if (score < 1.0 || score > 5.0) {
        return false;
    }
    DiaryEntry* existing = idIndex_.find(diaryId);
    if (existing == nullptr) {
        return false;
    }
    existing->ratingSum += score;
    existing->ratingCount += 1;
    return true;
}

const DiaryEntry* DiaryService::getById(int diaryId) const {
    return idIndex_.find(diaryId);
}

std::vector<DiaryEntry> DiaryService::getAllDiaries() const {
    std::vector<DiaryEntry> list;
    list.reserve(idIndex_.size());
    idIndex_.forEach([&](int, const DiaryEntry& e) { list.push_back(e); });
    return list;
}

double DiaryService::computeCompositeScore(const DiaryEntry& entry,
                                           DiarySortMode mode,
                                           const std::vector<std::string>& userInterests) {
    if (mode == DiarySortMode::Hotness) {
        return static_cast<double>(entry.views);
    }
    if (mode == DiarySortMode::Rating) {
        return entry.averageRating();
    }
    // 综合推荐分：归一化热度 + 评分 + 兴趣标签匹配加权
    double hotScore = std::log1p(static_cast<double>(entry.views)) * 15.0;
    double rateScore = entry.averageRating() * 14.0;
    double interestBonus = 0.0;
    for (const auto& interest : userInterests) {
        if (interest.empty()) continue;
        bool matched = core::kmpContains(entry.destination, interest) ||
                       core::kmpContains(entry.title, interest);
        if (!matched) {
            for (const auto& tag : entry.tags) {
                if (core::kmpContains(tag, interest)) {
                    matched = true;
                    break;
                }
            }
        }
        if (matched) {
            interestBonus += 25.0;
        }
    }
    return hotScore + rateScore + interestBonus;
}

std::vector<DiaryEntry> DiaryService::recommendTopK(size_t k,
                                                    DiarySortMode mode,
                                                    const std::vector<std::string>& userInterests) const {
    std::vector<DiaryEntry> all = getAllDiaries();
    auto isBetter = [&](const DiaryEntry& a, const DiaryEntry& b) {
        double sa = computeCompositeScore(a, mode, userInterests);
        double sb = computeCompositeScore(b, mode, userInterests);
        if (std::fabs(sa - sb) > 1e-9) {
            return sa > sb;
        }
        if (a.views != b.views) {
            return a.views > b.views;
        }
        return a.id < b.id;
    };
    return ds::selectTopK(all, k, isBetter);
}

std::vector<DiaryEntry> DiaryService::searchByDestination(const std::string& destination,
                                                          DiarySortMode mode) const {
    std::vector<DiaryEntry> result;
    const auto* ids = destinationIndex_.find(destination);
    if (ids == nullptr) {
        return result;
    }
    result.reserve(ids->size());
    for (int id : *ids) {
        if (const DiaryEntry* e = idIndex_.find(id)) {
            result.push_back(*e);
        }
    }
    auto isBetter = [&](const DiaryEntry& a, const DiaryEntry& b) {
        double sa = computeCompositeScore(a, mode, {});
        double sb = computeCompositeScore(b, mode, {});
        if (std::fabs(sa - sb) > 1e-9) return sa > sb;
        return a.views > b.views;
    };
    ds::quickSort(result, isBetter);
    return result;
}

const DiaryEntry* DiaryService::findByExactTitle(const std::string& title, ExactIndexAlgo algo) const {
    const int* idPtr = (algo == ExactIndexAlgo::HashTable)
                           ? titleHashIndex_.find(title)
                           : titleSkipIndex_.find(title);
    if (idPtr == nullptr) {
        return nullptr;
    }
    return idIndex_.find(*idPtr);
}

std::vector<std::string> DiaryService::splitKeywords(const std::string& query) {
    std::vector<std::string> keywords;
    std::istringstream iss(query);
    std::string token;
    while (iss >> token) {
        if (!token.empty()) {
            keywords.push_back(token);
        }
    }
    return keywords;
}

std::vector<DiaryEntry> DiaryService::fullTextSearch(const std::string& query,
                                                     FullTextAlgo algo,
                                                     DiarySortMode sortMode,
                                                     double* elapsedMsOut) const {
    auto t0 = std::chrono::steady_clock::now();
    std::vector<DiaryEntry> matches;
    std::vector<std::string> keywords = splitKeywords(query);
    if (keywords.empty()) {
        if (elapsedMsOut) *elapsedMsOut = 0.0;
        return matches;
    }

    if (algo == FullTextAlgo::InvertedIndex) {
        std::vector<int> candidates = fullTextIndex_.searchCandidates(query);
        for (int id : candidates) {
            const DiaryEntry* e = idIndex_.find(id);
            if (!e) continue;
            std::string hay = e->title + " " + e->destination + " " + e->content;
            bool ok = true;
            for (const auto& kw : keywords) {
                if (!core::kmpContains(hay, kw)) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                matches.push_back(*e);
            }
        }
    } else if (algo == FullTextAlgo::ACAutomaton) {
        core::AhoCorasick ac;
        for (const auto& kw : keywords) {
            ac.addPattern(kw);
        }
        ac.build();
        idIndex_.forEach([&](int, const DiaryEntry& e) {
            std::string hay = e.title + " " + e.destination + " " + e.content;
            if (ac.matchesAll(hay)) {
                matches.push_back(e);
            }
        });
    } else {
        idIndex_.forEach([&](int, const DiaryEntry& e) {
            std::string hay = e.title + " " + e.destination + " " + e.content;
            bool ok = true;
            for (const auto& kw : keywords) {
                bool found = (algo == FullTextAlgo::KMP)
                                 ? core::kmpContains(hay, kw)
                                 : core::boyerMooreContains(hay, kw);
                if (!found) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                matches.push_back(e);
            }
        });
    }

    auto isBetter = [&](const DiaryEntry& a, const DiaryEntry& b) {
        double sa = computeCompositeScore(a, sortMode, {});
        double sb = computeCompositeScore(b, sortMode, {});
        if (std::fabs(sa - sb) > 1e-9) return sa > sb;
        return a.views > b.views;
    };
    ds::quickSort(matches, isBetter);

    auto t1 = std::chrono::steady_clock::now();
    if (elapsedMsOut) {
        *elapsedMsOut = std::chrono::duration<double, std::milli>(t1 - t0).count();
    }
    return matches;
}

bool DiaryService::saveToFile(const std::string& filePath, CompressionAlgo defaultAlgo) const {
    std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    const char magic[4] = {'T', 'D', 'A', 'T'};
    ofs.write(magic, 4);
    writeU32(ofs, 1);  // format version

    auto entries = getAllDiaries();
    writeU32(ofs, static_cast<uint32_t>(entries.size()));
    for (const auto& e : entries) {
        CompressionAlgo algo = (e.compressionAlgo == CompressionAlgo::None) ? defaultAlgo : e.compressionAlgo;
        std::vector<uint8_t> compressed = core::compressData(e.content, algo);

        writeU32(ofs, static_cast<uint32_t>(e.id));
        writeString(ofs, e.title);
        writeString(ofs, e.authorId);
        writeString(ofs, e.authorName);
        writeString(ofs, e.destination);
        writeStringVec(ofs, e.tags);
        writeStringVec(ofs, e.imagePaths);
        writeStringVec(ofs, e.videoPaths);
        writeU32(ofs, static_cast<uint32_t>(e.views));
        writeDouble(ofs, e.ratingSum);
        writeU32(ofs, static_cast<uint32_t>(e.ratingCount));
        writeI64(ofs, e.createdAt);
        uint8_t algoByte = static_cast<uint8_t>(algo);
        ofs.write(reinterpret_cast<const char*>(&algoByte), 1);
        writeU32(ofs, static_cast<uint32_t>(compressed.size()));
        if (!compressed.empty()) {
            ofs.write(reinterpret_cast<const char*>(compressed.data()),
                      static_cast<std::streamsize>(compressed.size()));
        }
    }
    return static_cast<bool>(ofs);
}

bool DiaryService::loadFromFile(const std::string& filePath) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    char magic[4] = {0};
    if (!ifs.read(magic, 4) || magic[0] != 'T' || magic[1] != 'D' || magic[2] != 'A' || magic[3] != 'T') {
        return false;
    }
    uint32_t version = 0;
    uint32_t count = 0;
    if (!readU32(ifs, version) || !readU32(ifs, count)) {
        return false;
    }

    idIndex_.clear();
    titleHashIndex_.clear();
    titleSkipIndex_.clear();
    destinationIndex_.clear();
    fullTextIndex_.clear();
    nextId_ = 1;

    for (uint32_t i = 0; i < count; ++i) {
        DiaryEntry e;
        uint32_t id = 0, views = 0, ratingCount = 0, compLen = 0;
        uint8_t algoByte = 0;
        if (!readU32(ifs, id) ||
            !readString(ifs, e.title) ||
            !readString(ifs, e.authorId) ||
            !readString(ifs, e.authorName) ||
            !readString(ifs, e.destination) ||
            !readStringVec(ifs, e.tags) ||
            !readStringVec(ifs, e.imagePaths) ||
            !readStringVec(ifs, e.videoPaths) ||
            !readU32(ifs, views) ||
            !readDouble(ifs, e.ratingSum) ||
            !readU32(ifs, ratingCount) ||
            !readI64(ifs, e.createdAt) ||
            !ifs.read(reinterpret_cast<char*>(&algoByte), 1) ||
            !readU32(ifs, compLen)) {
            return false;
        }
        std::vector<uint8_t> compBytes(compLen);
        if (compLen > 0 &&
            !ifs.read(reinterpret_cast<char*>(compBytes.data()), static_cast<std::streamsize>(compLen))) {
            return false;
        }
        e.id = static_cast<int>(id);
        e.views = static_cast<int>(views);
        e.ratingCount = static_cast<int>(ratingCount);
        e.compressionAlgo = static_cast<CompressionAlgo>(algoByte);
        e.content = core::decompressData(compBytes, e.compressionAlgo);
        e.originalContentBytes = e.content.size();
        e.compressedContentBytes = compBytes.size();

        if (e.id >= nextId_) {
            nextId_ = e.id + 1;
        }
        idIndex_.insertOrAssign(e.id, e);
        indexEntry(e);
    }
    return true;
}

void DiaryService::seedSampleData() {
    if (!idIndex_.empty()) {
        return;
    }
    struct Seed {
        const char* title;
        const char* uid;
        const char* uname;
        const char* dest;
        std::vector<std::string> tags;
        const char* content;
        int views;
        double ratingSum;
        int ratingCount;
        CompressionAlgo algo;
    };

    std::vector<Seed> seeds = {
        {"北邮西土城秋日银杏漫步指南", "u01", "陈烨翔", "北京邮电大学", {"校园", "摄影", "银杏"},
         "十月下旬的北京邮电大学西土城校区满眼金黄。从主楼广场出发，沿着教三楼与图书馆之间的林荫道慢行，阳光穿过银杏叶洒在红砖墙上。午后去学生活动中心喝一杯热美式，再步行至操场看日落，整条校园路线轻松惬意，非常适合摄影打卡与校园散步。",
         528, 96.0, 20, CompressionAlgo::Huffman},
        {"故宫红墙下的冬日初雪", "u02", "RobyYoung", "故宫博物院", {"历史", "摄影", "古建"},
         "清晨八点半从午门入园，避开人流高峰直奔太和殿与珍宝馆。雪后的朱红宫墙与琉璃瓦格外庄重，沿着中轴线一路向北走到景山公园万春亭俯瞰全景。建议合理规划多点参观顺序，节省步行体力，同时利用景区语音导览深入理解明清建筑艺术。",
         912, 145.5, 30, CompressionAlgo::LZ77},
        {"西湖断桥残雪与苏堤骑行日记", "u03", "林晓晴", "杭州西湖", {"自然", "骑行", "美食"},
         "清晨租一辆单车从断桥残雪出发，穿过白堤与孤山，湖面薄雾缭绕。中午在楼外楼品尝西湖醋鱼与龙井虾仁，下午沿苏堤骑行至雷峰塔与花港观鱼。景区内步行与电瓶车路线分明，结合拥挤度选择绕行小路能节省近半小时时间。",
         784, 117.0, 25, CompressionAlgo::Huffman},
        {"清华园荷塘月色与二校门深度游", "u04", "周子涵", "清华大学", {"校园", "历史", "骑行"},
         "清华大学校园面积广阔，骑行是最省时的交通方式。从南门进入后依次打卡二校门、大礼堂、清华大学艺术博物馆与荷塘月色亭。校园自行车道连接主要教学楼与食堂，推荐在紫荆园食堂用餐，性价比极高。",
         640, 108.0, 23, CompressionAlgo::LZ77},
        {"北大未名湖博雅塔黄昏随笔", "u05", "赵明轩", "北京大学", {"校园", "人文", "摄影"},
         "从北大西门步入燕园，未名湖畔柳影婆娑，博雅塔倒映在湖水中静谧迷人。沿湖步行一周顺路探访赛克勒考古与艺术博物馆，傍晚在农园食堂打卡特色小吃，人文气息浓厚。",
         595, 92.5, 19, CompressionAlgo::Huffman},
        {"颐和园昆明湖长廊全攻略", "u06", "孙雨桐", "颐和园", {"皇家园林", "历史", "自然"},
         "从北宫门进园先游苏州街与四大部洲，随后下山沿七百米彩绘长廊漫步，细赏每一幅历史典故画作。下午乘画舫横渡昆明湖前往十七孔桥，在夕阳金光穿洞时定格最美瞬间。",
         702, 123.0, 26, CompressionAlgo::LZ77},
        {"西安兵马俑与大唐不夜城穿越之旅", "u07", "王俊杰", "秦始皇兵马俑", {"历史", "博物馆", "美食"},
         "上午在一号坑感受千人千面的大秦军阵震撼，随后参观铜车马博物馆。傍晚回到市区大唐不夜城，华灯初上宛如盛唐画卷，顺路品尝肉夹馍、凉皮与羊肉泡馍。",
         865, 138.0, 28, CompressionAlgo::Huffman},
        {"九寨沟五花海翡翠童话世界", "u08", "李思瑶", "九寨沟", {"自然", "摄影", "徒步"},
         "景区观光车与木栈道结合得非常高效：上午乘车直达箭竹海与熊猫海，沿栈道下行欣赏五花海绚丽的水下钙华与五彩倒影，下午游览长海与诺日朗瀑布，处处如油画般梦幻。",
         1024, 174.0, 35, CompressionAlgo::LZ77},
        {"鼓浪屿琴声与老洋房慢生活", "u09", "张宇航", "鼓浪屿", {"海岛", "文艺", "美食"},
         "登岛后放慢脚步，穿梭在日光岩、菽庄花园与风琴博物馆之间。红砖骑楼与三角梅相映成趣，沿途品尝沙茶面、海蛎煎与手工馅饼，海风拂面令人流连忘返。",
         488, 79.0, 17, CompressionAlgo::Huffman},
        {"张家界天门山云海玻璃栈道惊艳体验", "u10", "刘佳怡", "张家界国家森林公园", {"自然", "探险", "摄影"},
         "乘坐亚洲最长高山客运索道直上天门山顶，穿行在云雾缭绕的玻璃栈道与鬼谷栈道上视野极其壮阔。次日游览袁家界乾坤柱与金鞭溪，奇峰林立令人叹为观止。",
         671, 112.5, 24, CompressionAlgo::LZ77}
    };

    int64_t baseTime = static_cast<int64_t>(std::time(nullptr)) - 86400 * 15;
    for (size_t i = 0; i < seeds.size(); ++i) {
        DiaryEntry e;
        e.title = seeds[i].title;
        e.authorId = seeds[i].uid;
        e.authorName = seeds[i].uname;
        e.destination = seeds[i].dest;
        e.tags = seeds[i].tags;
        e.content = seeds[i].content;
        e.views = seeds[i].views;
        e.ratingSum = seeds[i].ratingSum;
        e.ratingCount = seeds[i].ratingCount;
        e.createdAt = baseTime + static_cast<int64_t>(i) * 86400;
        e.compressionAlgo = seeds[i].algo;
        addDiary(std::move(e));
    }
}

std::vector<BenchmarkRow> DiaryService::runPerformanceBenchmarks() {
    std::vector<BenchmarkRow> rows;

    // 1. 精确标题查询对比：HashTable O(1) vs SkipList O(log n)（2000 篇日记，2000 次查询）
    constexpr int kExactN = 2000;
    ds::HashTable<std::string, int> ht(64);
    ds::SkipList<std::string, int> sl;
    std::vector<std::string> titles;
    titles.reserve(kExactN);
    for (int i = 0; i < kExactN; ++i) {
        std::string t = "个性化旅游日记_景区编号_" + std::to_string(i) + "_北京邮电大学";
        titles.push_back(t);
        ht.insertOrAssign(t, i);
        sl.insertOrAssign(t, i);
    }

    auto t0 = std::chrono::steady_clock::now();
    int hitHt = 0;
    for (int i = 0; i < kExactN; ++i) {
        if (ht.find(titles[static_cast<size_t>((i * 37) % kExactN)]) != nullptr) ++hitHt;
    }
    auto t1 = std::chrono::steady_clock::now();
    double htMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    t0 = std::chrono::steady_clock::now();
    int hitSl = 0;
    for (int i = 0; i < kExactN; ++i) {
        if (sl.find(titles[static_cast<size_t>((i * 37) % kExactN)]) != nullptr) ++hitSl;
    }
    t1 = std::chrono::steady_clock::now();
    double slMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    rows.push_back({"精确标题查找", "自研动态哈希表 HashTable O(1)", "2000条日记 × 2000次查询", htMs,
                    "命中 " + std::to_string(hitHt) + "/2000"});
    rows.push_back({"精确标题查找", "自研跳表 SkipList O(log n)", "2000条日记 × 2000次查询", slMs,
                    "命中 " + std::to_string(hitSl) + "/2000"});

    // 2. Top-10 推荐对比：MinHeap 局部排序 O(N log K) vs QuickSort 完全排序 O(N log N)（5000 篇日记）
    constexpr int kSortN = 5000;
    std::vector<DiaryEntry> sortPool;
    sortPool.reserve(kSortN);
    for (int i = 0; i < kSortN; ++i) {
        DiaryEntry e;
        e.id = i + 1;
        e.views = (i * 7919 + 104729) % 10000;
        e.ratingSum = static_cast<double>((i % 50) + 10);
        e.ratingCount = 10;
        sortPool.push_back(std::move(e));
    }
    auto betterViews = [](const DiaryEntry& a, const DiaryEntry& b) {
        if (a.views != b.views) return a.views > b.views;
        return a.id < b.id;
    };

    t0 = std::chrono::steady_clock::now();
    auto top10Heap = ds::selectTopK(sortPool, 10, betterViews);
    t1 = std::chrono::steady_clock::now();
    double heapMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    auto sortCopy = sortPool;
    t0 = std::chrono::steady_clock::now();
    ds::quickSort(sortCopy, betterViews);
    t1 = std::chrono::steady_clock::now();
    double qsMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    rows.push_back({"Top-10 日记推荐", "自研最小堆局部排序 O(N log K)", "5000条日记取前10", heapMs,
                    "Top1热度=" + std::to_string(top10Heap.empty() ? 0 : top10Heap[0].views)});
    rows.push_back({"Top-10 日记推荐", "自研快速排序完全排序 O(N log N)", "5000条日记全排", qsMs,
                    "Top1热度=" + std::to_string(sortCopy.empty() ? 0 : sortCopy[0].views)});

    // 3. 全文检索对比：倒排索引 vs KMP vs Boyer-Moore vs AC自动机（800 篇长日记，多关键词查询）
    DiaryService benchSvc;
    const std::string baseParagraph =
        "在假期的个性化旅游活动中，我们规划了最优参观线路，游览了图书馆、教学楼、湖畔广场与历史博物馆。"
        "沿途记录了丰富的照片与文字日记，体验了校园自行车与景区电瓶车混合路线导航。";
    for (int i = 0; i < 800; ++i) {
        DiaryEntry e;
        e.title = "压测日记_" + std::to_string(i);
        e.authorId = "bench";
        e.authorName = "压测用户";
        e.destination = (i % 20 == 0) ? "北京邮电大学" : "风景名胜区_" + std::to_string(i % 40);
        e.content = baseParagraph + baseParagraph;
        if (i % 17 == 0) {
            e.content += " 特别推荐银杏大道摄影与西湖醋鱼美食打卡。";
        }
        e.views = i % 500;
        e.compressionAlgo = CompressionAlgo::None;
        benchSvc.addDiary(std::move(e));
    }

    const std::string query = "银杏 摄影";
    double invMs = 0.0, kmpMs = 0.0, bmMs = 0.0, acMs = 0.0;
    auto rInv = benchSvc.fullTextSearch(query, FullTextAlgo::InvertedIndex, DiarySortMode::Hotness, &invMs);
    auto rKmp = benchSvc.fullTextSearch(query, FullTextAlgo::KMP, DiarySortMode::Hotness, &kmpMs);
    auto rBm = benchSvc.fullTextSearch(query, FullTextAlgo::BoyerMoore, DiarySortMode::Hotness, &bmMs);
    auto rAc = benchSvc.fullTextSearch(query, FullTextAlgo::ACAutomaton, DiarySortMode::Hotness, &acMs);

    rows.push_back({"全文检索", "倒排索引 (自研HashTable)", "800篇日记, 关键词: 银杏 摄影", invMs,
                    "命中 " + std::to_string(rInv.size()) + " 篇"});
    rows.push_back({"全文检索", "KMP 多关键词顺序匹配", "800篇日记, 关键词: 银杏 摄影", kmpMs,
                    "命中 " + std::to_string(rKmp.size()) + " 篇"});
    rows.push_back({"全文检索", "Boyer-Moore-Horspool", "800篇日记, 关键词: 银杏 摄影", bmMs,
                    "命中 " + std::to_string(rBm.size()) + " 篇"});
    rows.push_back({"全文检索", "AC自动机多模式匹配", "800篇日记, 关键词: 银杏 摄影", acMs,
                    "命中 " + std::to_string(rAc.size()) + " 篇"});

    // 4. 无损压缩对比：Huffman vs LZ77（约 25KB 中文旅游日记文本）
    std::string corpus;
    for (int i = 0; i < 60; ++i) {
        corpus += "【旅游日记 #" + std::to_string(i) + "】" + baseParagraph + "\n";
    }
    auto huffM = core::benchmarkCompression(corpus, CompressionAlgo::Huffman);
    auto lz77M = core::benchmarkCompression(corpus, CompressionAlgo::LZ77);

    auto fmtPct = [](double ratio) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(1) << (ratio * 100.0) << "%";
        return oss.str();
    };

    rows.push_back({"无损压缩", "自研 Huffman 编码", std::to_string(huffM.originalBytes) + " 字节日记文本",
                    huffM.encodeMs + huffM.decodeMs,
                    "压缩后 " + std::to_string(huffM.compressedBytes) + "B (比率 " + fmtPct(huffM.ratio()) +
                        ", 校验=" + (huffM.losslessVerified ? "PASS" : "FAIL") + ")"});
    rows.push_back({"无损压缩", "自研 LZ77 滑动窗口", std::to_string(lz77M.originalBytes) + " 字节日记文本",
                    lz77M.encodeMs + lz77M.decodeMs,
                    "压缩后 " + std::to_string(lz77M.compressedBytes) + "B (比率 " + fmtPct(lz77M.ratio()) +
                        ", 校验=" + (lz77M.losslessVerified ? "PASS" : "FAIL") + ")"});

    return rows;
}

}  // namespace travel::services
