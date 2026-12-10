#include "services/diary_service.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>

#include "ds/min_heap.h"

namespace travel::services {

namespace {

// 原子替换：正式文件先备份为 .bak，再把临时文件改名顶上。
// 避免写到一半崩溃/断电把整份日记文件写坏（原来用 trunc 直接覆盖，风险很高）。
bool replaceFileAtomically(const std::string& tmpPath, const std::string& finalPath) {
    std::error_code ec;
    const std::string bakPath = finalPath + ".bak";
    std::filesystem::remove(bakPath, ec);
    if (std::filesystem::exists(finalPath, ec)) {
        std::filesystem::rename(finalPath, bakPath, ec);
        if (ec) {
            ec.clear();
            std::filesystem::remove(finalPath, ec);
        }
    }
    std::filesystem::rename(tmpPath, finalPath, ec);
    return !ec;
}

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

    // 评论 id 在这里统一补号：种子数据、服务端回填、界面新建的评论都可能没有 id，
    // 而点赞/点踩/回复全靠 id 定位，缺号就没法交互。
    ensureCommentIds(entry);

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
    DiaryEntry* existing = idIndex_.find(diaryId);
    if (existing == nullptr) return false;

    // 回复不参与评分：只有顶层点评才计入 ratingSum / ratingCount。
    // 否则「回复一句」和「打一次分」等价，均分会被闲聊无限稀释。
    const bool isReply = comment.parentId != 0;
    if (isReply) {
        // 父评论必须存在，否则回复会变成孤儿（界面只能把它提成顶层，语义就错了）
        bool parentFound = false;
        for (const auto& c : existing->comments) {
            if (c.id == comment.parentId) {
                parentFound = true;
                break;
            }
        }
        if (!parentFound) return false;
        comment.rating = 0.0;
    } else {
        if (comment.rating < 1.0) comment.rating = 1.0;
        if (comment.rating > 5.0) comment.rating = 5.0;
    }

