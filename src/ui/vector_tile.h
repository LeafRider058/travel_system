// src/ui/vector_tile.h
// 矢量瓦片数据结构与 TSVT v1 二进制编解码。
//
// 功能：以「瓦片」为单位承载道路 / 建筑 / 文字注记等矢量要素，
//       几何坐标使用瓦片局部整数网格（0..extent），与屏幕像素解耦。
// 时间复杂度：serialize / parse 均为 O(要素点总数)。
// 空间复杂度：O(要素点总数)。
// 边界条件：空瓦片可正常序列化/解析；截断或非法魔数返回 false 且不改动 out。
#pragma once

#include <QByteArray>
#include <QHash>
#include <QPointF>
#include <QString>
#include <QVariant>
#include <QVector>
#include <cstdint>

namespace travel::ui {

enum class TileGeomType : uint8_t {
    LineString = 1,
    Polygon = 2,
    Point = 3
};

enum class TileLayerId : uint8_t {
    Roads = 0,
    Buildings = 1,
    Water = 2,
    Boundary = 3,
    Labels = 4
};

struct TileFeature {
    TileLayerId layer = TileLayerId::Roads;
    TileGeomType geom = TileGeomType::LineString;
    QVector<QPointF> points;  // 瓦片局部坐标，取值 [0, extent]
    QHash<QString, QVariant> props;
};

struct VectorTile {
    static constexpr int kExtent = 4096;
    static constexpr uint8_t kVersion = 1;

    int z = 0;
    int x = 0;
    int y = 0;
    int extent = kExtent;
    QVector<TileFeature> features;

    void clear();
    QByteArray serialize() const;
    static bool parse(const QByteArray& data, VectorTile* out, QString* error);
};

}  // namespace travel::ui
