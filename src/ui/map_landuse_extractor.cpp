// src/ui/map_landuse_extractor.cpp
// 真实高德 2D 平面图（webrd0x style=8）区块矢量化提取实现：
//   1. 依据实测高德 2D 调色板精准分类 水体 / 绿地 / 校园广场 / 建筑楼房；
//   2. 形态学滤波填补地名文字空洞并去除孤立噪点；
//   3. BFS 连通域 + Moore-Neighbor 8-邻域外轮廓追踪；
//   4. Douglas-Peucker 多边形化简并映射至与路网 1:1 对齐的场景坐标。
#include "map_landuse_extractor.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <vector>

namespace travel::ui {
namespace {

inline bool isWaterRgb(int r, int g, int b) {
    // 1) 高德标准湖泊/河流蓝 RGB(173, 210, 255)：B-R 约 82，严格与大学底色(220,234,240, B-R=20)和大学楼房(221,234,249, B-R=28)隔离
    if (b >= 236 && r <= 198 && (b - r) >= 54 && (g - r) >= 22 && b > g) return true;
    // 2) 高德护城河/公园浅湖青碧色 RGB(185, 226, 220)
    if (r <= 198 && g >= 216 && b >= 210 && (g - r) >= 30 && (b - r) >= 24 && std::abs(g - b) <= 14) return true;
    return false;
}

inline bool isGreenRgb(int r, int g, int b) {
    // 1) 高德公园/树林/绿化带主色 RGB(207, 232, 167) 及其浅/深绿变体（r>=135 排除深绿交通标）
    if (g >= 188 && r >= 135 && b <= 212 && (g - r) >= 10 && (g - b) >= 18) return true;
    // 2) 高德校园/公园足球场绿茵草坪 RGB(164, 223, 185)
    if (g >= 208 && r >= 145 && r <= 185 && b >= 165 && b <= 205 && (g - r) >= 42 && (g - b) >= 24) return true;
    return false;
}

inline bool isSportsRgb(int r, int g, int b) {
    // 高德大学/体育场塑胶跑道砖粉色 RGB(233, 194, 190)
    return r >= 220 && r <= 245 && g >= 180 && g <= 208 && b >= 175 && b <= 204 &&
           (r - g) >= 26 && (r - b) >= 28 && std::abs(g - b) <= 12;
}

inline bool isCampusBuildingRgb(int r, int g, int b) {
    // 高德大学校园内教学楼/实验楼/宿舍楼专用浅蓝灰填充：
    // RGB(221, 234, 249)、RGB(216, 229, 245)、RGB(217, 229, 245)、RGB(213, 227, 242)
    return b >= 238 && g >= 222 && g <= 240 && r >= 206 && r <= 228 &&
           (b - g) >= 10 && (b - g) <= 22 && (b - r) >= 22 && (b - r) <= 38;
}

inline bool isCampusPlazaRgb(int r, int g, int b) {
    // 1) 高德大学校园淡蓝灰教育用地底色 RGB(220, 234, 240) / (220, 233, 235) / (212, 227, 236)
    if (b >= 226 && b <= 244 && g >= 220 && g <= 240 && r >= 206 && r <= 228 &&
        (b - r) >= 10 && (b - r) <= 24 && (g - r) >= 8 && (b - g) <= 10) {
        return true;
    }
    // 2) 高德高校/科研院所淡紫灰区块 RGB(233, 224, 237)
    if (b >= 228 && r >= 222 && g >= 214 && (b - g) >= 8 && (r - g) >= 5 && std::abs(b - r) <= 12) {
        return true;
    }
    return false;
}

inline bool isBuildingRgb(int r, int g, int b) {
    // 1) 高德大学校园内教学楼/宿舍楼轮廓
    if (isCampusBuildingRgb(r, g, b)) return true;
    // 2) 高德常规市区/景区楼房填充 RGB(238, 236, 231) 及 2.5D 屋顶阴影 RGB(222..238, 216..236, 204..232)
    // 排除普通底色 RGB(252, 249, 242)、白色道路 RGB(254, 254, 254) 与黄色主干道
    const int mx = std::max({r, g, b});
    const int mn = std::min({r, g, b});
    if (mn < 200 || mx > 243) return false;
    if ((mx - mn) > 20) return false;
    if (r < b) return false;  // 排除偏蓝的校园底色/冷灰标注
    return true;
}

// 3x3 膨胀
std::vector<uint8_t> dilate3x3(const std::vector<uint8_t>& src, int w, int h) {
    std::vector<uint8_t> dst(static_cast<size_t>(w * h), 0);
    for (int y = 0; y < h; ++y) {
        const int y0 = std::max(0, y - 1);
        const int y1 = std::min(h - 1, y + 1);
        for (int x = 0; x < w; ++x) {
            if (src[static_cast<size_t>(y * w + x)]) {
                dst[static_cast<size_t>(y * w + x)] = 1;
                continue;
            }
            const int x0 = std::max(0, x - 1);
            const int x1 = std::min(w - 1, x + 1);
            uint8_t hit = 0;
            for (int ny = y0; ny <= y1 && !hit; ++ny) {
                for (int nx = x0; nx <= x1; ++nx) {
                    if (src[static_cast<size_t>(ny * w + nx)]) {
                        hit = 1;
                        break;
                    }
                }
            }
            dst[static_cast<size_t>(y * w + x)] = hit;
        }
    }
    return dst;
}

// 3x3 腐蚀
std::vector<uint8_t> erode3x3(const std::vector<uint8_t>& src, int w, int h) {
    std::vector<uint8_t> dst(static_cast<size_t>(w * h), 0);
    for (int y = 0; y < h; ++y) {
        const int y0 = std::max(0, y - 1);
        const int y1 = std::min(h - 1, y + 1);
        for (int x = 0; x < w; ++x) {
            if (!src[static_cast<size_t>(y * w + x)]) continue;
            const int x0 = std::max(0, x - 1);
            const int x1 = std::min(w - 1, x + 1);
            uint8_t ok = 1;
            for (int ny = y0; ny <= y1 && ok; ++ny) {
                for (int nx = x0; nx <= x1; ++nx) {
                    if (!src[static_cast<size_t>(ny * w + nx)]) {
                        ok = 0;
                        break;
                    }
                }
            }
            dst[static_cast<size_t>(y * w + x)] = ok;
        }
    }
    return dst;
}

// 轻量去毛刺：剔除 4-邻域少于 2 个同类像素的孤立噪点（保留锐利建筑边缘）
std::vector<uint8_t> despeckle4(const std::vector<uint8_t>& src, int w, int h) {
    std::vector<uint8_t> dst(static_cast<size_t>(w * h), 0);
    for (int y = 1; y < h - 1; ++y) {
        for (int x = 1; x < w - 1; ++x) {
            const size_t idx = static_cast<size_t>(y * w + x);
            if (!src[idx]) continue;
            const int cnt = src[idx - 1] + src[idx + 1] +
                            src[idx - static_cast<size_t>(w)] + src[idx + static_cast<size_t>(w)];
            if (cnt >= 2) dst[idx] = 1;
        }
    }
    return dst;
}

// 闭合轮廓的 Douglas-Peucker 多边形化简
void dpRecurse(const std::vector<QPointF>& pts, int first, int last, double epsSq,
               std::vector<uint8_t>& keep) {
    if (last <= first + 1) return;
    const QPointF& a = pts[static_cast<size_t>(first)];
    const QPointF& b = pts[static_cast<size_t>(last)];
    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double lenSq = dx * dx + dy * dy;

    double bestDistSq = -1.0;
    int bestIdx = -1;
    for (int i = first + 1; i < last; ++i) {
        const QPointF& p = pts[static_cast<size_t>(i)];
        double dSq = 0.0;
        if (lenSq <= 1e-12) {
            const double px = p.x() - a.x();
            const double py = p.y() - a.y();
            dSq = px * px + py * py;
        } else {
            const double cross = (p.x() - a.x()) * dy - (p.y() - a.y()) * dx;
            dSq = (cross * cross) / lenSq;
        }
        if (dSq > bestDistSq) {
            bestDistSq = dSq;
            bestIdx = i;
        }
    }
    if (bestIdx >= 0 && bestDistSq > epsSq) {
        keep[static_cast<size_t>(bestIdx)] = 1;
        dpRecurse(pts, first, bestIdx, epsSq, keep);
        dpRecurse(pts, bestIdx, last, epsSq, keep);
    }
}

QVector<QPointF> simplifyClosedPolygon(const std::vector<QPointF>& ring, double eps) {
    const int n = static_cast<int>(ring.size());
    if (n <= 4) {
        QVector<QPointF> out;
        out.reserve(n);
        for (const QPointF& p : ring) out.append(p);
        return out;
    }
    // 找距离首点最远的对角点把闭合环拆成两段分别化简，避免起点处人为切平
    int split = n / 2;
    double maxD = -1.0;
    for (int i = 1; i < n; ++i) {
        const double dx = ring[static_cast<size_t>(i)].x() - ring[0].x();
        const double dy = ring[static_cast<size_t>(i)].y() - ring[0].y();
        const double d = dx * dx + dy * dy;
        if (d > maxD) {
            maxD = d;
            split = i;
        }
    }

    std::vector<QPointF> seg1(ring.begin(), ring.begin() + split + 1);
    std::vector<QPointF> seg2(ring.begin() + split, ring.end());
    seg2.push_back(ring[0]);

    const double epsSq = eps * eps;
    std::vector<uint8_t> k1(seg1.size(), 0);
    k1.front() = 1;
    k1.back() = 1;
    dpRecurse(seg1, 0, static_cast<int>(seg1.size()) - 1, epsSq, k1);

    std::vector<uint8_t> k2(seg2.size(), 0);
    k2.front() = 1;
    k2.back() = 1;
    dpRecurse(seg2, 0, static_cast<int>(seg2.size()) - 1, epsSq, k2);

    QVector<QPointF> out;
    for (size_t i = 0; i < seg1.size(); ++i) {
        if (k1[i]) out.append(seg1[i]);
    }
    for (size_t i = 1; i + 1 < seg2.size(); ++i) {
        if (k2[i]) out.append(seg2[i]);
    }
    return out;
}

// Moore-Neighbor 8-邻域外轮廓追踪（仅追踪指定 labelId 的连通域外边界）
std::vector<QPointF> traceOuterContour(const std::vector<int>& labels,
                                       int w,
                                       int h,
                                       int labelId,
                                       int startX,
                                       int startY) {
    // 顺时针 8 邻域方向：W, NW, N, NE, E, SE, S, SW
    static constexpr int kDx[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
    static constexpr int kDy[8] = {0, -1, -1, -1, 0, 1, 1, 1};

    auto isInside = [&](int x, int y) -> bool {
        if (x < 0 || x >= w || y < 0 || y >= h) return false;
        return labels[static_cast<size_t>(y * w + x)] == labelId;
    };

    std::vector<QPointF> contour;
    contour.reserve(128);
    int cx = startX;
    int cy = startY;
    // startX/startY 是最左上像素，其正西侧 (startX-1, startY) 必然为背景，回溯方向为 0 (W)
    int backDir = 0;
    const int maxSteps = std::min(w * h * 2, 16000);

    for (int step = 0; step < maxSteps; ++step) {
        contour.emplace_back(cx + 0.5, cy + 0.5);
        int foundDir = -1;
        // 从回溯方向的下一个顺时针邻域开始搜索
        for (int k = 1; k <= 8; ++k) {
            const int dir = (backDir + k) & 7;
            const int nx = cx + kDx[dir];
            const int ny = cy + kDy[dir];
            if (isInside(nx, ny)) {
                foundDir = dir;
                break;
            }
        }
        if (foundDir < 0) break;  // 单像素孤立点
        cx += kDx[foundDir];
        cy += kDy[foundDir];
        // 新回溯方向指向前一个背景邻域
        backDir = (foundDir + 5) & 7;
        if (cx == startX && cy == startY && step > 1) {
            break;
        }
    }
    return contour;
}

void extractMaskPolygons(const std::vector<uint8_t>& mask,
                         int w,
                         int h,
                         LanduseKind kind,
                         int minAreaCells,
                         double simplifyEps,
                         double cellSizeMeters,
                         const QPointF& worldOrigin,
                         QVector<ExtractedLandusePolygon>* out) {
    std::vector<int> labels(static_cast<size_t>(w * h), 0);
    int nextLabel = 0;
    std::queue<int> q;

    static constexpr int kDx4[4] = {-1, 1, 0, 0};
    static constexpr int kDy4[4] = {0, 0, -1, 1};

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int idx = y * w + x;
            if (!mask[static_cast<size_t>(idx)] || labels[static_cast<size_t>(idx)] != 0) continue;
            const int lid = ++nextLabel;
            labels[static_cast<size_t>(idx)] = lid;
            q.push(idx);

            int area = 0;
            // 按行优先扫描，首次遇到的 (x, y) 就是该连通域的最左上像素
            const int startX = x;
            const int startY = y;

            while (!q.empty()) {
                const int cur = q.front();
                q.pop();
                ++area;
                const int ux = cur % w;
                const int uy = cur / w;
                for (int d = 0; d < 4; ++d) {
                    const int nx = ux + kDx4[d];
                    const int ny = uy + kDy4[d];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    const int nidx = ny * w + nx;
                    if (mask[static_cast<size_t>(nidx)] && labels[static_cast<size_t>(nidx)] == 0) {
                        labels[static_cast<size_t>(nidx)] = lid;
                        q.push(nidx);
                    }
                }
            }

            if (area < minAreaCells) continue;

            const std::vector<QPointF> rawContour = traceOuterContour(labels, w, h, lid, startX, startY);
            if (rawContour.size() < 3) continue;

            const QVector<QPointF> simplified = simplifyClosedPolygon(rawContour, simplifyEps);
            if (simplified.size() < 3) continue;

            ExtractedLandusePolygon poly;
            poly.kind = kind;
            poly.areaPx = static_cast<double>(area);
            poly.worldPoints.reserve(simplified.size());
            double minX = 1e18, maxX = -1e18, minY = 1e18, maxY = -1e18;
            for (const QPointF& cp : simplified) {
                const double wx = worldOrigin.x() + cp.x() * cellSizeMeters;
                const double wy = worldOrigin.y() + cp.y() * cellSizeMeters;
                poly.worldPoints.append(QPointF(wx, wy));
                minX = std::min(minX, wx);
                maxX = std::max(maxX, wx);
                minY = std::min(minY, wy);
                maxY = std::max(maxY, wy);
            }
            poly.bounds = QRectF(minX, minY, maxX - minX, maxY - minY);
            out->append(std::move(poly));
        }
    }
}

}  // namespace

