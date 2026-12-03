// src/ui/app_theme.h
// 全局统一视觉主题（现代通透浅色画布 + 精致阴影卡片 + 清晰箭头控件 + 分段式胶囊标签）
#pragma once

#include <QColor>
#include <QDir>
#include <QGraphicsDropShadowEffect>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QString>
#include <QWidget>

namespace travel::ui {

// 生成高分抗锯齿下拉/微调箭头图标并写入临时目录，确保 QSS 下 100% 稳定渲染锐利矢量箭头
inline QString ensureChevronAsset(bool up) {
    const QString dirPath = QDir::tempPath() + QStringLiteral("/travel_system_ui_assets");
    QDir().mkpath(dirPath);
    const QString filePath = dirPath + (up ? QStringLiteral("/chevron_up_v1.png")
                                           : QStringLiteral("/chevron_down_v1.png"));
    QPixmap pm(24, 24);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(71, 85, 105), 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path;
    if (up) {
        path.moveTo(5.5, 15.0);
        path.lineTo(12.0, 8.5);
        path.lineTo(18.5, 15.0);
    } else {
        path.moveTo(5.5, 9.0);
        path.lineTo(12.0, 15.5);
        path.lineTo(18.5, 9.0);
    }
    p.drawPath(path);
    p.end();
    pm.save(filePath, "PNG");
    return QDir::fromNativeSeparators(filePath);
}

inline void applyCardShadow(QWidget* w, int blur = 18, int offsetY = 4, int alpha = 18) {
    if (!w) return;
    auto* eff = new QGraphicsDropShadowEffect(w);
    eff->setBlurRadius(blur);
    eff->setOffset(0, offsetY);
    eff->setColor(QColor(15, 23, 42, alpha));
    w->setGraphicsEffect(eff);
}

inline QString globalStyleSheet() {
    const QString downIcon = ensureChevronAsset(false);
    const QString upIcon = ensureChevronAsset(true);
    QString qss = QStringLiteral(R"(
        QMainWindow, QDialog {
            background-color: #f4f7fb;
            color: #0f172a;
        }
        QWidget {
            font-family: "Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI", sans-serif;
            font-size: 13px;
            color: #1e293b;
        }
        QLabel {
            background: transparent;
            color: #1e293b;
        }

        /* 现代轻盈卡片式分组框 */
        QGroupBox {
            font-weight: 700;
            font-size: 13px;
            color: #0f172a;
            background-color: #ffffff;
            border: 1px solid #e2e8f0;
            border-radius: 12px;
            margin-top: 14px;
            padding: 16px 14px 14px 14px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            subcontrol-position: top left;
            left: 14px;
            padding: 2px 10px;
            color: #1d4ed8;
            background-color: #eff6ff;
            border: 1px solid #dbeafe;
            border-radius: 6px;
        }

        /* 按钮体系：渐变主色按钮 + 白色轻质次要按钮 + 强调色 */
        QPushButton {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                                        stop:0 #2563eb, stop:1 #1d4ed8);
            color: #ffffff;
            border: none;
            border-radius: 8px;
            padding: 8px 16px;
            font-weight: 600;
            min-height: 18px;
        }
        QPushButton:hover {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                                        stop:0 #3b82f6, stop:1 #2563eb);
        }
        QPushButton:pressed {
            background: #1e40af;
        }
        QPushButton:disabled {
            background: #cbd5e1;
            color: #64748b;
        }
        QPushButton[role="secondary"] {
            background: #ffffff;
            color: #334155;
            border: 1px solid #cbd5e1;
        }
        QPushButton[role="secondary"]:hover {
            background: #f8fafc;
            color: #1d4ed8;
            border: 1px solid #93c5fd;
        }
        QPushButton[role="secondary"]:pressed {
            background: #eff6ff;
        }
        QPushButton[role="accent"] {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                                        stop:0 #10b981, stop:1 #059669);
            color: #ffffff;
        }
        QPushButton[role="accent"]:hover {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                                        stop:0 #34d399, stop:1 #10b981);
        }
        QPushButton[role="purple"] {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                                        stop:0 #8b5cf6, stop:1 #6d28d9);
            color: #ffffff;
        }
        QPushButton[role="purple"]:hover {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                                        stop:0 #a78bfa, stop:1 #7c3aed);
        }

        /* 输入与选择控件（含清晰纯 CSS 下拉/微调箭头） */
        QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QTextEdit, QPlainTextEdit, QTextBrowser {
            background-color: #ffffff;
            color: #0f172a;
            border: 1px solid #cbd5e1;
            border-radius: 8px;
            padding: 6px 10px;
            selection-background-color: #bfdbfe;
            selection-color: #0f172a;
        }
        QLineEdit:hover, QComboBox:hover, QSpinBox:hover, QDoubleSpinBox:hover {
            border: 1px solid #94a3b8;
        }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus,
        QTextEdit:focus, QPlainTextEdit:focus {
            border: 1.5px solid #2563eb;
            background-color: #ffffff;
        }
        QComboBox {
            padding-right: 28px;
        }
        QComboBox::drop-down {
            subcontrol-origin: padding;
            subcontrol-position: top right;
            width: 26px;
            border-left: 1px solid #e2e8f0;
            border-top-right-radius: 7px;
            border-bottom-right-radius: 7px;
            background: #f8fafc;
        }
        QComboBox::drop-down:hover {
            background: #eff6ff;
        }
        QComboBox QAbstractItemView {
            background-color: #ffffff;
            color: #0f172a;
            border: 1px solid #cbd5e1;
            border-radius: 8px;
            selection-background-color: #eff6ff;
            selection-color: #1d4ed8;
            padding: 4px;
            outline: none;
        }
        QSpinBox, QDoubleSpinBox {
            padding-right: 26px;
        }
        QSpinBox::up-button, QDoubleSpinBox::up-button {
            subcontrol-origin: border;
            subcontrol-position: top right;
            width: 22px;
            border-left: 1px solid #e2e8f0;
            border-bottom: 1px solid #e2e8f0;
            border-top-right-radius: 7px;
            background: #f8fafc;
        }
        QSpinBox::down-button, QDoubleSpinBox::down-button {
            subcontrol-origin: border;
            subcontrol-position: bottom right;
            width: 22px;
            border-left: 1px solid #e2e8f0;
            border-bottom-right-radius: 7px;
            background: #f8fafc;
        }
        QSpinBox::up-button:hover, QSpinBox::down-button:hover,
        QDoubleSpinBox::up-button:hover, QDoubleSpinBox::down-button:hover {
            background: #eff6ff;
        }

        /* 进度条 */
        QProgressBar {
            background-color: #e2e8f0;
            border: none;
            border-radius: 6px;
            height: 10px;
            text-align: center;
            color: #0f172a;
            font-size: 11px;
        }
        QProgressBar::chunk {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                                        stop:0 #2563eb, stop:1 #06b6d4);
            border-radius: 6px;
        }

        /* 滑块 */
        QSlider::groove:horizontal {
            height: 6px;
            background: #e2e8f0;
            border-radius: 3px;
        }
        QSlider::sub-page:horizontal {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                                        stop:0 #2563eb, stop:1 #38bdf8);
            border-radius: 3px;
        }
        QSlider::handle:horizontal {
            background: #ffffff;
            border: 2.5px solid #2563eb;
            width: 16px;
            height: 16px;
            margin: -6px 0;
            border-radius: 9px;
        }
        QSlider::handle:horizontal:hover {
            background: #eff6ff;
            border-color: #1d4ed8;
        }

        /* 表格与列表 */
        QTableWidget, QListWidget {
            background-color: #ffffff;
            color: #1e293b;
            border: 1px solid #e2e8f0;
            border-radius: 10px;
            gridline-color: #f1f5f9;
            alternate-background-color: #fafcff;
            outline: none;
        }
        QTableWidget::item, QListWidget::item {
            padding: 7px 10px;
            color: #1e293b;
        }
        QTableWidget::item:hover, QListWidget::item:hover {
            background-color: #f8fafc;
        }
        QTableWidget::item:selected, QListWidget::item:selected {
            background-color: #eff6ff;
            color: #1d4ed8;
            font-weight: 600;
        }
        QHeaderView::section {
            background-color: #f8fafc;
            color: #475569;
            font-weight: 700;
            font-size: 12px;
            padding: 9px 10px;
            border: none;
            border-bottom: 2px solid #e2e8f0;
        }

        /* 现代胶囊式分段标签页 */
        QTabWidget::pane {
            border: 1px solid #e2e8f0;
            background-color: #ffffff;
            border-radius: 12px;
            top: 4px;
            padding: 4px;
        }
        QTabBar::tab {
            background-color: #e8eef6;
            color: #475569;
            padding: 9px 20px;
            margin-right: 8px;
            margin-bottom: 4px;
            border-radius: 9px;
            font-weight: 600;
        }
        QTabBar::tab:hover {
            background-color: #dbeafe;
            color: #1e40af;
        }
        QTabBar::tab:selected {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                                        stop:0 #2563eb, stop:1 #3b82f6);
            color: #ffffff;
        }

        /* 分隔条与细腻滚动条 */
        QSplitter::handle {
            background-color: #e2e8f0;
            width: 2px;
            height: 2px;
        }
        QScrollArea {
            background: transparent;
            border: none;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 8px;
            margin: 2px;
        }
        QScrollBar::handle:vertical {
            background: #cbd5e1;
            border-radius: 4px;
            min-height: 28px;
        }
        QScrollBar::handle:vertical:hover {
            background: #94a3b8;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
            height: 0px;
            width: 0px;
        }
        QScrollBar:horizontal {
            background: transparent;
            height: 8px;
            margin: 2px;
        }
        QScrollBar::handle:horizontal {
            background: #cbd5e1;
            border-radius: 4px;
            min-width: 28px;
        }
        QCheckBox {
            spacing: 7px;
            color: #334155;
            font-weight: 500;
        }
        QStatusBar {
            background: #ffffff;
            color: #475569;
            border-top: 1px solid #e2e8f0;
        }
    )");
    qss += QStringLiteral(
               "QComboBox::down-arrow { image: url(\"%1\"); width: 12px; height: 12px; }"
               "QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(\"%2\"); width: 10px; height: 10px; }"
               "QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(\"%1\"); width: 10px; height: 10px; }")
               .arg(downIcon, upIcon);
    return qss;
}

}  // namespace travel::ui
