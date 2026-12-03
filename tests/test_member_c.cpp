#include <cassert>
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

int main() {
    testHashTableAndSkipList();
    testMinHeapTopKAndQuickSort();
    testTextSearchAlgorithms();
    testLosslessCompression();
    testDiaryServiceEndToEnd();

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
