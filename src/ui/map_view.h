// src/ui/map_view.h
// 矢量地图视图：绘制路网、建筑与设施、路径高亮、拥挤度着色
#pragma once

#include <QColor>
#include <QGraphicsView>
#include <QList>
#include <QString>

#include "services/route_service.h"

class QGraphicsScene;

class MapView : public QGraphicsView {
    Q_OBJECT

public:
    explicit MapView(QWidget* parent = nullptr);

    void setService(const ts::RouteService* service);
    void rebuild();                       // 站点切换后重建场景
    void updateCongestion(double clockSeconds);  // 时间轴变化后重着色
    void showSinglePath(const ts::ArrayList<ts::NodeId>& path);
    void showRoundTripPath(const ts::ArrayList<ts::NodeId>& path);
    void clearOverlay();
    void setStart(ts::NodeId node);
    void setTargets(const ts::ArrayList<ts::NodeId>& targets);
    ts::NodeId start() const { return start_; }
    const ts::ArrayList<ts::NodeId>& targets() const { return targets_; }
    void fitAll();
    void zoomIn();
    void zoomOut();
    void setFacilityLabelsVisible(bool visible);

signals:
    void nodeClicked(int nodeId);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void drawBackdrop();
    void drawRoads();
    void drawNodes();
    void drawSelection();
    void drawRouteRibbon(const ts::ArrayList<ts::NodeId>& path,
                         const QColor& coreColor,
                         const QColor& haloColor);
    QColor roadColor(double congestion) const;

    const ts::RouteService* service_ = nullptr;
    QGraphicsScene* scene_ = nullptr;
    QList<QGraphicsItem*> selectionItems_;
    QList<QGraphicsItem*> pathItems_;
    QList<QGraphicsItem*> roadItems_;  // 下标与 edgeId 一致
    ts::NodeId start_ = ts::kInvalidNode;
    ts::ArrayList<ts::NodeId> targets_;
    double clock_ = 8 * 3600.0;
    double minX_ = 0.0;
    double minY_ = 0.0;
    double maxX_ = 1.0;
    double maxY_ = 1.0;
    bool needsFit_ = true;  // 场景重建后等待首次合适尺寸再做自适应
    bool showFacilityLabels_ = false;
};
