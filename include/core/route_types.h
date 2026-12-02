// include/core/route_types.h
// 路径规划结果的统一返回结构（供 UI / 测试 / Benchmark 共用）
#pragma once

#include "common/types.h"
#include "ds/array_list.h"

namespace ts {

struct RouteResult {
    bool found = false;
    double cost = 0.0;      // 优化目标值（米 或 秒）
    double distance = 0.0;  // 路径实际路网长度（米）
    double seconds = 0.0;   // 按当前拥挤度估算的通行时间（秒）
    ArrayList<NodeId> path;    // 节点序列
    ArrayList<uint8_t> modes;  // path[i] -> path[i+1] 段所用通行方式
    int settled = 0;           // 出堆（确定最短距离）的节点数
    int relaxed = 0;           // 松弛次数
    double micros = 0.0;       // 求解耗时（微秒）

    void reset() {
        found = false;
        cost = 0.0;
        distance = 0.0;
        seconds = 0.0;
        path.clear();
        modes.clear();
        settled = 0;
        relaxed = 0;
        micros = 0.0;
    }
};

}  // namespace ts
