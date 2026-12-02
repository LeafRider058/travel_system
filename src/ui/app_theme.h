// src/ui/app_theme.h
// 全局统一视觉主题（现代浅色卡片 + 深海蓝侧边导航 + 清晰按钮层级）
#pragma once

#include <QString>

namespace travel::ui {

inline QString globalStyleSheet() {
    return QStringLiteral(R"(
        QMainWindow, QDialog {
            background-color: #f1f5f9;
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

        /* 卡片式分组框 */
        QGroupBox {
            font-weight: 600;
            font-size: 13px;
            color: #0f172a;
            background-color: #ffffff;
            border: 1px solid #e2e8f0;
            border-radius: 10px;
            margin-top: 12px;
            padding: 14px 12px 12px 12px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            subcontrol-position: top left;
            left: 14px;
            padding: 0 8px;
            color: #1e3a8a;
            background-color: #ffffff;
            border-radius: 4px;
        }

        /* 按钮体系：默认主色按钮 + role 属性区分次要/强调按钮 */
        QPushButton {
            background-color: #2563eb;
            color: #ffffff;
            border: none;
            border-radius: 7px;
            padding: 7px 15px;
            font-weight: 600;
            min-height: 18px;
        }
        QPushButton:hover {
            background-color: #1d4ed8;
        }
        QPushButton:pressed {
            background-color: #1e40af;
        }
        QPushButton:disabled {
            background-color: #cbd5e1;
            color: #64748b;
        }
        QPushButton[role="secondary"] {
            background-color: #f1f5f9;
            color: #334155;
            border: 1px solid #cbd5e1;
        }
        QPushButton[role="secondary"]:hover {
            background-color: #e2e8f0;
            color: #0f172a;
        }
        QPushButton[role="accent"] {
            background-color: #059669;
            color: #ffffff;
        }
        QPushButton[role="accent"]:hover {
            background-color: #047857;
        }
        QPushButton[role="purple"] {
            background-color: #7c3aed;
            color: #ffffff;
        }
        QPushButton[role="purple"]:hover {
            background-color: #6d28d9;
        }

        /* 输入控件 */
        QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QTextEdit, QPlainTextEdit, QTextBrowser {
            background-color: #ffffff;
            color: #0f172a;
            border: 1px solid #cbd5e1;
            border-radius: 7px;
            padding: 5px 10px;
            selection-background-color: #bfdbfe;
            selection-color: #0f172a;
        }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus,
        QTextEdit:focus, QPlainTextEdit:focus {
            border: 1.5px solid #2563eb;
        }
        QComboBox::drop-down {
            border: none;
            width: 24px;
        }
        QComboBox QAbstractItemView {
            background-color: #ffffff;
            color: #0f172a;
            border: 1px solid #cbd5e1;
            border-radius: 6px;
            selection-background-color: #dbeafe;
            selection-color: #1e3a8a;
            padding: 4px;
        }
        QSpinBox::up-button, QSpinBox::down-button,
        QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
            background: #f1f5f9;
            border: none;
            width: 18px;
        }

        /* 滑块 */
        QSlider::groove:horizontal {
            height: 6px;
            background: #e2e8f0;
            border-radius: 3px;
        }
        QSlider::sub-page:horizontal {
            background: #2563eb;
            border-radius: 3px;
        }
        QSlider::handle:horizontal {
            background: #ffffff;
            border: 2px solid #2563eb;
            width: 16px;
            height: 16px;
            margin: -6px 0;
            border-radius: 9px;
        }

        /* 表格与列表 */
        QTableWidget, QListWidget {
            background-color: #ffffff;
            color: #1e293b;
            border: 1px solid #e2e8f0;
            border-radius: 8px;
            gridline-color: #f1f5f9;
            alternate-background-color: #f8fafc;
            outline: none;
        }
        QTableWidget::item, QListWidget::item {
            padding: 6px 8px;
            color: #1e293b;
        }
        QTableWidget::item:selected, QListWidget::item:selected {
            background-color: #dbeafe;
            color: #1e3a8a;
            font-weight: 600;
        }
        QHeaderView::section {
            background-color: #f8fafc;
            color: #334155;
            font-weight: 700;
            padding: 8px 10px;
            border: none;
            border-bottom: 2px solid #e2e8f0;
        }

        /* 标签页 */
        QTabWidget::pane {
            border: 1px solid #e2e8f0;
            background-color: #f8fafc;
            border-radius: 10px;
            top: -1px;
        }
        QTabBar::tab {
            background-color: #e2e8f0;
            color: #475569;
            padding: 9px 18px;
            margin-right: 6px;
            border-top-left-radius: 8px;
            border-top-right-radius: 8px;
            font-weight: 600;
        }
        QTabBar::tab:hover {
            background-color: #cbd5e1;
            color: #0f172a;
        }
        QTabBar::tab:selected {
            background-color: #2563eb;
            color: #ffffff;
        }

        /* 分隔条与滚动条 */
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
            spacing: 6px;
            color: #334155;
        }
        QStatusBar {
            background: #ffffff;
            color: #475569;
            border-top: 1px solid #e2e8f0;
        }
    )");
}

}  // namespace travel::ui
