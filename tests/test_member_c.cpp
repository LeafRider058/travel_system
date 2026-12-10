#include <cassert>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "core/compression.h"
#include "core/text_search.h"
#include "ds/hash_table.h"
#include "ds/min_heap.h"
#include "ds/skip_list.h"
#include "services/diary_service.h"

using namespace travel;

static void testHashTableAndSkipList() {
    ds::HashTable<std::string, int> ht(8);
    ds::SkipList<std::string, int> sl;

    for (int i = 0; i < 500; ++i) {
        std::string key = "diary_title_" + std::to_string(i);
        ht.insertOrAssign(key, i * 10);
        sl.insertOrAssign(key, i * 10);
    }
    assert(ht.size() == 500);
    assert(sl.size() == 500);

    for (int i = 0; i < 500; ++i) {
        std::string key = "diary_title_" + std::to_string(i);
        int* v1 = ht.find(key);
        int* v2 = sl.find(key);
        assert(v1 != nullptr && *v1 == i * 10);
        assert(v2 != nullptr && *v2 == i * 10);
    }

    assert(ht.erase("diary_title_42"));
    assert(sl.erase("diary_title_42"));
    assert(ht.find("diary_title_42") == nullptr);
    assert(sl.find("diary_title_42") == nullptr);
    assert(ht.size() == 499 && sl.size() == 499);
    std::cout << "[PASS] HashTable & SkipList unit tests\n";
}

static void testMinHeapTopKAndQuickSort() {
    std::vector<int> nums = {12, 99, 5, 47, 88, 3, 102, 76, 54, 99, 1, 63, 21};
    auto greater = [](int a, int b) { return a > b; };

    auto top5 = ds::selectTopK(nums, 5, greater);
    auto sorted = nums;
    ds::quickSort(sorted, greater);

    assert(top5.size() == 5);
    for (size_t i = 0; i < 5; ++i) {
        assert(top5[i] == sorted[i]);
    }
    assert(top5[0] == 102 && top5[1] == 99 && top5[2] == 99 && top5[3] == 88 && top5[4] == 76);
    std::cout << "[PASS] MinHeap Top-K & QuickSort unit tests\n";
}

static void testTextSearchAlgorithms() {
    std::string text = "北京邮电大学西土城校区的银杏大道非常美，适合摄影打卡，也推荐西湖美食与银杏摄影。";
    auto kmpPos = core::kmpSearch(text, "银杏");
    auto bmPos = core::boyerMooreSearch(text, "银杏");
    assert(kmpPos.size() == 2);
    assert(kmpPos == bmPos);
    assert(core::kmpContains(text, "北邮") == false);
    assert(core::boyerMooreContains(text, "西湖美食") == true);

    core::AhoCorasick ac;
    ac.addPattern("银杏");
    ac.addPattern("摄影");
    ac.addPattern("西湖");
    ac.build();
    assert(ac.matchesAll(text));
    assert(ac.searchMatchedPatternIds(text).size() == 3);

    core::InvertedIndex idx;
    idx.addDocument(1, "北京邮电大学银杏大道摄影");
    idx.addDocument(2, "杭州西湖断桥残雪骑行");
    idx.addDocument(3, "故宫初雪红墙摄影攻略");
    auto cands = idx.searchCandidates("摄影");
    assert(cands.size() == 2 && cands[0] == 1 && cands[1] == 3);
    idx.removeDocument(1);
    auto cands2 = idx.searchCandidates("摄影");
    assert(cands2.size() == 1 && cands2[0] == 3);
    std::cout << "[PASS] KMP, Boyer-Moore, Aho-Corasick & InvertedIndex unit tests\n";
}

static void testLosslessCompression() {
    std::vector<std::string> samples = {
        "",
        "A",
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
        "Hello Travel System! 1234567890",
        "北京邮电大学个性化旅游系统：支持景点推荐、最短时间路线规划、场所查询与旅游日记无损压缩存储。北京邮电大学个性化旅游系统重复文本测试重复文本测试！"
    };
    for (const auto& s : samples) {
        auto hComp = core::huffmanCompress(s);
        auto hDecomp = core::huffmanDecompress(hComp);
        assert(hDecomp == s);

        auto lComp = core::lz77Compress(s);
        auto lDecomp = core::lz77Decompress(lComp);
        assert(lDecomp == s);
    }
    std::cout << "[PASS] Huffman & LZ77 lossless compression round-trip tests\n";
}