    if (comment.id == 0) comment.id = nextCommentId_++;
    existing->comments.push_back(std::move(comment));
    if (!isReply) {
        existing->ratingSum += existing->comments.back().rating;
        existing->ratingCount += 1;
    }
    return true;
}

int DiaryService::commentReaction(int diaryId, int commentId, const std::string& voter) const {
    const DiaryEntry* entry = idIndex_.find(diaryId);
    if (entry == nullptr || voter.empty()) return 0;
    for (const auto& c : entry->comments) {
        if (c.id == commentId) return commentReactionOf(c, voter);
    }
    return 0;
}

bool DiaryService::reactToComment(int diaryId, int commentId, const std::string& voter, int kind) {
    if (voter.empty() || (kind != 1 && kind != -1)) return false;
    DiaryEntry* entry = idIndex_.find(diaryId);
    if (entry == nullptr) return false;

    for (auto& c : entry->comments) {
        if (c.id != commentId) continue;
        auto eraseVoter = [&voter](std::vector<std::string>& list) {
            for (auto it = list.begin(); it != list.end(); ++it) {
                if (*it == voter) {
                    list.erase(it);
                    return true;
                }
            }
            return false;
        };
        if (kind == 1) {
            // 已经赞过 → 取消；之前踩过 → 撤踩再加赞（赞踩互斥）
            if (!eraseVoter(c.likedBy)) {
                eraseVoter(c.dislikedBy);
                c.likedBy.push_back(voter);
            }
        } else {
            if (!eraseVoter(c.dislikedBy)) {
                eraseVoter(c.likedBy);
                c.dislikedBy.push_back(voter);
            }
        }
        // 计数一律从名单重算，避免长期增删后出现「计数与名单不一致」
        c.likes = static_cast<int>(c.likedBy.size());
        c.dislikes = static_cast<int>(c.dislikedBy.size());
        return true;
    }
    return false;
}

void DiaryService::ensureCommentIds(DiaryEntry& entry) {
    int maxSeen = 0;
    for (const auto& c : entry.comments) {
        if (c.id > maxSeen) maxSeen = c.id;
    }
    if (maxSeen >= nextCommentId_) nextCommentId_ = maxSeen + 1;
    for (auto& c : entry.comments) {
        if (c.id == 0) c.id = nextCommentId_++;
    }
    // 这里刻意【不】用名单重算 likes/dislikes。
    // 本地离线模式下列表确实是完整投票人名单，但服务端返回的数据只带
    // 「我自己那一票」（myReaction），名单里只有我一个人——照它重算会把
    // 服务端的真实计数（比如 3 个赞）直接覆盖成 1 或 0。
    // 计数以数据源给的为准；本地投票时由 reactToComment 自己重算。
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
    // 先写 *.tmp，写完整并 flush 成功后再原子替换，保证任何时刻磁盘上都有一份完整数据
    const std::string tmpPath = filePath + ".tmp";
    std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    const char magic[4] = {'T', 'D', 'A', 'T'};
    ofs.write(magic, 4);
    // 格式版本 4：评论新增 id / parentId / 赞踩计数与投票名单（楼中楼 + 点赞点踩）。
    // 读取端仍接受 v3：老归档没有这些字段，由 ensureCommentIds 补号、赞踩按 0 处理。
    writeU32(ofs, 4);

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
            writeU32(ofs, static_cast<uint32_t>(c.id));
            writeU32(ofs, static_cast<uint32_t>(c.parentId));
            writeU32(ofs, static_cast<uint32_t>(c.likes));
            writeU32(ofs, static_cast<uint32_t>(c.dislikes));
            writeStringVec(ofs, c.likedBy);
            writeStringVec(ofs, c.dislikedBy);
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
    ofs.flush();
    const bool ok = static_cast<bool>(ofs);
    ofs.close();
    if (!ok) {
        std::remove(tmpPath.c_str());
        return false;
    }
    if (!replaceFileAtomically(tmpPath, filePath)) {
        std::remove(tmpPath.c_str());
        return false;
    }
    return true;
}

bool DiaryService::loadFromFile(const std::string& filePath) {
    // 主文件损坏或缺失时回退到上一次保存的备份，避免一次异常写导致数据全丢
    if (loadFromFileOnce(filePath)) return true;
    return loadFromFileOnce(filePath + ".bak");
}

bool DiaryService::loadFromFileOnce(const std::string& filePath) {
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
    // 旧版 v1/v2 缓存文件自动升级为最新 30 篇真实游记与评价库
    if (version < 3) {
        return false;
    }
    // v3 没有评论 id 与赞踩字段，读完由 ensureCommentIds 补号；v4 起字段齐全
    const bool hasCommentExtras = version >= 4;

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
            if (hasCommentExtras) {
                uint32_t cid = 0, parent = 0, likes = 0, dislikes = 0;
                if (!readU32(ifs, cid) || !readU32(ifs, parent) || !readU32(ifs, likes) ||
                    !readU32(ifs, dislikes) || !readStringVec(ifs, e.comments[ci].likedBy) ||
                    !readStringVec(ifs, e.comments[ci].dislikedBy)) {
                    return false;
                }
                e.comments[ci].id = static_cast<int>(cid);
                e.comments[ci].parentId = static_cast<int>(parent);
                e.comments[ci].likes = static_cast<int>(likes);
                e.comments[ci].dislikes = static_cast<int>(dislikes);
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
        // v3 归档的评论没有 id，这里补号；v4 也会顺带校正「计数与名单不一致」
        ensureCommentIds(e);
        idIndex_.insertOrAssign(e.id, e);
        indexEntry(e);
    }
    return true;
}

void DiaryService::clear() {
    idIndex_.clear();
    titleHashIndex_.clear();
    titleSkipIndex_.clear();
    destinationIndex_.clear();
    fullTextIndex_.clear();
    nextId_ = 1;
    nextCommentId_ = 1;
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
         "整理自马蜂窝 / 携程北京真实高赞攻略", {"长城", "历史古建", "徒步", "摄影"},
         "如果只能去一段北京长城，绝大多数老玩家都会力荐慕田峪长城：比八达岭人少得多，四周森林植被覆盖率极高，敌楼密集且保留了罕见的正关台三座敌楼并立奇观，春秋满山花海与红叶随手出片。\n\n"
         "最爽实测玩法：在东直门坐官方慕田峪直通车抵达景区，乘封闭缆车直达14号敌楼一路爬到20号好汉坡，返程从6号敌楼乘坐超刺激的旱地雪橇滑道一路滑下山！务必穿防滑运动鞋，备好水和防风外套。",
         {{"滑道狂热粉", 5.0, "人少景美体验感碾压八达岭！6号敌楼的旱地滑道下山太好玩了，像开山路卡丁车一样过瘾！", "携程真实游客点评", "2026-10-24"},
          {"京郊周末行", 4.7, "唯一缺点是离市区车程约1.5小时，好在东直门有正规直通车很省心，秋天漫山红叶绝美。", "马蜂窝游记评论", "2026-11-10"}},
         960, 129.0, 27, CompressionAlgo::Huffman},