QVector<ExtractedLandusePolygon> MapLanduseExtractor::extractFromAmap2D(const QImage& stitchedAmap2D,
                                                                        double metersPerPx,
                                                                        const QPointF& worldOrigin) {
    QVector<ExtractedLandusePolygon> result;
    if (stitchedAmap2D.isNull() || stitchedAmap2D.width() < 16 || stitchedAmap2D.height() < 16 ||
        metersPerPx <= 0.0) {
        return result;
    }

    const QImage img = (stitchedAmap2D.format() == QImage::Format_ARGB32 ||
                        stitchedAmap2D.format() == QImage::Format_RGB32)
                           ? stitchedAmap2D
                           : stitchedAmap2D.convertToFormat(QImage::Format_ARGB32);

    const int srcW = img.width();
    const int srcH = img.height();
    // 2x2 降采样（1024x768 -> 512x384）：兼顾轮廓精度与毫秒级提取速度
    const int step = (srcW >= 512 && srcH >= 512) ? 2 : 1;
    const int gw = srcW / step;
    const int gh = srcH / step;
    if (gw < 8 || gh < 8) return result;

    std::vector<uint8_t> waterMask(static_cast<size_t>(gw * gh), 0);
    std::vector<uint8_t> greenMask(static_cast<size_t>(gw * gh), 0);
    std::vector<uint8_t> plazaMask(static_cast<size_t>(gw * gh), 0);
    std::vector<uint8_t> sportsMask(static_cast<size_t>(gw * gh), 0);
    std::vector<uint8_t> bldgMask(static_cast<size_t>(gw * gh), 0);

    for (int gy = 0; gy < gh; ++gy) {
        const int sy0 = gy * step;
        const QRgb* row0 = reinterpret_cast<const QRgb*>(img.constScanLine(sy0));
        const QRgb* row1 = (step == 2) ? reinterpret_cast<const QRgb*>(img.constScanLine(sy0 + 1)) : row0;
        for (int gx = 0; gx < gw; ++gx) {
            const int sx0 = gx * step;
            int wCnt = 0, gCnt = 0, pCnt = 0, sCnt = 0, bCnt = 0;
            for (int dy = 0; dy < step; ++dy) {
                const QRgb* row = (dy == 0) ? row0 : row1;
                for (int dx = 0; dx < step; ++dx) {
                    const QRgb px = row[sx0 + dx];
                    if (qAlpha(px) < 128) continue;
                    const int r = qRed(px);
                    const int g = qGreen(px);
                    const int b = qBlue(px);
                    // 注意优先级：先判真实水体、绿地、塑胶跑道、建筑（含高校浅蓝楼），再判校园教育底色
                    if (isWaterRgb(r, g, b)) {
                        ++wCnt;
                    } else if (isGreenRgb(r, g, b)) {
                        ++gCnt;
                    } else if (isSportsRgb(r, g, b)) {
                        ++sCnt;
                    } else if (isBuildingRgb(r, g, b)) {
                        ++bCnt;
                    } else if (isCampusPlazaRgb(r, g, b)) {
                        ++pCnt;
                    }
                }
            }
            const size_t idx = static_cast<size_t>(gy * gw + gx);
            const int need = (step == 2) ? 2 : 1;
            if (wCnt >= need) {
                waterMask[idx] = 1;
            } else if (gCnt >= need) {
                greenMask[idx] = 1;
            } else if (sCnt >= need) {
                sportsMask[idx] = 1;
            } else if (bCnt >= need) {
                bldgMask[idx] = 1;
            } else if (pCnt >= need) {
                plazaMask[idx] = 1;
            }
        }
    }

    // 形态学去噪与文字空洞填补：
    // Water / Green / CampusPlaza / Sports 做 1 次闭运算 + 1 次开运算，平滑还原真实大片水体、绿地与校园用地
    waterMask = erode3x3(dilate3x3(waterMask, gw, gh), gw, gh);
    waterMask = dilate3x3(erode3x3(waterMask, gw, gh), gw, gh);

    greenMask = erode3x3(dilate3x3(greenMask, gw, gh), gw, gh);
    greenMask = dilate3x3(erode3x3(greenMask, gw, gh), gw, gh);

    plazaMask = erode3x3(dilate3x3(plazaMask, gw, gh), gw, gh);
    plazaMask = dilate3x3(erode3x3(plazaMask, gw, gh), gw, gh);

    sportsMask = erode3x3(dilate3x3(sportsMask, gw, gh), gw, gh);
    sportsMask = dilate3x3(erode3x3(sportsMask, gw, gh), gw, gh);

    // Building 仅做轻度去孤立噪点，保持真实楼宇的清晰几何边缘与楼间距
    bldgMask = despeckle4(bldgMask, gw, gh);

    const double cellMeters = metersPerPx * step;
    extractMaskPolygons(plazaMask, gw, gh, LanduseKind::CampusPlaza, 36, 1.3, cellMeters, worldOrigin, &result);
    extractMaskPolygons(sportsMask, gw, gh, LanduseKind::Sports, 14, 1.1, cellMeters, worldOrigin, &result);
    extractMaskPolygons(greenMask, gw, gh, LanduseKind::Green, 16, 1.15, cellMeters, worldOrigin, &result);
    extractMaskPolygons(waterMask, gw, gh, LanduseKind::Water, 14, 1.1, cellMeters, worldOrigin, &result);
    extractMaskPolygons(bldgMask, gw, gh, LanduseKind::Building, 5, 0.75, cellMeters, worldOrigin, &result);

    return result;
}

}  // namespace travel::ui