static void testDiaryServiceEndToEnd() {
    services::DiaryService svc;
    svc.seedSampleData();
    assert(svc.count() >= 10);

    // 精确查找（HashTable 与 SkipList 结果一致）
    const auto* dHash = svc.findByExactTitle("故宫红墙下的冬日初雪", ExactIndexAlgo::HashTable);
    const auto* dSkip = svc.findByExactTitle("故宫红墙下的冬日初雪", ExactIndexAlgo::SkipList);
    assert(dHash != nullptr && dSkip != nullptr && dHash->id == dSkip->id);
    assert(!dHash->comments.empty());

    // 测试发表真实游客评价与持久化
    DiaryComment newComment{"测试游客", 4.8, "提前7天抢票成功，珍宝馆非常值得看！", "本站用户", "2026-12-03"};
    const size_t oldCommentCount = dHash->comments.size();
    assert(svc.addComment(dHash->id, newComment));
    assert(svc.getById(dHash->id)->comments.size() == oldCommentCount + 1);

    // Top-K 推荐
    auto top3 = svc.recommendTopK(3, DiarySortMode::Hotness);
    assert(top3.size() == 3);
    assert(top3[0].views >= top3[1].views && top3[1].views >= top3[2].views);

    // 目的地查询
    auto bupt = svc.searchByDestination("北京邮电大学", DiarySortMode::Hotness);
    assert(bupt.size() == 1);

    // 全文检索四种算法一致性检查
    auto rInv = svc.fullTextSearch("银杏 摄影", FullTextAlgo::InvertedIndex);
    auto rKmp = svc.fullTextSearch("银杏 摄影", FullTextAlgo::KMP);
    auto rBm = svc.fullTextSearch("银杏 摄影", FullTextAlgo::BoyerMoore);
    auto rAc = svc.fullTextSearch("银杏 摄影", FullTextAlgo::ACAutomaton);
    assert(rInv.size() == 1 && rInv.size() == rKmp.size() && rKmp.size() == rBm.size() && rBm.size() == rAc.size());

    // 压缩持久化保存与重新加载校验
    const std::string tmpPath = "test_diaries_tmp.tdat";
    assert(svc.saveToFile(tmpPath, CompressionAlgo::Huffman));
    services::DiaryService loaded;
    assert(loaded.loadFromFile(tmpPath));
    assert(loaded.count() == svc.count());
    const auto* loadedEntry = loaded.findByExactTitle("故宫红墙下的冬日初雪", ExactIndexAlgo::HashTable);
    assert(loadedEntry != nullptr && loadedEntry->content == dHash->content);

    // 原子写 + 备份回退：再存一次应产生 .bak（旧文件被轮转为备份）
    const std::string bakPath = tmpPath + ".bak";
    std::remove(bakPath.c_str());
    assert(svc.saveToFile(tmpPath, CompressionAlgo::Huffman));
    assert(std::ifstream(bakPath, std::ios::binary).good());

    // 模拟写到一半损坏：主文件只剩 3 字节，读取应自动回退到 .bak
    {
        std::FILE* fp = std::fopen(tmpPath.c_str(), "wb");
        assert(fp != nullptr);
        std::fwrite("TDA", 1, 3, fp);
        std::fclose(fp);
    }
    services::DiaryService recovered;
    assert(recovered.loadFromFile(tmpPath));
    assert(recovered.count() == svc.count());

    std::remove(tmpPath.c_str());
    std::remove(bakPath.c_str());

    std::cout << "[PASS] DiaryService end-to-end & persistence tests\n";
}