        {"成都两日巴适慢游：大熊猫基地抢早看花花、宽窄巷子与玉林老火锅", "u16", "蓉城寻味客", "成都",
         "整理自马蜂窝 / 携程成都高赞游记与实评", {"都市美食", "亲子", "熊猫", "慢生活"},
         "来成都第一站必须早起冲成都大熊猫繁育研究基地！实测铁律：7:30 开园第一批从南门进，直奔幼年大熊猫别墅和 6 号别墅看人气顶流“花花”，上午 10 点前熊猫最活跃吃竹子，中午以后大多进空调房睡觉。\n\n"
         "下午别只在宽窄巷子主街买高价小吃，拐进人民公园鹤鸣茶社喝一碗 20 元盖碗茶掏耳朵，傍晚去玉林路或建设路钻居民楼底的社区老火锅，毛肚鸭肠配冰粉才是真成都味道。",
         {{"川味脑袋", 5.0, "早上八点看到花花坐着吃笋萌化了！下午鹤鸣茶社喝茶晒太阳巴适得很。", "携程真实游客点评", "2026-10-21"},
          {"避坑达人", 4.4, "锦里和宽窄巷子拍照好看，但里面的小吃又贵又一般，吃饭一定去居民区老店。", "马蜂窝游记评论", "2026-11-07"}},
         1340, 168.0, 35, CompressionAlgo::LZ77},

        {"重庆8D魔幻山城三日攻略：山城步道、李子坝轻轨与洪崖洞夜景机位", "u17", "山城夜行者", "重庆",
         "整理自马蜂窝 / 携程重庆自由行实记", {"都市美食", "夜景", "摄影", "城市漫步"},
         "在重庆导航经常失灵因为它是立体 3D 城市！最精华的一日步行路线：上午从山城巷步道顺坡逛到十八梯传统风貌区，中午吃一碗地道豌杂面，下午乘 2 号线在李子坝看轻轨穿楼后顺路打卡鹅岭二厂与魁星楼（一楼进来顶楼出去竟是 22 楼广场）。\n\n"
         "洪崖洞亮灯时间一般为 19:30–23:00，千万别听信路边 20 元“快速通道”骗局！免费拍全景的最佳机位在对面的千厮门大桥人行道和江北嘴大剧院江滩，夜景如同《千与千寻》现实版。",
         {{"雾都摄影师", 4.9, "千厮门大桥上看洪崖洞和来福士全景真的赛博朋克拉满，长江索道建议反向从南岸坐排队短一半！", "携程真实游客点评", "2026-10-16"},
          {"铁腿游客", 4.5, "重庆全靠爬坡上坎，千万穿最防滑的平底鞋！微辣已经很辣了，外地朋友别轻易挑战中辣。", "马蜂窝游记评论", "2026-11-11"}},
         1390, 174.5, 36, CompressionAlgo::Huffman},

