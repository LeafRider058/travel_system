// src/ui/map_road_extractor.cpp
#include "map_road_extractor.h"

#include <QColor>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace travel::ui {

namespace {

enum class PixelClass : uint8_t {
    Land = 0,
    Water = 1,
    MinorRoad = 2,
    MajorRoad = 3
};

PixelClass classifyAmapPixel(QRgb rgb) {
    const int r = qRed(rgb);
    const int g = qGreen(rgb);
    const int b = qBlue(rgb);

    // 1. 高德水系（典型 RGB(160,204,252) / 浅湖蓝）
    if (b >= 205 && (b - r) >= 32 && (b - g) >= 18) {
        return PixelClass::Water;
    }
    // 2. 高德黄/橙色主干道与快速路（典型 RGB(244,224,160) / 橙色大道）
    if (r >= 225 && g >= 145 && g <= 235 && b <= 185 && (r - b) >= 45) {
        return PixelClass::MajorRoad;
    }
    // 3. 高德纯白/极浅灰城市次干道与内部道路（典型 RGB(252,252,252)）
    if (r >= 245 && g >= 245 && b >= 242 && std::abs(r - b) <= 10 && std::abs(r - g) <= 8) {
        return PixelClass::MinorRoad;
    }
    return PixelClass::Land;
}

struct CandidateNode {
    int px = -1;
    int py = -1;
    int roadScore = 0;  // 3=MajorRoad, 2=MinorRoad, 1=Land
    int gridR = 0;
    int gridC = 0;
    int graphId = -1;
};

}  // namespace

