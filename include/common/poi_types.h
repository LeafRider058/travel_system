// include/common/poi_types.h
// 成员 B 公共 POI 抽象：把「路网内置 POI」与「CSV 真实景点」统一成同一种候选对象，
// 使推荐引擎、检索索引、周边查询可以复用同一套算法，而不关心数据来源。
#pragma once

#include <string>

#include "common/types.h"

namespace ts {

// 推荐/检索/周边查询统一使用的候选对象
struct PoiCandidate {
    int uid = -1;          // 进程内唯一编号（推荐、索引、去重的键）
    int siteIndex = -1;    // 所属站点（Dataset 索引）；全局景点目录为 -1
    std::string qid;       // 外部数据主键（Wikidata QID 等），无则为空
    NodeId nodeId = kInvalidNode;  // 对应路网节点；无路网数据时为 kInvalidNode
    std::string name;
    std::string nameEn;
    std::string category;  // 类别：景点 / 博物馆 / 食堂 ...
    std::string region;    // 省 / 市 / 校区
    std::string summary;   // 简介（可能为空）
    std::string hours;     // 开放时间（可能为空）
    std::string ticket;    // 门票（可能为空）
    std::string tags;      // 以 ';' 分隔的标签串（可为空）
    std::string website;   // 官方网站（可能为空）
    NodeKind kind = NodeKind::Attraction;
    double rating = 4.5;      // 评分 0~5
    double heat = 1000.0;     // 热度（浏览量或内部热度分）
    double longitude = 0.0;
    double latitude = 0.0;
};

// 推荐结果条目
struct RecommendItem {
    int uid = -1;
    NodeId nodeId = kInvalidNode;
    std::string name;
    std::string category;
    std::string region;
    double score = 0.0;
    double rating = 0.0;
    double heat = 0.0;
    int rank = 0;  // 1 起
};

// 周边查询结果条目
struct NearbyItem {
    int uid = -1;
    NodeId nodeId = kInvalidNode;
    std::string name;
    std::string category;
    double roadDistance = 0.0;    // 真实路网距离（米）—— 不使用直线距离
    double straightDistance = 0.0;  // 直线距离，仅用于对比实验
    double rating = 0.0;
    int rank = 0;
};

// 算法运行统计（供报告与 UI 展示实测数据）
struct AlgoStats {
    int candidates = 0;   // 参与打分的候选数
    int compared = 0;     // 比较次数
    int settled = 0;      // 出堆/展开的节点数
    double micros = 0.0;  // 耗时（微秒）
};

}  // namespace ts