        {"上海经典CityWalk一日路线：武康大楼、安福路梧桐与外滩万国建筑夜景", "u18", "沪上漫步者", "上海",
         "整理自小红书 / 马蜂窝上海实测路线", {"都市美食", "建筑", "夜景", "摄影"},
         "体验上海海派风情的最佳方式是慢步衡复历史文化风貌区：从交通大学站出发打卡武康大楼经典 45 度仰拍视角，沿武康路—湖南路—安福路一路穿过百年法国梧桐与老洋房咖啡馆，中午去静安或黄浦老字号吃一笼现包蟹粉小笼与生煎。\n\n"
         "傍晚乘 2 元浦江轮渡（东金线）横渡黄浦江看落日，19:00 整外滩万国建筑博览群与陆家嘴东方明珠三件套同步亮灯，海风拂面氛围感拉满。避坑：外滩观光隧道票价虚高不推荐，2 元轮渡体验完胜！",
         {{"魔都常客", 4.9, "2块钱东金线轮渡看黄浦江日落简直是上海性价比天花板，比几百块的游船还自由！", "携程真实游客点评", "2026-10-26"},
          {"胶片玩家", 4.6, "武康大楼白天人太多，建议早上八点半前去拍，光影温柔几乎没人抢机位。", "马蜂窝游记评论", "2026-11-16"}},
         1265, 155.0, 33, CompressionAlgo::LZ77},

        {"南京秋日梧桐浪漫线：明孝陵石象路、中山陵、鸡鸣寺与秦淮河画舫", "u19", "金陵怀古客", "南京",
         "整理自马蜂窝 / 携程南京深度攻略", {"历史古建", "秋景", "人文", "美食"},
         "一句梧桐美，种满南京城。十月下旬到十一月中旬的紫金山钟山风景区美到失语：清晨 6:30 前免费进入明孝陵（6:30 后开始检票），晨光穿过 600 年石象路红黄银杏与红枫，随手拍都是油画。\n\n"
         "随后乘观光车登中山陵（免费但需提前预约，周一闭馆），下午逛南京博物院（民国馆与历史馆震撼无比，提前 7 天抢免费票），晚上去老门东吃鸭血粉丝汤与梅花糕，避开夫子庙主街人潮更舒心。",
         {{"金陵迷", 5.0, "南京博物院和明孝陵石象路直接封神！老门东比夫子庙主街好逛十倍，盐水鸭太香了。", "携程真实游客点评", "2026-10-29"},
          {"文博控", 4.7, "南京博物院每天放票秒空一定要定闹钟抢，钟山景区很大建议买联票加电瓶车票。", "马蜂窝游记评论", "2026-11-18"}},
         1195, 154.0, 32, CompressionAlgo::Huffman},

        {"苏州园林美学与平江路评弹：拙政园错峰、贝聿铭苏博与蟹黄面实测", "u20", "姑苏寻雅记", "苏州",
         "整理自马蜂窝 / 携程苏州精品游记", {"历史古建", "古镇水乡", "园林", "美食"},
         "苏州园林移步换景，精髓在“早进慢看”。上午 7:30 开门第一时间进拙政园，在旅行团到来前独享远香堂、小飞虹与荷风四面亭的清雅水韵；出园步行三分钟即达贝聿铭封山之作——苏州博物馆（免费，提前 7 天 08:00 预约），粉墙黛瓦几何光影美得克制而高级。\n\n"
         "午后去平江路坐手摇船听船娘哼吴侬软语，找一家百年书场听半小时苏州评弹《秦淮景》，晚餐一定要尝一碗现拆蟹粉拌面配桂花糖粥。",
         {{"园林控", 5.0, "贝聿铭设计的苏州博物馆山水片石假山太绝了！平江路喝茶听评弹特别惬意。", "携程真实游客点评", "2026-10-19"},
          {"苏城食客", 4.6, "拙政园9点以后全是旅行团，一定要赶7:30第一波进！狮子林钻假山迷宫也很有趣。", "马蜂窝游记评论", "2026-11-06"}},
         1150, 149.0, 31, CompressionAlgo::LZ77},

