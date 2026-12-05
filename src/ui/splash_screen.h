// src/ui/splash_screen.h
// 开屏动画：AI 智算路网（无边框顶层窗口，全自绘，不依赖任何图片资源）
//
// 设计稿见仓库根目录 splash_preview.html，本文件是它的 Qt 实现：
//   扫描波自西向东点亮城市节点 → AI 铺出两条备选路线 → 收束成一条主干线
//   → 光标沿线抵达 → 上移淡出，露出登录页。
//
// 为什么用 QPainter 全自绘而不是 QPropertyAnimation 驱动一堆子控件：
//   ① 时间轴只有一条（0–2.84 s），几十个元素的延迟各不相同，自绘时用一个 t 就能
//      精确复刻每个元素的出现时刻，不用维护几十个动画对象与它们的生命周期；
//   ② 开屏期间主窗口正在构造（载入 471 条景点、建索引），主线程会短暂阻塞，
//      自绘每帧只依赖 t，卡顿后时间轴继续走，不会出现控件动画彼此错位。
#pragma once

#include <QElapsedTimer>
#include <QPixmap>
#include <QPolygonF>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

class QTimer;

namespace travel::ui {

class SplashScreen : public QWidget {
    Q_OBJECT

public:
    explicit SplashScreen(QWidget* parent = nullptr);

    // 播放到退出动画结束再返回（内部跑一个局部事件循环，不阻塞绘制）。
    // onRevealBeforeFade 在开始淡出的那一刻调用一次：用来提前 show 主窗口，
    // 否则开屏淡到透明时会先露出一帧桌面。
    void run(const std::function<void()>& onRevealBeforeFade = {});

    // 验收辅助：播放到 ms 毫秒时把当前画面存成 PNG 并结束
    void captureAt(int ms, const QString& path);

    // Esc / 单击：直接进入退出段
    void skip();

signals:
    void finished();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    struct Star {
        double x = 0;
        double y = 0;
        double r = 1;
        double phase = 0;
        double period = 2.6;
    };

    void tick();
    void finishPlayback();
    void buildBackground();
    void paintScene(QPainter& painter, double t);

    QTimer* timer_ = nullptr;
    QElapsedTimer clock_;
    double t_ = 0.0;          // 时间轴（ms，设计为 0–2840）
    bool running_ = false;
    bool revealed_ = false;
    int captureMs_ = -1;
    QString capturePath_;
    std::function<void()> onReveal_;

    QPixmap background_;      // 渐变 + 光晕 + 网格（一次性渲染，逐帧只做贴图）
    double backgroundDpr_ = 1.0;
    QVector<Star> stars_;
};

}  // namespace travel::ui
