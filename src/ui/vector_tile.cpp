// src/ui/vector_tile.cpp
// TSVT v1 编解码实现。
//
// 格式（小端）：
//   magic  "TSVT"      4B
//   version u8         1B（当前 1）
//   z       u8         1B
//   x       u32        4B
//   y       u32        4B
//   extent  u32        4B
//   layerCount u8      1B
//   每个 layer:
//     layerId u8       1B
//     featureCount varint
//     每个 feature:
//       geomType u8
//       pointCount varint
//       坐标：首点 zigzag(varint) x2，后续点 zigzag(增量) x2
//       propCount varint，每项 keyLen varint + key utf8 + valueType u8 + value
//            valueType: 0=string( varint len + utf8 ), 1=double(8B), 2=int64(8B)
#include "vector_tile.h"

#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace travel::ui {
namespace {

constexpr char kMagic[4] = {'T', 'S', 'V', 'T'};

void appendVarint(QByteArray* out, quint64 value) {
    while (value >= 0x80) {
        out->append(static_cast<char>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out->append(static_cast<char>(value));
}

// 有符号整数用 zigzag 映射成无符号，避免坐标为负时浪费字节
quint64 zigzagEncode(qint64 v) {
    return (static_cast<quint64>(v) << 1) ^ static_cast<quint64>(v >> 63);
}

qint64 zigzagDecode(quint64 v) {
    return static_cast<qint64>((v >> 1) ^ (~(v & 1) + 1));
}

struct Reader {
    const QByteArray& data;
    int pos = 0;

    bool ok() const { return pos <= data.size(); }
    bool need(int n) const { return pos + n <= data.size(); }

    quint8 u8() {
        if (!need(1)) {
            pos = data.size() + 1;
            return 0;
        }
        return static_cast<quint8>(data.at(pos++));
    }

    quint32 u32() {
        if (!need(4)) {
            pos = data.size() + 1;
            return 0;
        }
        quint32 v = 0;
        std::memcpy(&v, data.constData() + pos, 4);
        pos += 4;
        return qFromLittleEndian(v);
    }

    quint64 varint() {
        quint64 result = 0;
        int shift = 0;
        while (true) {
            if (!need(1) || shift > 63) {
                pos = data.size() + 1;
                return 0;
            }
            const quint8 byte = static_cast<quint8>(data.at(pos++));
            result |= static_cast<quint64>(byte & 0x7F) << shift;
            if ((byte & 0x80) == 0) break;
            shift += 7;
        }
        return result;
    }

    double f64() {
        if (!need(8)) {
            pos = data.size() + 1;
            return 0.0;
        }
        double v = 0.0;
        std::memcpy(&v, data.constData() + pos, 8);
        pos += 8;
        return v;
    }

    qint64 i64() {
        if (!need(8)) {
            pos = data.size() + 1;
            return 0;
        }
        qint64 v = 0;
        std::memcpy(&v, data.constData() + pos, 8);
        pos += 8;
        return v;
    }

    QString utf8(quint64 len) {
        if (len > static_cast<quint64>(data.size())) {
            pos = data.size() + 1;
            return QString();
        }
        if (!need(static_cast<int>(len))) {
            pos = data.size() + 1;
            return QString();
        }
        const QString s = QString::fromUtf8(data.constData() + pos, static_cast<int>(len));
        pos += static_cast<int>(len);
        return s;
    }
};

void writeProps(QByteArray* out, const QHash<QString, QVariant>& props) {
    appendVarint(out, static_cast<quint64>(props.size()));
    for (auto it = props.constBegin(); it != props.constEnd(); ++it) {
        const QByteArray key = it.key().toUtf8();
        appendVarint(out, static_cast<quint64>(key.size()));
        out->append(key);
        const QVariant& v = it.value();
        if (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Float) {
            out->append(static_cast<char>(1));
            const double d = v.toDouble();
            out->append(reinterpret_cast<const char*>(&d), 8);
        } else if (v.typeId() == QMetaType::Int || v.typeId() == QMetaType::LongLong ||
                   v.typeId() == QMetaType::UInt || v.typeId() == QMetaType::ULongLong) {
            out->append(static_cast<char>(2));
            const qint64 n = v.toLongLong();
            out->append(reinterpret_cast<const char*>(&n), 8);
        } else {
            out->append(static_cast<char>(0));
            const QByteArray s = v.toString().toUtf8();
            appendVarint(out, static_cast<quint64>(s.size()));
            out->append(s);
        }
    }
}

bool readProps(Reader& r, QHash<QString, QVariant>* props) {
    const quint64 count = r.varint();
    if (!r.ok() || count > 4096) return false;
    for (quint64 i = 0; i < count; ++i) {
        const quint64 keyLen = r.varint();
        if (!r.ok()) return false;
        const QString key = r.utf8(keyLen);
        const quint8 type = r.u8();
        if (!r.ok()) return false;
        if (type == 1) {
            props->insert(key, r.f64());
        } else if (type == 2) {
            props->insert(key, r.i64());
        } else {
            const quint64 len = r.varint();
            if (!r.ok()) return false;
            props->insert(key, r.utf8(len));
        }
        if (!r.ok()) return false;
    }
    return true;
}

}  // namespace

void VectorTile::clear() {
    z = 0;
    x = 0;
    y = 0;
    extent = kExtent;
    features.clear();
}

QByteArray VectorTile::serialize() const {
    QByteArray out;
    out.reserve(256 + features.size() * 64);
    out.append(kMagic, 4);
    out.append(static_cast<char>(kVersion));
    out.append(static_cast<char>(static_cast<quint8>(z & 0xFF)));

    auto appendU32 = [&out](quint32 v) {
        const quint32 le = qToLittleEndian(v);
        out.append(reinterpret_cast<const char*>(&le), 4);
    };
    appendU32(static_cast<quint32>(x));
    appendU32(static_cast<quint32>(y));
    appendU32(static_cast<quint32>(extent));

    // 按 layer 分组输出，解析端只需一次遍历
    QVector<int> layerOrder;
    QHash<int, QVector<const TileFeature*>> grouped;
    for (const TileFeature& f : features) {
        const int key = static_cast<int>(f.layer);
        if (!grouped.contains(key)) layerOrder.append(key);
        grouped[key].append(&f);
    }
    std::sort(layerOrder.begin(), layerOrder.end());

    out.append(static_cast<char>(static_cast<quint8>(layerOrder.size())));
    for (int layerId : layerOrder) {
        out.append(static_cast<char>(static_cast<quint8>(layerId)));
        const auto& list = grouped[layerId];
        appendVarint(&out, static_cast<quint64>(list.size()));
        for (const TileFeature* f : list) {
            out.append(static_cast<char>(static_cast<quint8>(f->geom)));
            appendVarint(&out, static_cast<quint64>(f->points.size()));
            qint64 prevX = 0;
            qint64 prevY = 0;
            for (int i = 0; i < f->points.size(); ++i) {
                const qint64 px = static_cast<qint64>(std::llround(f->points[i].x()));
                const qint64 py = static_cast<qint64>(std::llround(f->points[i].y()));
                if (i == 0) {
                    appendVarint(&out, zigzagEncode(px));
                    appendVarint(&out, zigzagEncode(py));
                } else {
                    appendVarint(&out, zigzagEncode(px - prevX));
                    appendVarint(&out, zigzagEncode(py - prevY));
                }
                prevX = px;
                prevY = py;
            }
            writeProps(&out, f->props);
        }
    }
    return out;
}

bool VectorTile::parse(const QByteArray& data, VectorTile* out, QString* error) {
    auto fail = [error](const QString& msg) {
        if (error != nullptr) *error = msg;
        return false;
    };
    if (out == nullptr) return fail(QStringLiteral("输出参数为空"));
    if (data.size() < 17) return fail(QStringLiteral("瓦片数据过短（%1 字节）").arg(data.size()));
    if (std::memcmp(data.constData(), kMagic, 4) != 0) {
        return fail(QStringLiteral("魔数不匹配，不是 TSVT 瓦片"));
    }

    Reader r{data, 0};
    r.pos = 4;
    const quint8 version = r.u8();
    if (!r.ok()) return fail(QStringLiteral("读取版本号失败"));
    if (version != kVersion) {
        return fail(QStringLiteral("不支持的瓦片版本 %1（期望 %2）").arg(version).arg(kVersion));
    }

    VectorTile tile;
    tile.z = r.u8();
    tile.x = static_cast<int>(r.u32());
    tile.y = static_cast<int>(r.u32());
    tile.extent = static_cast<int>(r.u32());
    if (!r.ok()) return fail(QStringLiteral("读取瓦片头失败"));
    if (tile.extent <= 0) return fail(QStringLiteral("非法 extent %1").arg(tile.extent));

    const quint8 layerCount = r.u8();
    if (!r.ok() || layerCount > 32) return fail(QStringLiteral("图层数异常"));

    for (int li = 0; li < layerCount; ++li) {
        const quint8 layerId = r.u8();
        const quint64 featureCount = r.varint();
        if (!r.ok() || featureCount > 65535) return fail(QStringLiteral("要素数异常"));
        for (quint64 fi = 0; fi < featureCount; ++fi) {
            TileFeature f;
            f.layer = static_cast<TileLayerId>(layerId);
            const quint8 geomType = r.u8();
            if (geomType < 1 || geomType > 3) return fail(QStringLiteral("非法几何类型 %1").arg(geomType));
            f.geom = static_cast<TileGeomType>(geomType);
            const quint64 pointCount = r.varint();
            if (!r.ok() || pointCount > 65535) return fail(QStringLiteral("坐标点数异常"));
            f.points.reserve(static_cast<int>(pointCount));
            qint64 prevX = 0;
            qint64 prevY = 0;
            for (quint64 pi = 0; pi < pointCount; ++pi) {
                const quint64 dx = r.varint();
                const quint64 dy = r.varint();
                if (!r.ok()) return fail(QStringLiteral("坐标流截断"));
                const qint64 vx = zigzagDecode(dx);
                const qint64 vy = zigzagDecode(dy);
                if (pi == 0) {
                    prevX = vx;
                    prevY = vy;
                } else {
                    prevX += vx;
                    prevY += vy;
                }
                f.points.append(QPointF(static_cast<double>(prevX), static_cast<double>(prevY)));
            }
            if (!readProps(r, &f.props)) return fail(QStringLiteral("属性流截断"));
            tile.features.append(f);
        }
    }

    *out = tile;
    if (error != nullptr) error->clear();
    return true;
}

}  // namespace travel::ui