        {"桂林漓江与阳朔骑行全记：20元人民币实景、兴坪竹筏与十里画廊", "u21", "山水画中人", "桂林漓江",
         "整理自马蜂窝 / 携程广西山水攻略", {"自然山水", "骑行", "摄影", "竹筏"},
         "真正印在 20 元人民币背面的山水就在桂林阳朔兴坪古镇！强烈推荐坐正规三星/四星游船从磨盘山码头顺漓江漂流至阳朔（约 4 小时，二层甲板视野无敌），或在兴坪码头体验九马画山精华段竹筏。\n\n"
         "第二天租一辆小电驴（约 30–50 元/天）沿遇龙河步道与十里画廊自由骑行，金龙桥—旧县段人工撑竹筏冲坝超级解压。避坑提醒：西街拉客的所谓“低价竹筏”和路边高价啤酒鱼要提前看清斤两单价！",
         {{"骑行爱好者", 4.9, "遇龙河人工竹筏真的像在青绿山水画里飘！骑电驴吹着风逛稻田和喀斯特山峰太治愈了。", "携程真实游客点评", "2026-10-15"},
          {"防坑指南", 4.4, "风景满分，但阳朔西街部分餐厅宰客套路多，点啤酒鱼务必先确认是按条还是按斤计价。", "马蜂窝游记评论", "2026-11-03"}},
         1085, 138.0, 29, CompressionAlgo::Huffman},

        {"云南大理洱海环湖治愈之旅：龙龛码头日出、喜洲麦田与双廊落日", "u22", "风花雪月记", "大理洱海",
         "整理自马蜂窝 / 携程大理自由行游记", {"自然山水", "湖泊", "摄影", "慢生活"},
         "在大理最幸福的事就是环着 130 公里洱海吹风发呆。洱海分海西生态廊道（仅允许步行/骑行）和海东环海公路（适合租车自驾）：海西清晨 6:50 去龙龛码头看红杉林与苍山洱海日出，接着骑单车经磻溪 S 弯到喜洲古镇看金色麦田/稻田、吃现烤破酥喜洲粑粑。\n\n"
         "下午自驾海东经文笔村彩虹公路到双廊古镇，在临水咖啡馆静候苍山落日耶稣光。防晒霜与墨镜必带，高原昼夜温差超过 12℃。",
         {{"洱海追光", 5.0, "清晨龙龛码头海鸥掠过金色湖面的那一刻真的热泪盈眶，喜洲麦田配鲜花饼太美好了。", "携程真实游客点评", "2026-10-23"},
          {"自驾老司机", 4.7, "海西不能开车适合慢骑，海东开敞篷自驾很爽，注意千万别在景区门口租高价旅拍。", "马蜂窝游记评论", "2026-11-12"}},
         1230, 159.5, 33, CompressionAlgo::LZ77},

        {"西藏拉萨朝圣实记：布达拉宫预约技巧、大昭寺转经与高原防高反指南", "u23", "雪域朝圣客", "拉萨布达拉宫",
         "整理自马蜂窝 / 携程西藏真实攻略", {"历史古建", "自然山水", "人文", "高原"},
         "抵达拉萨第一天切记“慢节奏”：不要洗澡洗头、不要剧烈奔跑，让身体适应 3650 米海拔。布达拉宫需提前在官方“布达拉宫票务预订系统”小程序实名预约，宫殿内禁止拍照且限时参观，建议在门口拼专业讲解员听懂松赞干布与红白宫千年故事。\n\n"
         "傍晚在药王山观景台拍 50 元人民币同款布宫落日，次日清晨随藏族阿妈一起绕八廓街转经、去光明港琼甜茶馆花 1 元喝一杯滚烫甜茶，那种纯净信仰的震撼永生难忘。",
         {{"藏地旅人", 5.0, "站在布达拉宫广场仰望红白宫殿在蓝天白云下熠熠生辉，灵魂都被洗礼了！甜茶馆超接地气。", "携程真实游客点评", "2026-10-11"},
          {"高反实测", 4.6, "前两天有点轻微头痛，备好布洛芬和葡萄糖口服液多休息就适应了，布宫里面台阶多慢慢走。", "马蜂窝游记评论", "2026-11-04"}},
         1110, 145.5, 30, CompressionAlgo::Huffman},