bool MapRoadExtractor::extractFromAmapImage(const QImage& amap2dImage,
                                            double metersPerPx,
                                            const ts::SiteInfo& site,
                                            ts::DirectedGraph* outGraph,
                                            ts::ArrayList<ts::PoiInfo>* outPois) {
    if (amap2dImage.isNull() || outGraph == nullptr || outPois == nullptr) return false;
    const int W = amap2dImage.width();
    const int H = amap2dImage.height();
    if (W < 256 || H < 256) return false;

    // 预分类整张真实地图图像，加速后续邻域搜索与连边检测
    std::vector<PixelClass> cls(static_cast<size_t>(W) * H, PixelClass::Land);
    for (int y = 0; y < H; ++y) {
        const QRgb* scan = reinterpret_cast<const QRgb*>(amap2dImage.constScanLine(y));
        for (int x = 0; x < W; ++x) {
            cls[static_cast<size_t>(y) * W + x] = classifyAmapPixel(scan[x]);
        }
    }

    auto pixelAt = [&](int x, int y) -> PixelClass {
        x = std::clamp(x, 0, W - 1);
        y = std::clamp(y, 0, H - 1);
        return cls[static_cast<size_t>(y) * W + x];
    };

    // 在 1024x768 真实地图上以 18x14 网格做道路吸附采样（每格约 56px ≈ 50~85 米）
    constexpr int kCols = 18;
    constexpr int kRows = 14;
    const double stepX = static_cast<double>(W - 48) / (kCols - 1);
    const double stepY = static_cast<double>(H - 48) / (kRows - 1);
    const int searchRad = 24;

    std::vector<CandidateNode> grid(static_cast<size_t>(kRows) * kCols);
    std::vector<int> validCells;

    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            const int cx = static_cast<int>(24 + c * stepX);
            const int cy = static_cast<int>(24 + r * stepY);

            int bestScore = -1;
            int bestDist2 = 1e9;
            int bestX = -1;
            int bestY = -1;

            // 在单元邻域内优先吸附到真实主干道/次干道像素，绝对避开纯水域
            for (int dy = -searchRad; dy <= searchRad; dy += 2) {
                for (int dx = -searchRad; dx <= searchRad; dx += 2) {
                    const int x = cx + dx;
                    const int y = cy + dy;
                    if (x < 12 || x >= W - 12 || y < 12 || y >= H - 12) continue;
                    const PixelClass pc = pixelAt(x, y);
                    if (pc == PixelClass::Water) continue;

                    int score = (pc == PixelClass::MajorRoad) ? 3
                                : (pc == PixelClass::MinorRoad) ? 2
                                                                : 1;
                    // 若邻域 4 像素也是道路，说明位于真实路带中心而非孤立文字噪点
                    if (score >= 2) {
                        int roadNeighbors = 0;
                        if (pixelAt(x + 3, y) >= PixelClass::MinorRoad) ++roadNeighbors;
                        if (pixelAt(x - 3, y) >= PixelClass::MinorRoad) ++roadNeighbors;
                        if (pixelAt(x, y + 3) >= PixelClass::MinorRoad) ++roadNeighbors;
                        if (pixelAt(x, y - 3) >= PixelClass::MinorRoad) ++roadNeighbors;
                        if (roadNeighbors < 2) score = 1;
                    }

                    const int d2 = dx * dx + dy * dy;
                    if (score > bestScore || (score == bestScore && d2 < bestDist2)) {
                        bestScore = score;
                        bestDist2 = d2;
                        bestX = x;
                        bestY = y;
                    }
                }
            }

            CandidateNode& node = grid[static_cast<size_t>(r) * kCols + c];
            node.gridR = r;
            node.gridC = c;
            if (bestScore >= 1) {
                node.px = bestX;
                node.py = bestY;
                node.roadScore = bestScore;
                validCells.push_back(r * kCols + c);
            }
        }
    }

    if (validCells.size() < 12) return false;

    // 建临时无向邻接表，按真实地图道路像素与严格避水规则连边
    struct TempEdge {
        int u = 0;
        int v = 0;
        double distMeters = 0.0;
        bool isMajor = false;
        bool isMinor = false;
    };
    std::vector<TempEdge> tempEdges;
    std::vector<std::vector<int>> adj(grid.size());

    const int dr[4] = {0, 1, 1, 1};
    const int dc[4] = {1, 0, 1, -1};

    for (int idx : validCells) {
        const CandidateNode& a = grid[static_cast<size_t>(idx)];
        for (int dir = 0; dir < 4; ++dir) {
            const int nr = a.gridR + dr[dir];
            const int nc = a.gridC + dc[dir];
            if (nr < 0 || nr >= kRows || nc < 0 || nc >= kCols) continue;
            const int nIdx = nr * kCols + nc;
            const CandidateNode& b = grid[static_cast<size_t>(nIdx)];
            if (b.px < 0) continue;

            const double dx = static_cast<double>(b.px - a.px);
            const double dy = static_cast<double>(b.py - a.py);
            const double pxDist = std::hypot(dx, dy);
            if (pxDist < 12.0 || pxDist > stepX * 1.9) continue;

            // 沿线段采样 14 个点检查是否跨水及道路贴合度
            constexpr int kSamples = 14;
            int waterCount = 0;
            int majorCount = 0;
            int roadCount = 0;
            for (int s = 1; s < kSamples; ++s) {
                const double t = static_cast<double>(s) / kSamples;
                const int sx = static_cast<int>(a.px + dx * t);
                const int sy = static_cast<int>(a.py + dy * t);
                // 检查垂直法向 ±2px 容忍轻微道路弯曲
                PixelClass bestSample = pixelAt(sx, sy);
                if (bestSample < PixelClass::MinorRoad) {
                    for (int off : {-2, 2}) {
                        PixelClass p1 = pixelAt(sx + off, sy);
                        PixelClass p2 = pixelAt(sx, sy + off);
                        if (p1 > bestSample && p1 != PixelClass::Water) bestSample = p1;
                        if (p2 > bestSample && p2 != PixelClass::Water) bestSample = p2;
                    }
                }
                if (bestSample == PixelClass::Water) {
                    ++waterCount;
                } else if (bestSample == PixelClass::MajorRoad) {
                    ++majorCount;
                    ++roadCount;
                } else if (bestSample == PixelClass::MinorRoad) {
                    ++roadCount;
                }
            }

            // 严格避水：跨水比例超过 15% 绝不连边（防止路网横穿湖面！）
            if (waterCount * 100 > (kSamples - 1) * 15) continue;

            // 对角线仅在确实沿道路走向时才连接，避免杂乱交叉
            const bool isDiag = (dir >= 2);
            if (isDiag && roadCount < 4) continue;

            // 陆地与道路连接：道路点之间或紧邻陆地接入
            if (a.roadScore == 1 && b.roadScore == 1 && roadCount < 2 && isDiag) continue;

            TempEdge te;
            te.u = idx;
            te.v = nIdx;
            te.distMeters = std::max(15.0, pxDist * metersPerPx);
            te.isMajor = (majorCount >= 3) || (a.roadScore == 3 && b.roadScore == 3);
            te.isMinor = (roadCount >= 3) || (a.roadScore >= 2 && b.roadScore >= 2);
            tempEdges.push_back(te);
            adj[static_cast<size_t>(idx)].push_back(nIdx);
            adj[static_cast<size_t>(nIdx)].push_back(idx);
        }
    }

    if (tempEdges.size() < 15) return false;

    // BFS 找出最大连通分量，保证所有可选地点 100% 沿真实道路可达
    std::vector<int> comp(grid.size(), -1);
    int bestCompId = -1;
    int bestCompSize = 0;
    int compId = 0;
    std::vector<int> q;
    for (int idx : validCells) {
        if (comp[static_cast<size_t>(idx)] != -1) continue;
        q.clear();
        q.push_back(idx);
        comp[static_cast<size_t>(idx)] = compId;
        for (size_t head = 0; head < q.size(); ++head) {
            int u = q[head];
            for (int v : adj[static_cast<size_t>(u)]) {
                if (comp[static_cast<size_t>(v)] == -1) {
                    comp[static_cast<size_t>(v)] = compId;
                    q.push_back(v);
                }
            }
        }
        if (static_cast<int>(q.size()) > bestCompSize) {
            bestCompSize = static_cast<int>(q.size());
            bestCompId = compId;
        }
        ++compId;
    }

    if (bestCompSize < 10) return false;

    // 构建最终与真实地图 1:1 像素对齐的 DirectedGraph
    outGraph->clear();
    outPois->clear();

    std::vector<int> keptCells;
    for (int idx : validCells) {
        if (comp[static_cast<size_t>(idx)] != bestCompId) continue;
        CandidateNode& cn = grid[static_cast<size_t>(idx)];
        const double gx = cn.px * metersPerPx;
        const double gy = -cn.py * metersPerPx;  // MapView 中 mapPoint(x, y) = (x, -y) -> (px*m, py*m)
        const std::string nodeName = "路口_" + std::to_string(keptCells.size() + 1);
        cn.graphId = outGraph->addNode(nodeName, gx, gy, ts::NodeKind::Intersection);
        keptCells.push_back(idx);
    }

    const bool isCampus = (site.kind == ts::SiteKind::Campus);
    for (const auto& te : tempEdges) {
        const int u = grid[static_cast<size_t>(te.u)].graphId;
        const int v = grid[static_cast<size_t>(te.v)].graphId;
        if (u < 0 || v < 0) continue;

        uint8_t mask = ts::kModeWalk;
        double speed = 1.4;
        double cOff = 0.92;
        double cPeak = 0.72;
        if (te.isMajor) {
            mask = static_cast<uint8_t>(ts::kModeWalk | (isCampus ? ts::kModeBike : ts::kModeShuttle));
            speed = isCampus ? 4.5 : 6.0;
            cOff = 0.88;
            cPeak = 0.42;  // 主干道高峰拥堵明显
        } else if (te.isMinor) {
            mask = static_cast<uint8_t>(ts::kModeWalk | ts::kModeBike);
            speed = 3.2;
            cOff = 0.94;
            cPeak = 0.62;
        }
        outGraph->addEdge(u, v, te.distMeters, speed, mask, cOff, cPeak, true);
    }

    // 挑选分布均匀且位于道路枢纽的节点挂载真实感景点/建筑与服务设施 POI
    std::vector<int> hubs = keptCells;
    std::sort(hubs.begin(), hubs.end(), [&](int a, int b) {
        const auto& na = grid[static_cast<size_t>(a)];
        const auto& nb = grid[static_cast<size_t>(b)];
        if (na.roadScore != nb.roadScore) return na.roadScore > nb.roadScore;
        return adj[static_cast<size_t>(a)].size() > adj[static_cast<size_t>(b)].size();
    });

    static const char* kScenicPois[] = {
        "主入口广场", "湖畔观景台", "古亭长廊", "文化展馆", "中心广场",
        "北门游览区", "东岸步道", "南门入口", "花溪景区", "游船码头",
        "游客中心", "全景塔台", "林荫大道", "历史碑亭", "西岸观景台", "生态园"
    };
    static const char* kCampusPois[] = {
        "主教学楼", "图书馆", "学生活动中心", "科研实验楼", "体育馆",
        "大礼堂", "第一教学楼", "行政办公楼", "校史馆", "西门广场",
        "南门入口", "北门广场", "研究生楼", "学生食堂", "艺术中心", "创新基地"
    };
    static const char* kFacilities[] = {
        "洗手间", "便利店", "风味餐厅", "咖啡馆", "停车场", "医疗站", "观光车站", "文创商店"
    };

    std::vector<int> chosenNodes;
    auto farEnough = [&](int cellIdx, double minPx) {
        const auto& c = grid[static_cast<size_t>(cellIdx)];
        for (int prev : chosenNodes) {
            const auto& p = grid[static_cast<size_t>(prev)];
            if (std::hypot(c.px - p.px, c.py - p.py) < minPx) return false;
        }
        return true;
    };

    int poiCount = 0;
    for (int cellIdx : hubs) {
        if (poiCount >= 14) break;
        if (!farEnough(cellIdx, 115.0)) continue;
        chosenNodes.push_back(cellIdx);
        const int gid = grid[static_cast<size_t>(cellIdx)].graphId;
        const std::string name = isCampus ? kCampusPois[poiCount % 16] : kScenicPois[poiCount % 16];
        const ts::NodeKind kind = isCampus ? ((poiCount == 1) ? ts::NodeKind::Library
                                                              : ts::NodeKind::Teaching)
                                           : ts::NodeKind::Attraction;
        outGraph->mutableNode(gid).name = name;
        outGraph->mutableNode(gid).kind = kind;

        ts::PoiInfo p;
        p.nodeId = gid;
        p.name = name;
        p.category = isCampus ? "校园建筑" : "景区地标";
        p.kind = kind;
        p.rating = 4.2 + (poiCount % 8) * 0.1;
        p.heat = 600 + (14 - poiCount) * 45;
        outPois->pushBack(p);
        ++poiCount;
    }

    int facCount = 0;
    for (int cellIdx : hubs) {
        if (facCount >= 10) break;
        if (!farEnough(cellIdx, 82.0)) continue;
        chosenNodes.push_back(cellIdx);
        const int gid = grid[static_cast<size_t>(cellIdx)].graphId;
        const std::string name = std::string(kFacilities[facCount % 8]) + "#" + std::to_string(facCount + 1);
        outGraph->mutableNode(gid).name = name;
        outGraph->mutableNode(gid).kind = ts::NodeKind::Facility;

        ts::PoiInfo p;
        p.nodeId = gid;
        p.name = name;
        p.category = kFacilities[facCount % 8];
        p.kind = ts::NodeKind::Facility;
        p.rating = 4.0 + (facCount % 6) * 0.12;
        p.heat = 280 + facCount * 20;
        outPois->pushBack(p);
        ++facCount;
    }

    return outGraph->nodeCount() >= 10 && outGraph->edgeCount() >= 10;
}

}  // namespace travel::ui
