// src/ui/nearby_map_widget.h
// 周边设施小地图：把「以某点为圆心、半径 R 米内的可达设施」画到**高德实景底图**上
//
// 底图与导航页同源（高德卫星影像 / 平面矢量图，GCJ-02 纠偏，磁盘缓存共用 cache/tiles），
// 之上再叠加搜索半径圈、设施编号点位与比例尺，用于解释「路网距离 / 直线距离 / 方位关系」。
// 无网络时自动回退到离线路网示意，保证课堂演示不空屏。
#pragma once

#include <QColor>
#include <QHash>
#include <QPointF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "ds/directed_graph.h"

class QNetworkAccessManager;
class QPainter;
class QPushButton;

namespace travel::ui {

class NearbyMapWidget : public QWidget {
    Q_OBJECT

public:
    struct Point {
        ts::NodeId nodeId = ts::kInvalidNode;
        QString name;
        QString category;
        double roadDistance = 0.0;  // 路网距离（米），用于标签与优先展示
    };

    explicit NearbyMapWidget(QWidget* parent = nullptr);

    // 站点中心经纬度（WGS-84）：决定实景底图铺哪里；不设置则退化为离线示意
    void setGeoAnchor(double wgsLat, double wgsLon);
    // 设置底图：站点路网 + 圆心 + 半径
    void setScene(const ts::DirectedGraph* graph,
                  ts::NodeId center,
                  const QString& centerName,
                  double radiusMeters);
    // 设置要标注的设施（顺序与外部表格一致）
    void setPoints(const QVector<Point>& points);
    void clearAll();

    void setSatellite(bool on);  // true=卫星实景 false=平面矢量
    bool satellite() const { return satellite_; }

    void setHighlightIndex(int index);  // 与表格行联动高亮
    int highlightIndex() const { return highlight_; }

signals:
    void pointActivated(int index);  // 点击某个设施点位

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    QPointF toScreen(double wx, double wy) const;
    int hitTest(const QPointF& pos) const;
    static QColor colorFor(const QString& category);
    void updateTransform();
    void chooseZoom(double availHalf);
    void layoutModeButtons();
    void refreshModeButtons();

    // 实景底图
    void ensureTiles();
    void requestTile(const QString& layer, const QString& url, int z, int x, int y);
    void onTileReady(const QString& key, const QPixmap& pm);
    void evaluateTileState();
    void drawTiles(QPainter& p);
    void drawOfflineBase(QPainter& p, const QRectF& box);
    void drawNorthArrow(QPainter& p, const QRectF& box);

    const ts::DirectedGraph* graph_ = nullptr;
    ts::NodeId center_ = ts::kInvalidNode;
    QString centerName_;
    double radius_ = 600.0;

    QVector<Point> points_;
    QVector<QPointF> pointScreen_;  // 与 points_ 对齐，paint 时刷新

    int highlight_ = -1;
    int hover_ = -1;

    // 世界坐标 -> 屏幕坐标
    double scale_ = 1.0;         // 像素 / 米
    double halfExtent_ = 600.0;  // 当前视图半宽对应的米数（自适应）
    QPointF centerScreen_;
    double centerX_ = 0.0;
    double centerY_ = 0.0;

    // ---- 实景瓦片 ----
    QNetworkAccessManager* net_ = nullptr;
    QHash<QString, QPixmap> tiles_;  // key = layer_z_x_y
    QSet<QString> inflight_;         // 正在下载
    QSet<QString> counted_;          // 本轮已计数的瓦片
    QStringList requiredKeys_;       // 当前视野需要的瓦片（变化即换一轮）
    int tileTotal_ = 0;
    int tileOk_ = 0;
    int tileFailed_ = 0;
    bool tilesUsable_ = false;   // 已有足够瓦片，可以显示实景
    bool tilesFellBack_ = false; // 本轮全部失败，改画离线示意
    bool hasGeo_ = false;
    bool satellite_ = true;
    double gcjLat_ = 0.0;
    double gcjLon_ = 0.0;
    int zoom_ = 17;
    double mpp_ = 1.0;  // 米 / 像素（由 zoom_ 决定，保证瓦片 1:1 清晰）
    QPushButton* satBtn_ = nullptr;
    QPushButton* vecBtn_ = nullptr;
};

}  // namespace travel::ui