// 评论点赞 / 点踩 / 回复
//
// 这份测试刻意不用 assert：本项目默认 Release + -DNDEBUG，assert 会被整个裁掉，
// 于是「测试全过」其实什么都没验（本文件其余用例就有这个问题）。
// 用自带的 check() 累计失败数，Release 下照样有效。
namespace {
int g_commentFailures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_commentFailures;
        std::cout << "[FAIL] " << what << "\n";
    }
}
}  // namespace

static void testCommentReactionsAndReplies() {
    services::DiaryService svc;
    svc.seedSampleData();

    const auto* entry = svc.findByExactTitle("故宫红墙下的冬日初雪", ExactIndexAlgo::HashTable);
    check(entry != nullptr, "种子日记应能按标题找到");
    if (entry == nullptr) return;
    const int diaryId = entry->id;
    check(!entry->comments.empty(), "种子日记应带有预置点评");
    if (entry->comments.empty()) return;

    const int rootId = entry->comments.front().id;
    check(rootId > 0, "种子点评应被自动分配 id（否则赞踩无从定位）");
    const double avgBefore = entry->averageRating();
    const int ratingCountBefore = entry->ratingCount;
    // entry 是指向服务内部索引的活指针，加完回复它的 size 就变了，
    // 必须先存快照再比较
    const size_t commentCountBefore = entry->comments.size();

    // ---- 1. 点赞：第一次记 1 票，再点同向即取消 ----
    check(svc.commentReaction(diaryId, rootId, "林浅浅") == 0, "初始应未投票");
    check(svc.reactToComment(diaryId, rootId, "林浅浅", 1), "点赞应成功");
    check(svc.commentReaction(diaryId, rootId, "林浅浅") == 1, "投票后应读回「赞」");
    check(svc.getById(diaryId)->comments.front().likes == 1, "点赞数应为 1");
    check(svc.reactToComment(diaryId, rootId, "林浅浅", 1), "再点同向应成功");
    check(svc.commentReaction(diaryId, rootId, "林浅浅") == 0, "再点同向应取消");
    check(svc.getById(diaryId)->comments.front().likes == 0, "取消后点赞数应回到 0");

    // ---- 2. 赞踩互斥：点了踩，赞要自动消失 ----
    check(svc.reactToComment(diaryId, rootId, "林浅浅", 1), "再次点赞应成功");
    check(svc.reactToComment(diaryId, rootId, "林浅浅", -1), "改点踩应成功");
    {
        const DiaryComment& c = svc.getById(diaryId)->comments.front();
        check(c.likes == 0 && c.dislikes == 1, "赞踩互斥：踩生效后赞必须清零");
        check(svc.commentReaction(diaryId, rootId, "林浅浅") == -1, "投票应读回「踩」");
    }

    // ---- 3. 多人各算一票，互不干扰 ----
    check(svc.reactToComment(diaryId, rootId, "江城旅人", 1), "第二个人点赞应成功");
    {
        const DiaryComment& c = svc.getById(diaryId)->comments.front();
        check(c.likes == 1 && c.dislikes == 1, "两人各投一票应分别计数");
    }

    // ---- 4. 非法输入 ----
    check(!svc.reactToComment(diaryId, rootId, "", 1), "未登录（空身份）不能投票");
    check(!svc.reactToComment(diaryId, 99999, "林浅浅", 1), "不存在的评论不能投票");
    check(!svc.reactToComment(99999, rootId, "林浅浅", 1), "不存在的日记不能投票");
    check(!svc.reactToComment(diaryId, rootId, "林浅浅", 5), "非法票型应被拒绝");

    // ---- 5. 回复：挂到父评论下，且不参与评分 ----
    DiaryComment reply;
    reply.author = "江城旅人";
    reply.rating = 0.0;
    reply.content = "追问：手划船在哪个码头买票？";
    reply.source = "本站用户回复";
    reply.date = "2026-12-10";
    reply.parentId = rootId;
    check(svc.addComment(diaryId, reply), "回复应能发表");
    {
        const DiaryEntry* now = svc.getById(diaryId);
        check(now->comments.size() == commentCountBefore + 1, "评论总数应 +1");
        check(std::fabs(now->averageRating() - avgBefore) < 1e-9,
              "回复不应改变均分（回复不是评分）");
        check(now->ratingCount == ratingCountBefore, "回复不应增加评分人数");
    }

    // ---- 6. 回复不存在的父评论必须被拒 ----
    DiaryComment orphan;
    orphan.author = "江城旅人";
    orphan.content = "孤儿回复";
    orphan.parentId = 99999;
    check(!svc.addComment(diaryId, orphan), "父评论不存在时回复应被拒绝");

    // ---- 7. 楼中楼组装 ----
    {
        const auto threads = buildCommentThreads(svc.getById(diaryId)->comments);
        bool foundRoot = false;
        for (const auto& t : threads) {
            if (t.root.id != rootId) continue;
            foundRoot = true;
            check(t.replies.size() == 1, "回复应挂在对应主评下（1 条）");
            check(t.replies.front().parentId == rootId, "回复的 parentId 应指向主评");
        }
        check(foundRoot, "应能找到这条主评的会话");
        size_t replyCount = 0;
        for (const auto& t : threads) replyCount += t.replies.size();
        check(replyCount == 1, "整篇日记只有 1 条回复，不应重复挂载");
    }

    // ---- 8. 持久化：赞踩与楼中楼都要能存下来 ----
    const std::string path = "test_comments_tmp.tdat";
    check(svc.saveToFile(path), "保存归档应成功");
    {
        services::DiaryService reloaded;
        check(reloaded.loadFromFile(path), "重新载入应成功");
        const DiaryEntry* again = reloaded.getById(diaryId);
        check(again != nullptr, "载入后日记仍在");
        if (again != nullptr) {
            bool foundReply = false;
            for (const auto& c : again->comments) {
                if (c.parentId == rootId) foundReply = true;
            }
            check(foundReply, "载入后回复的 parentId 应保留");
            bool foundRootId = false;
            for (const auto& c : again->comments) {
                if (c.id != rootId) continue;
                foundRootId = true;
                check(c.likes == 1 && c.dislikes == 1, "载入后赞踩计数应保留");
                check(c.likedBy.size() == 1 && c.dislikedBy.size() == 1,
                      "载入后投票名单应保留（一人一票靠它判定）");
            }
            check(foundRootId, "载入后评论 id 应保持不变");
        }
    }
    std::remove(path.c_str());

    // ---- 9. 旧归档（v3，无评论 id）仍可读入，并自动补号 ----
    // 用当前仓库里的 data/diaries.tdat 做真实旧文件回归；不存在就跳过。
    {
        services::DiaryService legacy;
        if (legacy.loadFromFile("data/diaries.tdat") && legacy.count() > 0) {
            bool anyComments = false;
            bool allHaveIds = true;
            for (const auto& e : legacy.getAllDiaries()) {
                for (const auto& c : e.comments) {
                    anyComments = true;
                    if (c.id == 0) allHaveIds = false;
                }
            }
            if (anyComments) {
                check(allHaveIds, "旧归档载入后所有评论都应补上 id");
                std::cout << "[INFO] 旧归档 data/diaries.tdat 载入 " << legacy.count()
                          << " 篇，评论已补号\n";
            }
        }
    }

    if (g_commentFailures == 0) {
        std::cout << "[PASS] 评论点赞/点踩/回复 + 楼中楼持久化\n";
    } else {
        std::cout << "[FAIL] 评论点赞/点踩/回复：共 " << g_commentFailures << " 项失败\n";
        std::exit(1);
    }
}

int main() {
    testHashTableAndSkipList();
    testMinHeapTopKAndQuickSort();
    testTextSearchAlgorithms();
    testLosslessCompression();
    testDiaryServiceEndToEnd();
    testCommentReactionsAndReplies();

    std::cout << "\n================ Member C Real Benchmark Results ================\n";
    auto rows = services::DiaryService::runPerformanceBenchmarks();
    for (const auto& r : rows) {
        std::cout << "[" << r.category << "] " << r.algorithm
                  << " | " << r.datasetDesc
                  << " | " << std::fixed << std::setprecision(4) << r.timeMs << " ms"
                  << " | " << r.extraMetric << "\n";
    }
    std::cout << "=================================================================\n";
    return 0;
}