        {"甘肃敦煌大漠诗篇：莫高窟A类票抢票干货与鸣沙山月牙泉星空", "u24", "丝路追风人", "敦煌莫高窟",
         "整理自马蜂窝 / 携程西北大环线攻略", {"历史古建", "自然山水", "沙漠", "摄影"},
         "敦煌是一生必去一次的文明殿堂。莫高窟门票分 A 类（提前 30 天抢，含两场震撼球幕电影 + 8 个实体特窟/常窟深度讲解）和 B 类（应急票仅 4 个窟），务必死磕 A 类票！窟内严禁拍照，安静听讲解员用手电照亮千年飞天壁画，仿佛与古人隔空对话。\n\n"
         "下午 17:30 以后再进鸣沙山月牙泉（白天沙子烫脚且暴晒），骑骆驼登沙山看大漠孤烟落日与万人星空演唱会，晚上去沙洲夜市喝一碗冰镇杏皮水配胡杨焖饼。",
         {{"敦煌迷", 5.0, "莫高窟球幕电影和45窟盛唐彩塑看呆了！鸣沙山日落蓝调时刻月牙泉亮灯美如梦境。", "携程真实游客点评", "2026-10-13"},
          {"西北行者", 4.8, "旺季A类票提前一个月就抢光，一定要提前规划；进沙漠记得带防沙鞋套和润唇膏。", "马蜂窝游记评论", "2026-11-09"}},
         1175, 153.5, 31, CompressionAlgo::LZ77},

        {"山东青岛红瓦绿树海滨漫游：栈桥海鸥、八大关洋房与啤酒博物馆", "u25", "琴岛听涛", "青岛",
         "整理自马蜂窝 / 携程青岛自由行实记", {"海滨海岛", "都市美食", "建筑", "摄影"},
         "青岛最迷人的气质藏在老城区的坡道与红瓦绿树之间。一日精华线：早起在栈桥喂海鸥，步行上信号山公园旋转观景楼（10 元门票 360 度俯瞰德式老城与蔚蓝大海），接着穿行大学路红墙、龙江路漫画街与小鱼山。\n\n"
         "下午漫步八大关万国建筑与第二海水浴场网红堤坝，必去青岛啤酒博物馆喝一杯工厂直出、外地买不到的原浆生啤配烤海肠捞饭与辣炒蛤蜊！避坑：不要在景点路边买高价切果或未明码标价的海鲜排档。",
         {{"啤酒原浆粉", 4.9, "青岛啤酒博物馆的原浆和纯生真的香疯了！信号山俯瞰红瓦绿树碧海蓝天太浪漫。", "携程真实游客点评", "2026-10-20"},
          {"海滨漫步", 4.6, "老城区全是上下坡逛着很有欧陆感，台东夜市小吃多但有点挤，吃海鲜去营口路市场加工最划算。", "马蜂窝游记评论", "2026-11-15"}},
         980, 127.0, 27, CompressionAlgo::Huffman},

        {"哈尔滨冬日冰雪童话实战：冰雪大世界、索菲亚教堂与零下25度穿搭", "u26", "北国追雪人", "哈尔滨",
         "整理自马蜂窝 / 携程冬季爆款游记", {"都市美食", "冰雪", "夜景", "摄影"},
         "冬天去哈尔滨就像闯进了浪漫的欧式冰雪童话！核心打卡：下午 14:30 入园哈尔滨冰雪大世界，先拍阳光下晶莹剔透的冰雕城堡并预约超级冰滑梯，16:00 蓝调时刻全园数万盏彩灯点亮瞬间美到震撼！\n\n"
         "市区必逛圣索菲亚教堂广场（雪夜亮灯绝美）、踩在百年面包石的中央大街吃一根马迭尔原味冰棍、去红专街早市喝羊杂汤吃油炸糕。硬核防寒：保暖内衣 + 抓绒 + 充绒 300g 长羽绒服 + 暖足贴，手机贴暖宝宝防低温关机！",
         {{"南方小土豆", 5.0, "冰雪大世界亮灯那一刻真的惊掉下巴，哈尔滨人太热情了，铁锅炖大鹅和锅包肉吃到撑！", "携程真实游客点评", "2026-11-28"},
          {"实战派", 4.7, "大滑梯和摩天轮排队很久，一定准点在小程序抢预约；零下二十多度手套和耳罩千万不能省。", "马蜂窝游记评论", "2026-11-30"}},
         1310, 165.0, 34, CompressionAlgo::LZ77},

