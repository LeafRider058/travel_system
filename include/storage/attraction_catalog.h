// include/storage/attraction_catalog.h
// 成员 B：景点目录批量导入与持久化
//
// 把 data/raw/attractions.csv（真实采集，459 条）读成统一的 PoiCandidate 列表，
// 供推荐引擎、查询引擎与 UI 直接使用。字段缺失时保持空值，绝不臆造数据。
//
// 设计要点：
//   * 只依赖 CsvTable（带引号解析），不依赖 Dataset 的简化切分；
//   * uid 由行号派生（0 起），保证同一次导入内稳定、可复现；
//   * 标签串统一成 ';' 分隔，并去除首尾空白与空标签；
//   * 评分缺失时按 popularity_score 线性映射到 3.0~5.0，并在 catalog 里标注来源，
//     避免「凭空 4.5 分」造成的误导（见 scoreFromPopularity 注释）；
//   * 持久化使用同一套转义规则，保证 load -> save -> load 结果一致。
//
// 复杂度：载入 O(N)；查询 O(1)（哈希表按 uid / qid 索引）。N = 行数。
// 边界：文件不存在返回 false；空表返回 true 且 size()==0；重复 qid 保留首条并计数上报。
#pragma once

#include <string>

#include "common/poi_types.h"
#include "ds/array_list.h"
#include "ds/hash_table.h"

namespace ts {

// 导入统计，写进 meta 便于复核
struct CatalogStats {
    int rowsRead = 0;       // CSV 数据行数
    int accepted = 0;       // 成功转换的条数
    int missingName = 0;    // 名称为空被丢弃
    int duplicateQid = 0;   // qid 重复被丢弃
    int withRating = 0;     // 有真实评分字段的条数（本数据集为 0）
    int withHours = 0;      // 有开放时间的条数
    int withTicket = 0;     // 有门票信息的条数
    double avgHeat = 0.0;   // 平均热度
};

class AttractionCatalog {
public:
    // 载入 CSV；失败时返回 false 且 catalog 保持为空
    bool load(const std::string& path, CatalogStats* stats = nullptr);
    // 追加 Dataset 中的代表性高校校园（30 所主校区去重，幂等不重复追加），
    // 使推荐与多关键字查询同时覆盖「景区 + 学校」两类目的地，返回新增条数。
    int appendCampusSites();
    // 载入后可在原数据上重建索引
    void rebuildIndex();

    int size() const { return items_.size(); }
    const ArrayList<PoiCandidate>& items() const { return items_; }
    const CatalogStats& stats() const { return stats_; }

    const PoiCandidate* byUid(int uid) const;
    const PoiCandidate* byQid(const std::string& qid) const;

    // 转给推荐 / 查询引擎
    ArrayList<PoiCandidate> candidates() const { return items_; }

    // 持久化：把当前目录写回 CSV（列与原始文件一致，保证可回灌）
    bool save(const std::string& path) const;

    // 把 popularity_score 映射到 3.0~5.0 的「参考评分」
    // 说明：真实评分字段在开放数据里普遍缺失，这里只做单调映射，
    //       并在 UI/文档中标注「评分来源：热度映射」，不冒充真实点评分。
    static double scoreFromPopularity(double popularity);

private:
    ArrayList<PoiCandidate> items_;
    travel::ds::HashTable<int, int> uidToIndex_;
    travel::ds::HashTable<std::string, int> qidToIndex_;
    CatalogStats stats_;
};

}  // namespace ts
