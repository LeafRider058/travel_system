// src/ui/unified_app_window.h
// 全局一体化主窗口：左侧现代图标导航栏 + 首页概览 + 热门实景直达 + 旅游前/中/后三大子系统无缝切换
#pragma once

#include <QList>
#include <QMainWindow>
#include <QPushButton>
#include <QStackedWidget>

class MainWindow;

namespace travel::ui {

class AiChatWidget;
class DiaryMainWindow;
class MemberBMainWindow;

class UnifiedAppWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit UnifiedAppWindow(QWidget* parent = nullptr);

    void switchToPage(int index);

private:
    void setupUi();
    QWidget* createSidebar();
    QWidget* createHomePage();
    QWidget* createMetricCard(const QString& value,
                              const QString& title,
                              const QString& subtitle,
                              const QString& accentColor);
    QWidget* createJourneyCard(const QString& stepBadge,
                               const QString& title,
                               const QString& desc,
                               const QString& ctaText,
                               const QString& badgeBg,
                               const QString& badgeFg,
                               const QString& btnRole,
                               int targetPageIndex,
                               bool triggerRouteDemo = false);
    QWidget* createQuickSpotCard(const QString& name,
                                 const QString& city,
                                 const QString& tag,
                                 const QString& rating,
                                 const QString& accentColor,
                                 double wgsLat,
                                 double wgsLon,
                                 bool isCampus = false);
    void updateNavSelection(int index);

    QStackedWidget* stack_ = nullptr;
    QList<QPushButton*> navButtons_;

    MemberBMainWindow* recommendPage_ = nullptr;
    MainWindow* routePage_ = nullptr;
    DiaryMainWindow* diaryPage_ = nullptr;
    AiChatWidget* aiChatPage_ = nullptr;
};

}  // namespace travel::ui
