// src/ui/unified_app_window.h
// 全局一体化主窗口：左侧现代导航栏 + 首页概览 + 旅游前/中/后三大子系统无缝切换
#pragma once

#include <QList>
#include <QMainWindow>
#include <QPushButton>
#include <QStackedWidget>

class MainWindow;

namespace travel::ui {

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
                               int targetPageIndex,
                               bool triggerRouteDemo = false);
    void updateNavSelection(int index);

    QStackedWidget* stack_ = nullptr;
    QList<QPushButton*> navButtons_;

    MemberBMainWindow* recommendPage_ = nullptr;
    MainWindow* routePage_ = nullptr;
    DiaryMainWindow* diaryPage_ = nullptr;
};

}  // namespace travel::ui
