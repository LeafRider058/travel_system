#pragma once

#include <string>
#include <vector>

#include "common/diary_types.h"
#include "core/compression.h"
#include "core/text_search.h"
#include "ds/hash_table.h"
#include "ds/skip_list.h"

namespace travel::services {

class DiaryService {
public:
    DiaryService();

    // 基础 CRUD 与多用户互动
    int addDiary(DiaryEntry entry);
    bool removeDiary(int diaryId);
    bool recordView(int diaryId);
    bool rateDiary(int diaryId, double score);  // score in [1.0, 5.0]
    bool addComment(int diaryId, DiaryComment comment);
    // 给某条评论点赞/点踩。kind: +1 赞、-1 踩。
    // 同一用户对同一评论只能有一票：再点同向＝取消，点反向＝自动撤掉另一票。
    // voter 为空（未登录）直接返回 false，由调用方提示先登录。
    bool reactToComment(int diaryId, int commentId, const std::string& voter, int kind);
    // 某条评论上「我」的票：+1 / -1 / 0，界面据此画选中态
    int commentReaction(int diaryId, int commentId, const std::string& voter) const;
    const DiaryEntry* getById(int diaryId) const;
    std::vector<DiaryEntry> getAllDiaries() const;
    size_t count() const noexcept { return idIndex_.size(); }

    // 1. 旅游日记 Top-K 推荐（使用自研 MinHeap 局部排序，不经完全排序）
    std::vector<DiaryEntry> recommendTopK(size_t k,
                                          DiarySortMode mode,
                                          const std::vector<std::string>& userInterests = {}) const;

    // 2. 按旅游目的地查询并按热度/评分排序（底层使用自研 HashTable 目的地倒排桶，非 O(n)）
    std::vector<DiaryEntry> searchByDestination(const std::string& destination,
                                                DiarySortMode mode = DiarySortMode::Hotness) const;

    // 3. 按日记名称精确查询（支持在 HashTable O(1) 与 SkipList O(log n) 之间切换对比）
    const DiaryEntry* findByExactTitle(const std::string& title,
                                       ExactIndexAlgo algo = ExactIndexAlgo::HashTable) const;

    // 4. 全文检索（支持 倒排索引 / KMP / Boyer-Moore / AC自动机 多关键词检索）
    std::vector<DiaryEntry> fullTextSearch(const std::string& query,
                                           FullTextAlgo algo = FullTextAlgo::InvertedIndex,
                                           DiarySortMode sortMode = DiarySortMode::Hotness,
                                           double* elapsedMsOut = nullptr) const;

    // 5. 无损压缩持久化存储（二进制归档文件，正文使用 Huffman 或 LZ77 压缩）
    //    写入采用「临时文件 + 原子替换 + 保留 .bak」，读取时主文件损坏会自动回退到 .bak
    bool saveToFile(const std::string& filePath, CompressionAlgo defaultAlgo = CompressionAlgo::Huffman) const;
    bool loadFromFile(const std::string& filePath);

    // 6. 预置丰富中英文示范数据（涵盖多用户、高校校园与热门景区）
    void seedSampleData();

    // 6.5 清空内存中的全部日记与索引（服务器模式下拉取远端数据前调用）
    void clear();

    // 7. 成员 C 多算法性能基准对比套件（返回真实耗时与压缩率数据）
    static std::vector<BenchmarkRow> runPerformanceBenchmarks();

    static double computeCompositeScore(const DiaryEntry& entry,
                                        DiarySortMode mode,
                                        const std::vector<std::string>& userInterests);

private:
    // 实际解析逻辑（loadFromFile 负责在失败时回退到 .bak）
    bool loadFromFileOnce(const std::string& filePath);

    int nextId_ = 1;
    int nextCommentId_ = 1;  // 评论 id 发号器（只需在单篇日记内唯一，全局递增更省事）
    // 给没有 id 的评论（旧归档、种子数据、服务端未带 id）补号
    void ensureCommentIds(DiaryEntry& entry);
    ds::HashTable<int, DiaryEntry> idIndex_;
    ds::HashTable<std::string, int> titleHashIndex_;
    ds::SkipList<std::string, int> titleSkipIndex_;
    ds::HashTable<std::string, std::vector<int>> destinationIndex_;
    core::InvertedIndex fullTextIndex_;

    void indexEntry(const DiaryEntry& entry);
    void unindexEntry(const DiaryEntry& entry);
    static std::vector<std::string> splitKeywords(const std::string& query);
};

}  // namespace travel::services
