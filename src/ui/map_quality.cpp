// src/ui/map_quality.cpp
// 地图渲染质量的纯函数实现。
#include "map_quality.h"

#include <QHash>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace travel::ui {
namespace {

constexpr double kEps = 1e-12;

double pointToSegmentDistance(const QPointF& p, const QPointF& a, const QPointF& b) {
    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double len2 = dx * dx + dy * dy;
    if (len2 < kEps) return std::hypot(p.x() - a.x(), p.y() - a.y());
    double t = ((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / len2;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p.x() - (a.x() + t * dx), p.y() - (a.y() + t * dy));
}

void douglasPeucker(const std::vector<QPointF>& pts,
                    int start,
                    int end,
                    double eps,
                    std::vector<uint8_t>& keep) {
    if (end <= start + 1) return;
    double maxDist = -1.0;
    int maxIndex = -1;
    for (int i = start + 1; i < end; ++i) {
        const double d = pointToSegmentDistance(pts[static_cast<size_t>(i)],
                                                pts[static_cast<size_t>(start)],
                                                pts[static_cast<size_t>(end)]);
        if (d > maxDist) {
            maxDist = d;
            maxIndex = i;
        }
    }
    if (maxDist > eps && maxIndex > start && maxIndex < end) {
        keep[static_cast<size_t>(maxIndex)] = 1;
        douglasPeucker(pts, start, maxIndex, eps, keep);
        douglasPeucker(pts, maxIndex, end, eps, keep);
    }
}

}  // namespace

int clampRasterZoom(int want, int baseZoom) {
    const int lower = std::clamp(baseZoom, kRasterZoomMin, kRasterZoomMax);
    return std::clamp(want, lower, kRasterZoomMax);
}

bool isPlaceholderTile(const QImage& img) {
    if (img.isNull() || img.width() <= 0 || img.height() <= 0) return false;
    const QImage small = img.scaled(64, 64, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_RGB32);
    if (small.isNull()) return false;

    QHash<QRgb, int> counts;
    counts.reserve(256);
    int total = 0;
    int dominant = 0;
    for (int y = 0; y < small.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(small.constScanLine(y));
        for (int x = 0; x < small.width(); ++x) {
            const QRgb rgb = line[x] & 0x00FFFFFFu;
            const int now = ++counts[rgb];
            if (now > dominant) dominant = now;
            ++total;
        }
    }
    if (total <= 0) return false;
    const double dominantFrac = static_cast<double>(dominant) / static_cast<double>(total);
    // 实测：占位图 uniq <= 30、主色 >= 0.90；真实影像 uniq 数百以上。
    return counts.size() <= 40 && dominantFrac >= 0.85;
}

std::vector<QPointF> chaikinSmooth(const std::vector<QPointF>& pts, int iterations) {
    if (pts.size() < 3 || iterations <= 0) return pts;
    std::vector<QPointF> cur = pts;
    for (int it = 0; it < iterations; ++it) {
        if (cur.size() < 3) break;
        std::vector<QPointF> next;
        next.reserve(cur.size() * 2);
        next.push_back(cur.front());
        for (size_t i = 0; i + 1 < cur.size(); ++i) {
            const QPointF& a = cur[i];
            const QPointF& b = cur[i + 1];
            next.push_back(QPointF(a.x() * 0.75 + b.x() * 0.25, a.y() * 0.75 + b.y() * 0.25));
            next.push_back(QPointF(a.x() * 0.25 + b.x() * 0.75, a.y() * 0.25 + b.y() * 0.75));
        }
        next.push_back(cur.back());
        cur.swap(next);
    }
    return cur;
}

std::vector<QPointF> simplifyPolyline(const std::vector<QPointF>& pts, double eps) {
    if (pts.size() <= 2) return pts;
    std::vector<uint8_t> keep(pts.size(), 0);
    keep.front() = 1;
    keep.back() = 1;
    douglasPeucker(pts, 0, static_cast<int>(pts.size()) - 1, std::max(eps, 0.0), keep);
    std::vector<QPointF> out;
    out.reserve(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        if (keep[i]) out.push_back(pts[i]);
    }
    return out;
}

std::vector<QPointF> smoothRoadPolyline(const std::vector<QPointF>& pts,
                                        int iterations,
                                        double eps) {
    if (pts.size() <= 2) return pts;
    return simplifyPolyline(chaikinSmooth(pts, iterations), eps);
}

QPointF stitchLocalToScene(double x, double y, double originX, double originY) {
    return QPointF(x + originX, -y + originY);
}

}  // namespace travel::ui
