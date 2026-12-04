// src/ui/nearby_map_widget.h
// 周边设施小地图：把「以某点为圆心、半径 R 米内的可达设施」画成一张示意地图
//
// 不自带任何地图瓦片：直接复用当前站点的真实路网（节点坐标 + 有向边）绘制街道骨架，
// 再叠加半径圈与设施点位，用于解释「路网距离 / 直线距离 / 方位关系」。
#pragma once

#include <QColor>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>

#include "ds/directed_graph.h"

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

    // 设置底图：站点路网 + 圆心 + 半径
    void setScene(const ts::DirectedGraph* graph,
                  ts::NodeId center,
                  const QString& centerName,
                  double radiusMeters);
    // 设置要标注的设施（顺序与外部表格一致）
    void setPoints(const QVector<Point>& points);
    void clearAll();

    void setHighlightIndex(int index);  // 与表格行联动高亮
    int highlightIndex() const { return highlight_; }

signals:
    void pointActivated(int index);  // 点击某个设施点位

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QPointF toScreen(double wx, double wy) const;
    int hitTest(const QPointF& pos) const;
    static QColor colorFor(const QString& category);
    void updateTransform();

    const ts::DirectedGraph* graph_ = nullptr;
    ts::NodeId center_ = ts::kInvalidNode;
    QString centerName_;
    double radius_ = 600.0;

    QVector<Point> points_;
    QVector<QPointF> pointScreen_;  // 与 points_ 对齐，paint 时刷新

    int highlight_ = -1;
    int hover_ = -1;

    // 世界坐标 -> 屏幕坐标
    double scale_ = 1.0;      // 像素 / 米
    double halfExtent_ = 600.0;  // 当前视图半宽对应的米数（自适应）
    QPointF centerScreen_;
    double centerX_ = 0.0;
    double centerY_ = 0.0;
};

}  // namespace travel::ui