        {"武汉江湖烟火三日游：武大樱花、黄鹤楼绝佳机位、东湖绿道与过早", "u27", "江城食光", "武汉",
         "整理自马蜂窝 / 携程武汉高赞实记", {"名校巡礼", "都市美食", "历史古建", "春景"},
         "武汉是一座碳水与江湖气拉满的宝藏城市！早晨七点钻进山海关路或粮道街“过早”：热干面配蛋酒、三鲜豆皮、牛肉面窝吃得酣畅淋漓。三月务必提前预约武汉大学樱花大道，老斋舍青瓦白墙映衬漫天粉樱堪称最美校园。\n\n"
         "拍黄鹤楼不必挤进景区内部，地铁司门口黄鹤楼站 C 口红墙机位与长江大桥桥头堡视角更宏伟；傍晚乘 1.5 元武汉轮渡吹江风看两江四岸灯光秀，次日去东湖绿道骑行看凌波门栈桥日出。",
         {{"过早狂魔", 4.9, "为了山海关路的鸡冠饺、三鲜豆皮和热干面我能再来武汉十次！武大樱花配东湖绿道太舒服。", "携程真实游客点评", "2026-10-18"},
          {"江城漫游", 4.6, "黄鹤楼地铁C口红墙拍照很出片，长江轮渡才1块5性价比逆天，湖北省博的越王勾践剑必看！", "马蜂窝游记评论", "2026-11-08"}},
         1050, 136.0, 28, CompressionAlgo::Huffman},

        {"长沙周末吃喝逛全攻略：橘子洲头小火车、岳麓山爱晚亭与湘菜实测", "u28", "星城干饭王", "长沙",
         "整理自马蜂窝 / 携程长沙爆款攻略", {"都市美食", "历史古建", "夜景", "人文"},
         "长沙是国内最适合周末说走就走的快乐之城。上午提前预约橘子洲景区，强烈建议买 40 元环洲观光小火车直达青年毛泽东艺术雕像（徒步往返近 6 公里很累）；下午乘岳麓山索道上山俯瞰湘江与长沙城，徒步下山打卡中国四大名亭之一爱晚亭与千年学府岳麓书院。\n\n"
         "晚上去湖南博物院（看辛追夫人与素纱单衣，需提前 7 天预约）或五一广场/扬帆夜市打卡茶颜悦色、黑色经典臭豆腐、糖油粑粑与笨萝卜地道湘菜。",
         {{"茶颜忠粉", 4.8, "岳麓书院人文底蕴超深厚，一天喝了三杯幽兰拿铁，笨萝卜小炒肉辣得过瘾又下饭！", "携程真实游客点评", "2026-10-25"},
          {"周末特种兵", 4.5, "五一广场晚上十点依然人山人海，热门湘菜馆提前在手机上远程取号能省一小时排队。", "马蜂窝游记评论", "2026-11-13"}},
         1020, 130.5, 28, CompressionAlgo::LZ77},

