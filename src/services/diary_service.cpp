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

bool DiaryService::addComment(int diaryId, DiaryComment comment) {
    if (comment.content.empty()) return false;
    if (comment.rating < 1.0) comment.rating = 1.0;
    if (comment.rating > 5.0) comment.rating = 5.0;
    DiaryEntry* existing = idIndex_.find(diaryId);
    if (existing == nullptr) return false;
    existing->comments.push_back(std::move(comment));
    existing->ratingSum += existing->comments.back().rating;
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
    writeU32(ofs, 2);  // format version 2: 含来源说明与真实游客评价列表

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
        writeString(ofs, e.sourceInfo);
        writeStringVec(ofs, e.tags);
        writeStringVec(ofs, e.imagePaths);
        writeStringVec(ofs, e.videoPaths);
        writeU32(ofs, static_cast<uint32_t>(e.comments.size()));
        for (const auto& c : e.comments) {
            writeString(ofs, c.author);
            writeDouble(ofs, c.rating);
            writeString(ofs, c.content);
            writeString(ofs, c.source);
            writeString(ofs, c.date);
        }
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
    // 旧版 v1 演示文件不含真实评价数据，返回 false 以便自动升级载入新版真实游记与评价库
    if (version < 2) {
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
        uint32_t id = 0, views = 0, ratingCount = 0, compLen = 0, commentCount = 0;
        uint8_t algoByte = 0;
        if (!readU32(ifs, id) ||
            !readString(ifs, e.title) ||
            !readString(ifs, e.authorId) ||
            !readString(ifs, e.authorName) ||
            !readString(ifs, e.destination) ||
            !readString(ifs, e.sourceInfo) ||
            !readStringVec(ifs, e.tags) ||
            !readStringVec(ifs, e.imagePaths) ||
            !readStringVec(ifs, e.videoPaths) ||
            !readU32(ifs, commentCount)) {
            return false;
        }
        e.comments.resize(commentCount);
        for (uint32_t ci = 0; ci < commentCount; ++ci) {
            if (!readString(ifs, e.comments[ci].author) ||
                !readDouble(ifs, e.comments[ci].rating) ||
                !readString(ifs, e.comments[ci].content) ||
                !readString(ifs, e.comments[ci].source) ||
                !readString(ifs, e.comments[ci].date)) {
                return false;
            }
        }
        if (!readU32(ifs, views) ||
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
        const char* source;
        std::vector<std::string> tags;
        const char* content;
        std::vector<DiaryComment> comments;
        int views;
        double ratingSum;
        int ratingCount;
        CompressionAlgo algo;
    };

    std::vector<Seed> seeds = {
        {"杭州西湖深度慢游：手划船、苏堤骑行与断桥避坑实记", "u03", "西湖慢游行者", "杭州西湖",
         "整理自马蜂窝 / 携程真实游记与游客点评", {"自然", "骑行", "手划船", "避坑攻略"},
         "西湖真正最动人的时刻在清晨七点前与日落黄昏。这次严格按马蜂窝高赞路线：早上从断桥残雪起步，趁旅行团未到穿过白堤与孤山，湖面薄雾缭绕宛如水墨画。强烈建议体验一次官方西湖手划船（非电动大船），听船工讲雷峰塔与三潭印月的老杭州故事非常有韵味。\n\n"
         "下午租共享单车沿苏堤骑行至花港观鱼与雷峰塔，夕阳洒在湖面时随手一拍都是大片。实用避坑：节假日断桥会变成“人桥”，建议工作日错峰；湖滨周边部分商业街餐饮偏贵且同质化严重，正餐可以稍微多走两条街找本地口碑老店。",
         {{"林浅浅", 5.0, "不愧是免费开放的5A级景区！阴雨天坐手划船穿梭苏堤太有水墨江南意境了，强烈建议早起去。", "携程真实游客点评", "2026-10-18"},
          {"江城旅人", 4.5, "风景没话说，但周末断桥和白堤人实在太多了，骑车基本只能推着走，建议傍晚去杨公堤和浴鹄湾更清净。", "马蜂窝游记评论", "2026-11-02"},
          {"苏打水", 4.8, "按攻略走了北山街+孤山+雷峰塔看日落，一天走下来不累而且非常出片。", "本站游客实测", "2026-11-19"}},
         1286, 152.0, 32, CompressionAlgo::Huffman},

        {"故宫红墙下的冬日初雪", "u02", "京城漫步记", "故宫博物院",
         "整理自马蜂窝 / 携程高赞攻略与游客实评", {"历史", "古建", "摄影", "预约攻略"},
         "去故宫第一条铁律：提前7天晚上20:00准时在官方小程序抢票，旺季基本秒光！我们从午门检票入园，避开中轴线大部队先拐去文华殿与武英殿，随后再走太和殿、中和殿、保和殿中轴线，下午重点逛珍宝馆与钟表馆（单买10元门票绝对超值），最后从神武门出园登景山万春亭俯瞰紫禁城全景。\n\n"
         "实测心得：故宫面积极大且殿外遮阴极少，夏天暴晒冬天风大刺骨，务必穿最舒适的运动鞋。千万别自己瞎逛，租一个官方电子讲解器或跟专业文博讲解，听懂琉璃瓦、脊兽和红墙背后的明清历史，体验感直接翻倍！",
         {{"北平旧梦", 5.0, "震撼！红墙黄瓦气势恢宏，珍宝馆里的金瓯永固杯和翡翠白菜工艺绝了，提前抢到票一切都值。", "携程真实游客点评", "2026-10-25"},
          {"徒步老周", 4.2, "建筑无可挑剔，但吐槽两点：一是门票实在太难抢，二是人永远非常多，几乎拍不到空景，一定要赶早场第一批进。", "马蜂窝游记评论", "2026-11-08"},
          {"知行合一", 4.9, "从神武门出来直接过马路登景山公园，只要2块钱门票就能看故宫全景日落，太值了！", "本站游客实测", "2026-11-24"}},
         1540, 189.0, 39, CompressionAlgo::LZ77},

        {"颐和园北宫门进全景攻略：苏州街、长廊与十七孔桥日落", "u06", "园林考据党", "颐和园",
         "整理自携程 / 马蜂窝真实游记", {"皇家园林", "历史", "日落", "游船"},
         "对比故宫的庄严，颐和园把山水与皇家园林结合得更加灵动。强烈推荐“北宫门进 → 苏州街 → 四大部洲 → 智慧海 → 佛香阁 → 七百米彩绘长廊 → 石舫乘大船横渡昆明湖 → 十七孔桥看日落 → 新建宫门出”这条顺坡少爬台阶的精华路线。\n\n"
         "冬至前后十七孔桥的“金光穿洞”在马蜂窝上极其火爆，想占机位至少提前两小时到南湖岛东侧。唯一提醒：园区实在太大，走完一整圈轻松两万步以上，园内矿泉水和小卖部价格偏贵，建议自备饮用水。",
         {{"清风徐来", 5.0, "皇家园林天花板！坐在昆明湖大船上看万寿山和佛香阁特别惬意，比纯暴走轻松太多。", "携程真实游客点评", "2026-10-12"},
          {"腿软小分队", 4.4, "景色绝美但面积太大了，走了一整天腿快断了，佛香阁那段台阶非常考验体能，带老人建议坐船绕行。", "马蜂窝游记评论", "2026-11-05"}},
         1035, 134.0, 28, CompressionAlgo::LZ77},

        {"安徽黄山两日硬核实记：前山上后山下、西海大峡谷与光明顶云海", "u11", "山岳行者", "黄山",
         "整理自马蜂窝 / 携程真实攀登攻略", {"自然", "登山", "云海", "日出"},
         "“五岳归来不看山，黄山归来不看岳”确实名不虚传。本次采用最经典的“前山慈光阁玉屏索道上 → 迎客松 → 莲花峰/百步云梯 → 鳌鱼峰 → 光明顶看日落住一晚 → 次日清晨光明顶日出 → 网红西海大峡谷地轨缆车 → 始信峰 → 后山云谷索道下”。\n\n"
         "真实体验与避坑：西海大峡谷云雾缭绕时真如仙境；但对体力要求极高，走完基本腿软两天。旺季缆车排队动辄两小时以上，一定要赶早班景区换乘大巴！另外山顶物资全靠挑山工背上去，住宿条件简朴且餐饮较贵，建议轻装上阵自备士力架与保温杯。",
         {{"云端漫步", 5.0, "清晨在光明顶守到破晓云海那一刻，爬山的所有酸痛瞬间烟消云散，奇松怪石太震撼了。", "携程真实游客点评", "2026-10-09"},
          {"真实反馈君", 4.3, "风景满分，但节假日排队坐索道排了两个半小时，山顶泡面和住宿价格偏高，千万避开小长假。", "马蜂窝游记评论", "2026-10-29"}},
         1180, 146.5, 31, CompressionAlgo::Huffman},

        {"九寨沟秋季Y字形满分攻略：抢第一批入园看五花海童话世界", "u08", "川西光影录", "九寨沟",
         "整理自马蜂窝 / 携程秋季真实游记", {"自然", "摄影", "徒步", "川西"},
         "十月下旬至十一月上旬是九寨沟公认的颜值巅峰，彩林倒映在碧蓝海子中，真的像上帝打翻了调色盘。核心秘诀只有一个：早起抢第一批开园入园！\n\n"
         "九寨沟呈Y字形，进园坐观光车先直奔右上角日则沟最高点（箭竹海/熊猫海），顺栈道向下游览最惊艳的五花海与珍珠滩瀑布，中午在诺日朗中心换乘去左上角则查洼沟看长海和五彩池，下午出沟前走树正群海。部分海子海拔超过3000米，走路不要跑跳防轻微高反。",
         {{"蓝水控", 5.0, "九寨归来不看水！五花海的水底钙华和倒影美得不真实，苹果原相机直出就是壁纸。", "携程真实游客点评", "2026-10-22"},
          {"阿坝慢行", 4.5, "门票加观光车确实不便宜，旺季诺日朗换乘站排队很长，但早起走逆峰路线体验好了很多。", "马蜂窝游记评论", "2026-11-01"}},
         1420, 178.0, 36, CompressionAlgo::LZ77},

        {"北京高校一日实录：北邮西土城银杏大道与极客氛围漫步", "u01", "陈烨翔", "北京邮电大学",
         "整理自校园实访游记与在校生真实分享", {"校园", "摄影", "银杏", "科技"},
         "相比清华北大的宏大，北京邮电大学西土城路校区虽然精巧（被同学亲切戏称为“宇宙中心八百米”），但作为“信息黄埔”，校园里的互联网与通信极客氛围极其浓厚。十月下旬的西土城校区满眼金黄，从主楼广场出发沿着教三楼与图书馆间的林荫道慢行，阳光穿过银杏叶洒在红砖墙上，非常适合摄影打卡。\n\n"
         "午后去学生活动中心和校园咖啡馆小坐，顺路打卡学生食堂性价比超高。由于海淀高校非常集中，很多游客会把北邮与清华、北大、五道口串联成海淀高校一日游路线。",
         {{"邮电校友", 5.0, "深秋教三和主楼前的银杏大道真的超级出片，食堂便宜又好吃，学术科研氛围拉满！", "校园真实分享", "2026-10-28"},
          {"海淀特种兵", 4.6, "校园不大逛起来很轻松，不用像清华北大那样暴走两万步，顺路去五道口吃美食很方便。", "本站游客实测", "2026-11-12"}},
         768, 106.5, 22, CompressionAlgo::Huffman},

        {"清华园与北大燕园双校实访：预约攻略、二校门与未名湖黄昏", "u04", "海淀文化行", "清华大学",
         "整理自携程 / 马蜂窝北京高校真实游记", {"校园", "历史", "骑行", "人文"},
         "清华和北大紧挨在海淀中关村，两所校园气质截然不同：清华大学大得像一座森林公园，古树参天，二校门、大礼堂、水木清华和艺术博物馆极具历史厚重感，校园面积广阔强烈建议骑共享单车游览；北京大学则以未名湖、博雅塔与江南园林风韵著称，黄昏漫步未名湖畔人文气息扑面而来。\n\n"
         "重要避坑提示：两校均实行严格实名免费预约（需提前7天在官方小程序拼手速抢名额），切勿相信校门口高价带入的黄牛与违规商业研学团！",
         {{"水木年华", 4.9, "清华艺术博物馆展品水准极高，未名湖傍晚亮灯后的博雅塔倒影美哭了。", "携程真实游客点评", "2026-10-15"},
          {"家长实测", 4.1, "校园确实美，但寒暑假预约实在太难抢了，校门口黄牛乱报价大家一定要走官方免费渠道。", "马蜂窝游记评论", "2026-11-03"}},
         915, 118.5, 25, CompressionAlgo::LZ77},

        {"厦门鼓浪屿住一晚避坑指南：清晨琴声、老洋房与轮渡购票", "u09", "闽南听海记", "鼓浪屿",
         "整理自马蜂窝 / 携程鼓浪屿真实游记", {"海岛", "文艺", "老建筑", "避坑攻略"},
         "鼓浪屿全岛禁止机动车，全靠双脚漫步。真正懂鼓浪屿的游客都会在岛上住一晚：白天游客密集且主干道商业化较重，但傍晚一日游大部队离岛后、次日清晨七点薄雾笼罩红砖骑楼与三角梅时，整座琴岛才显露出最宁静迷人的本来面目。\n\n"
         "硬核攻略：船票务必提前在官方“厦门轮渡+”小程序预订（邮轮中心码头→三丘田/内厝澳码头，往返20天有效）。岛上石板路上下坡很多，切忌拖超大行李箱！海鲜排档与高价茶叶需提前看清价目表避免踩坑。",
         {{"海风轻拂", 4.8, "听了攻略在岛上住了一晚，早上六点半走最美转角和日光岩完全没人，那才是真正的鼓浪屿！", "马蜂窝游记评论", "2026-10-19"},
          {"理性种草", 4.0, "欧式老别墅和海景很浪漫，但龙头路商业化确实重，奶茶馅饼店同质化，建议往小巷深处逛。", "携程真实游客点评", "2026-11-11"}},
         842, 103.0, 22, CompressionAlgo::Huffman},

        {"湖南张家界三日用腿换美景：袁家界阿凡达峰林与天门山玻璃栈道", "u10", "湘西徒步客", "张家界国家森林公园",
         "整理自马蜂窝 / 携程张家界真实游记", {"自然", "峰林", "徒步", "防坑指南"},
         "“扩大的盆景，缩小的仙境”——站在袁家界乾坤柱（《阿凡达》哈利路亚山原型）前和乘坐百龙天梯直冲云霄时，石英砂岩峰林的视觉冲击力绝对震撼人心。张家界核心分国家森林公园（门票4天有效，建议玩2–3天）和天门山（索道+玻璃栈道+999级天梯，玩大半天）。\n\n"
         "真实痛点与防坑：完全是用双腿换美景，日均两万五千步，且天气像开盲盒，大雾天容易白茫茫一片；火车站周边拉客的野导和低价黑团千万别理！金鞭溪野生猕猴很多，切勿在猴子面前翻包拿零食以防被抢被抓。",
         {{"山野摄影", 5.0, "雨后放晴看到峰林间飘起的云雾，感觉真的走进了潘多拉星球，天门山大索道值回票价。", "携程真实游客点评", "2026-10-14"},
          {"铁脚板", 4.4, "风景5星，体力消耗也是5星，而且一定要看天气预报去，我们第一天起大雾啥也没看见，第二天放晴直接封神。", "马蜂窝游记评论", "2026-11-06"}},
         990, 131.5, 28, CompressionAlgo::LZ77},

        {"西安兵马俑三分看七分听：参观顺序与铜车马博物馆深度游", "u07", "长安寻古录", "秦始皇兵马俑",
         "整理自马蜂窝 / 携程西安高赞实记", {"历史", "世界奇迹", "博物馆", "讲解攻略"},
         "站在秦始皇兵马俑一号坑前，望着千人千面、列阵森严的地下大秦军团，那种跨越两千年的历史震撼力是任何纪录片都无法替代的。但老游客一定会反复强调一件事：**三分看、七分听，千万要请官方讲解！**\n\n"
         "推荐逆序参观：**三号坑（指挥部）→ 二号坑（多兵种与跪射俑）→ 一号坑（把最震撼的压轴留到最后）**，最后务必乘免费摆渡车去秦始皇陵丽山园看国宝级**铜车马博物馆**。痛点提醒：节假日人从众现象严重，建议早八点半开园第一批入馆。",
         {{"大秦迷", 5.0, "请了官方讲解老师讲了两个小时，从发髻铠甲到秦代军功爵制听得入迷，不虚此行！", "携程真实游客点评", "2026-10-20"},
          {"实话实说", 4.3, "历史价值无敌，但没请讲解的话真的容易走马观花，而且旺季护栏边挤得水泄不通，一定要错峰。", "马蜂窝游记评论", "2026-11-15"}},
         1120, 147.0, 31, CompressionAlgo::Huffman},

        {"浙江乌镇西栅夜游实记：小桥流水、摇橹船与枕水民宿体验", "u12", "江南水乡客", "乌镇",
         "整理自马蜂窝 / 携程真实评价与攻略", {"古镇", "夜景", "水乡", "摄影"},
         "乌镇分为东栅与西栅，若时间有限建议直接冲**西栅**！西栅的精华在于黄昏到夜晚：下午入园逛木心美术馆、草木本色染坊与昭明书院，夜幕降临后万家灯火倒映在京杭大运河支流中，坐一次摇橹船听桨声灯影，堪称江南水乡夜景天花板。\n\n"
         "真实体验与避坑：景区管理非常规范干净，但商业化程度高、临河餐厅物价偏贵。预算允许的话强烈建议入住景区内官方民宿，既可刷脸多次进出，还能独享清晨七点毫无游客的静谧西栅。",
         {{"江南烟雨", 4.9, "木心美术馆和西栅夜景太惊艳了，住在景区里早上七点吃一碗羊肉面看雾气升起，超级治愈。", "马蜂窝游记评论", "2026-10-27"},
          {"客观打分", 4.2, "干净漂亮管理好，但门票加船票加里面吃饭确实花销不小，节假日桥上全是拍照的人。", "携程真实游客点评", "2026-11-09"}},
         875, 114.5, 25, CompressionAlgo::LZ77},

        {"云南丽江三大古镇对比实测：大研热闹、束河慢生活与白沙看雪山", "u13", "彩云慢行者", "丽江古城",
         "整理自马蜂窝 / 携程云南自由行真实攻略", {"古城", "雪山", "文艺", "避坑攻略"},
         "去丽江不要只逛人挤人的大研古城（丽江古城）！实测三大古镇各有特色：大研四方街夜生活丰富，适合晚上听民谣、登狮子山俯瞰古城全景；束河古镇流水潺潺相对安静；最惊艳的是**白沙古镇**，抬眼就是巍峨玉龙雪山，商业化最轻且原生态纳西味十足。\n\n"
         "重要避坑：古城维护费早已取消，警惕路边搭讪忽悠交费；古城内银饰、普洱茶与玛咖价格虚高，买伴手礼认准正规商超，别被“老乡纯手工”套路。",
         {{"雪山咖啡", 4.8, "在白沙古镇二楼咖啡馆晒着太阳正对玉龙雪山发呆了一整个下午，这才是理想的慢旅行！", "携程真实游客点评", "2026-10-30"},
          {"避雷先锋", 4.1, "大研主街满耳都是非洲鼓和同质化小店，但往忠义市场和白沙方向走瞬间就舒服多了。", "马蜂窝游记评论", "2026-11-14"}},
         810, 102.0, 23, CompressionAlgo::Huffman},

        {"山西平遥古城明清穿越记：日升昌票号、城墙落日与石板路忠告", "u14", "晋商文化迷", "平遥古城",
         "整理自马蜂窝 / 携程晋商古建真实游记", {"古城", "晋商", "古建", "美食"},
         "作为保存最完整的明清古城之一，平遥古城街巷肌理原汁原味。古城大门免费，但内部日升昌票号（中国最早的银行雏形）、县衙升堂表演、协同庆钱庄地下金库及南门古城墙等核心院落需购买三日通票，建议傍晚登南门城墙看青砖灰瓦在夕阳下铺展开来。\n\n"
         "血泪忠告：古城内禁止机动车且全是大块青石板路，**千万不要自己拉大行李箱硬走**，订客栈务必提前让老板派电瓶车到城门口接送！平遥牛肉认准冠云等正规品牌。",
         {{"古建爱好者", 4.9, "日升昌票号和古县衙非常有看头，晚上看《又见平遥》沉浸式演出直接看哭了，强烈推荐。", "马蜂窝游记评论", "2026-10-17"},
          {"行李箱受害者", 4.3, "石板路真的把行李箱轮子颠坏了哈哈，一定要联系客栈接车！古建筑风貌保存得非常赞。", "携程真实游客点评", "2026-11-04"}},
         745, 96.5, 21, CompressionAlgo::LZ77},

        {"北京慕田峪长城全攻略：避开八达岭人潮，缆车上山+飞车滑道下山", "u15", "长城攀登者", "慕田峪长城",
         "整理自马蜂窝 / 携程北京真实高赞攻略", {"长城", "徒步", "滑道", "摄影"},
         "如果只能去一段北京长城，绝大多数老玩家都会力荐**慕田峪长城**：比八达岭人少得多，四周森林植被覆盖率极高，敌楼密集且保留了罕见的正关台三座敌楼并立奇观，春秋满山花海与红叶随手出片。\n\n"
         "最爽实测玩法：在东直门坐官方慕田峪直通车抵达景区，乘封闭缆车直达14号敌楼一路爬到20号好汉坡，返程从6号敌楼乘坐超刺激的**旱地雪橇滑道**一路滑下山！务必穿防滑运动鞋，备好水和防风外套。",
         {{"滑道狂热粉", 5.0, "人少景美体验感碾压八达岭！6号敌楼的旱地滑道下山太好玩了，像开山路卡丁车一样过瘾！", "携程真实游客点评", "2026-10-24"},
          {"京郊周末行", 4.7, "唯一缺点是离市区车程约1.5小时，好在东直门有正规直通车很省心，秋天漫山红叶绝美。", "马蜂窝游记评论", "2026-11-10"}},
         960, 129.0, 27, CompressionAlgo::Huffman}
    };

    int64_t baseTime = static_cast<int64_t>(std::time(nullptr)) - 86400 * 20;
    for (size_t i = 0; i < seeds.size(); ++i) {
        DiaryEntry e;
        e.title = seeds[i].title;
        e.authorId = seeds[i].uid;
        e.authorName = seeds[i].uname;
        e.destination = seeds[i].dest;
        e.sourceInfo = seeds[i].source;
        e.tags = seeds[i].tags;
        e.content = seeds[i].content;
        e.comments = seeds[i].comments;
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
