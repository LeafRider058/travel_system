// src/ui/map_quality.h
// 地图渲染质量相关的纯函数集合（不依赖 MapView / 网络）。
//
// 功能：
//   1. 卫星影像金字塔的层级推导与夹取（不让视图无限往上要瓦片）；
//   2. 高德「无影像」占位图识别（避免整屏发灰）；
//   3. 折线平滑（Chaikin 角切 + 浮点 Douglas-Peucker），把栅格骨架的
//      单像素台阶变成圆滑道路。
// 时间复杂度：层级 O(1)；占位图 O(64*64)；平滑 O(N*迭代 + N log N)。
// 空间复杂度：占位图 O(1)；平滑 O(N)。
// 边界条件：空图 / 空折线 / 单点折线 / 非法缩放比均返回安全值。
#pragma once

#include <QImage>
#include <QPointF>
#include <vector>

namespace travel::ui {

// 矢量瓦片层级范围（与 tile_source.h 的 kVectorZoomMin/Max 保持一致）
constexpr int kRasterZoomMin = 13;
// 高德卫星影像在大多数区域只到 z18，z19 起返回「此区域无卫星图」占位图。
constexpr int kRasterZoomMax = 18;
// 允许把影像放大到其原生分辨率的多少倍；超过就说明该层级已经没意义。
constexpr double kRasterMaxUpscale = 2.0;

// 由「当前视图比例 + 站点基准层级」推导卫星瓦片应取的层级。
// baseZoom 为站点默认层级（不会再往下降），want 会被夹在 [baseZoom, kRasterZoomMax]。
int clampRasterZoom(int want, int baseZoom);

// 判断一张瓦片是不是高德的「无影像」占位图。
// 判据：缩到 64x64 后颜色种类极少且主色占比极高。
// 注意不能用亮度标准差——夜间或大面积水域的真实影像对比度本来就低。
bool isPlaceholderTile(const QImage& img);

// Chaikin 角切法平滑：每条线段替换为 3/4 与 1/4 两个点。
// iterations 次之后，90 度台阶会变成圆角；端点保持不变。
std::vector<QPointF> chaikinSmooth(const std::vector<QPointF>& pts, int iterations);

// 浮点 Douglas-Peucker 精简。eps 为允许的最大偏离距离（同坐标系单位）。
std::vector<QPointF> simplifyPolyline(const std::vector<QPointF>& pts, double eps);

// 组合流程：先平滑再精简，供道路提取器直接使用。
std::vector<QPointF> smoothRoadPolyline(const std::vector<QPointF>& pts,
                                        int iterations = 2,
                                        double eps = 0.6);

}  // namespace travel::ui