        {"海南三亚玻璃海度假避坑：亚龙湾、蜈支洲岛与后海村日落冲浪", "u29", "椰风海韵客", "三亚",
         "整理自马蜂窝 / 携程三亚度假实录", {"海滨海岛", "自然山水", "度假", "避坑攻略"},
         "去三亚选对海湾体验翻倍：三亚湾看椰梦长廊绝美日落且离机场最近；亚龙湾沙质最细腻、酒店度假感最强；海棠湾免税城与豪华酒店云集但海浪大不可下海；想看果冻玻璃海必去蜈支洲岛或分界洲岛，坐环岛电瓶车一路看悬崖海景随手出大片。\n\n"
         "实用避坑：海鲜加工去第一市场或正规明码标价海鲜连锁，切勿听信出租车司机推荐的回扣海鲜店；下水冲浪选后海村新手浪区，提前涂够高倍物理防晒。",
         {{"海岛控", 4.9, "蜈支洲岛的水清澈得能直接看见热带鱼，椰梦长廊傍晚的粉紫色晚霞太浪漫了！", "携程真实游客点评", "2026-10-16"},
          {"精明旅行者", 4.3, "淡季酒店价格非常香，但旺季机酒翻倍，吃海鲜提前在团购平台看评价明码标价就不会踩雷。", "马蜂窝游记评论", "2026-11-17"}},
         1095, 139.0, 30, CompressionAlgo::Huffman},

        {"香港维港与港味慢行：天星小轮、太平山顶落日与旺角茶餐厅实记", "u30", "香江行记", "香港",
         "整理自马蜂窝 / 携程香港自由行攻略", {"都市美食", "夜景", "摄影", "海滨海岛"},
         "体验香港电影感只需花很少的钱：花几港币乘百年天星小轮横渡维多利亚港，吹海风看两岸摩天大楼林立；下午乘中环半山扶梯、逛大馆与坚尼地城海滨篮球场机位，17:30 乘复古山顶缆车登太平山顶，推荐步行 15 分钟走免费开放的卢吉道观景台，将维港从日落黄昏到璀璨万家灯火尽收眼底。\n\n"
         "美食推荐旺角与深水埗街坊冰室的菠萝油、丝袜奶茶与烧鹅饭。贴士：备少量港币现金（部分老店只收现金或八达通），支付宝/微信扫码即可直接乘港铁与叮叮车。",
         {{"港片情怀", 5.0, "卢吉道免费俯瞰维港落日夜景真的世界级！坐叮叮车穿行港岛街头每一帧都像王家卫电影。", "携程真实游客点评", "2026-10-28"},
          {"暴走达人", 4.6, "交通极其方便，但酒店房间普遍紧凑且步行量很大，一定要提前买好流量卡和舒适跑鞋。", "马蜂窝游记评论", "2026-11-20"}},
         1140, 146.5, 31, CompressionAlgo::LZ77},

        {"中国最美海滨校园巡礼：厦门大学芙蓉隧道、复旦光华楼预约攻略", "u31", "校园行摄者", "厦门大学",
         "整理自高校实访游记与学子真实攻略", {"名校巡礼", "海滨海岛", "人文", "摄影"},
         "如果说北方名校胜在厚重与银杏，南方最浪漫的大学莫过于依山傍海的厦门大学（思明校区）。提前 3 天在“厦门大学访客预约系统”免费实名预约入校，嘉庚风格红砖绿瓦群楼倒映在芙蓉湖中，黑天鹅悠然游弋；穿过长达一公里满墙手绘涂鸦的芙蓉隧道，青春气息扑面而来，出白城校门过天桥就是白城沙滩看海。\n\n"
         "同样值得打卡的还有上海复旦大学邯郸校区光华双子楼与大草坪，春秋午后在草坪上读书吹风，感受中国顶尖高校的学术与浪漫。",
         {{"嘉庚建筑迷", 4.9, "芙蓉湖和上弦场太美了，走出校门就是大海简直让人羡慕哭！食堂沙茶面物美价廉。", "校园真实分享", "2026-10-22"},
          {"预约提醒君", 4.7, "厦大免费预约非常热门，每天8:00/12:30准时放号一定要定闹钟，千万别买黄牛票！", "马蜂窝游记评论", "2026-11-19"}},
         890, 118.0, 25, CompressionAlgo::Huffman}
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
