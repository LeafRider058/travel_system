// include/common/types.h
// 公共基础类型与常量定义（契约层：修改需三人同步）
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ts {

using NodeId = int;
using EdgeId = int;
constexpr NodeId kInvalidNode = -1;
constexpr EdgeId kInvalidEdge = -1;

// 通行方式位掩码：一条道路可同时允许多种通行方式
enum TransportMode : uint8_t {
    kModeNone = 0u,
    kModeWalk = 1u << 0,    // 步行
    kModeBike = 1u << 1,    // 自行车（校园）
    kModeShuttle = 1u << 2, // 电瓶车 / 摆渡车（景区）
};

inline const char* modeName(uint8_t m) {
    switch (m) {
        case kModeWalk: return "步行";
        case kModeBike: return "自行车";
        case kModeShuttle: return "电瓶车";
        default: return "未知";
    }
}

// 路径优化目标
enum class Metric {
    Distance,        // 最短距离
    Time,            // 最短时间（考虑实时拥挤度）
    MultimodalTime,  // 多交通工具混合最短时间（分层图）
};

inline const char* metricName(Metric m) {
    switch (m) {
        case Metric::Distance: return "最短距离";
        case Metric::Time: return "最短时间";
        case Metric::MultimodalTime: return "混合交通最短时间";
    }
    return "?";
}

// 节点种类
enum class NodeKind : uint8_t {
    Intersection,  // 路口
    Attraction,    // 景点
    Teaching,      // 教学楼
    Dormitory,     // 宿舍楼
    Office,        // 办公楼
    Library,       // 图书馆
    Facility,      // 服务设施（商店/食堂/洗手间...）
};

inline const char* nodeKindName(NodeKind k) {
    switch (k) {
        case NodeKind::Intersection: return "路口";
        case NodeKind::Attraction: return "景点";
        case NodeKind::Teaching: return "教学楼";
        case NodeKind::Dormitory: return "宿舍楼";
        case NodeKind::Office: return "办公楼";
        case NodeKind::Library: return "图书馆";
        case NodeKind::Facility: return "服务设施";
    }
    return "?";
}

// 交通方式参数：速度单位 m/s，换乘惩罚单位 s
struct TransportProfile {
    double walkSpeed = 1.35;        // 约 4.9 km/h
    double bikeSpeed = 4.20;        // 约 15 km/h
    double shuttleSpeed = 6.90;     // 约 25 km/h
    double modeSwitchPenalty = 45.0; // 取/还车、等车时间
};

// 站点类型：校园使用 步行+自行车，景区使用 步行+电瓶车
enum class SiteKind : uint8_t { Campus, Scenic };

}  // namespace ts
