// src/ui/emoji_picker.h
// 轻量级常用表情选择器（评论区 & 私信对话共用）。
#pragma once

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QGuiApplication>
#include <functional>

#include "theme.h"

namespace travel::ui {

inline QPushButton* createEmojiPickerButtonCallback(std::function<void(const QString&)> onInsert,
                                                    QWidget* parent,
                                                    int heightPx = 34) {
    auto* btn = new QPushButton(QStringLiteral("😊"), parent);
    btn->setToolTip(QStringLiteral("插入常用表情"));
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFixedSize(heightPx + 4, heightPx);
    ThemeManager::instance().setSheet(
        btn, QStringLiteral(
                 "QPushButton { background:#F8FAFC; border:1px solid #CBD5E1; border-radius:9px; "
                 "font-size:16px; padding:0px; }"
                 "QPushButton:hover { background:#EFF6FF; border-color:#60A5FA; }"
                 "QPushButton:disabled { background:#F1F5F9; color:#94A3B8; border-color:#E2E8F0; }"));

    QObject::connect(btn, &QPushButton::clicked, btn, [btn, onInsert]() {
        auto* popup = new QFrame(btn->window(), Qt::Popup | Qt::FramelessWindowHint);
        popup->setAttribute(Qt::WA_DeleteOnClose, true);
        popup->setObjectName(QStringLiteral("EmojiPickerPopup"));
        ThemeManager::instance().setSheet(
            popup, QStringLiteral(
                       "QFrame#EmojiPickerPopup { background:#FFFFFF; border:1px solid #CBD5E1; "
                       "border-radius:12px; }"));

        auto* root = new QVBoxLayout(popup);
        root->setContentsMargins(10, 8, 10, 10);
        root->setSpacing(6);

        struct Category {
            const char* label;
            QStringList emojis;
        };
        const QList<Category> cats = {
            {"常用表情",
             {QStringLiteral("😀"), QStringLiteral("😄"), QStringLiteral("😁"), QStringLiteral("😂"),
              QStringLiteral("🤣"), QStringLiteral("😊"), QStringLiteral("😍"), QStringLiteral("🥰"),
              QStringLiteral("😎"), QStringLiteral("🥳"), QStringLiteral("🤩"), QStringLiteral("🤔"),
              QStringLiteral("😅"), QStringLiteral("🥹"), QStringLiteral("😭"), QStringLiteral("😱"),
              QStringLiteral("😤"), QStringLiteral("😴"), QStringLiteral("🤗"), QStringLiteral("🤭"),
              QStringLiteral("😉"), QStringLiteral("😋"), QStringLiteral("🫠"), QStringLiteral("🫡")}},
            {"互动点赞",
             {QStringLiteral("👍"), QStringLiteral("👎"), QStringLiteral("👏"), QStringLiteral("🙌"),
              QStringLiteral("🤝"), QStringLiteral("🙏"), QStringLiteral("❤️"), QStringLiteral("🔥"),
              QStringLiteral("✨"), QStringLiteral("🎉"), QStringLiteral("🌟"), QStringLiteral("💯"),
              QStringLiteral("💪"), QStringLiteral("👌"), QStringLiteral("✌️"), QStringLiteral("🫶")}},
            {"旅行打卡",
             {QStringLiteral("✈️"), QStringLiteral("🚄"), QStringLiteral("🏔️"), QStringLiteral("🏖️"),
              QStringLiteral("🌅"), QStringLiteral("🏯"), QStringLiteral("🌸"), QStringLiteral("🍁"),
              QStringLiteral("⛄"), QStringLiteral("📸"), QStringLiteral("🍜"), QStringLiteral("🧭"),
              QStringLiteral("⛺"), QStringLiteral("🎡"), QStringLiteral("🌊"), QStringLiteral("🧳")}},
        };

        auto* tabRow = new QHBoxLayout();
        tabRow->setSpacing(4);
        auto* stack = new QStackedWidget(popup);
        QList<QPushButton*> tabBtns;

        const QString tabStyle = QStringLiteral(
            "QPushButton { background:#F1F5F9; color:#475569; border:none; border-radius:7px; "
            "padding:4px 10px; font-size:11.5px; font-weight:600; }"
            "QPushButton:hover { background:#E2E8F0; color:#0F172A; }"
            "QPushButton:checked { background:#2563EB; color:#FFFFFF; }");
        const QString cellStyle = QStringLiteral(
            "QPushButton { background:transparent; border:1px solid transparent; border-radius:7px; "
            "font-size:18px; padding:0px; }"
            "QPushButton:hover { background:#EFF6FF; border-color:#BFDBFE; }");

        for (int idx = 0; idx < cats.size(); ++idx) {
            auto* tb = new QPushButton(QString::fromUtf8(cats[idx].label), popup);
            tb->setCheckable(true);
            tb->setChecked(idx == 0);
            tb->setCursor(Qt::PointingHandCursor);
            ThemeManager::instance().setSheet(tb, tabStyle);
            tabRow->addWidget(tb);
            tabBtns.push_back(tb);

            auto* page = new QWidget(stack);
            auto* grid = new QGridLayout(page);
            grid->setContentsMargins(0, 2, 0, 0);
            grid->setSpacing(3);
            const auto& list = cats[idx].emojis;
            for (int i = 0; i < list.size(); ++i) {
                const QString em = list[i];
                auto* eBtn = new QPushButton(em, page);
                eBtn->setFixedSize(34, 34);
                eBtn->setCursor(Qt::PointingHandCursor);
                ThemeManager::instance().setSheet(eBtn, cellStyle);
                QObject::connect(eBtn, &QPushButton::clicked, popup, [onInsert, popup, em]() {
                    if (onInsert) onInsert(em);
                    popup->close();
                });
                grid->addWidget(eBtn, i / 8, i % 8);
            }
            stack->addWidget(page);
        }
        tabRow->addStretch(1);

        for (int idx = 0; idx < tabBtns.size(); ++idx) {
            QObject::connect(tabBtns[idx], &QPushButton::clicked, popup, [idx, tabBtns, stack]() {
                for (int j = 0; j < tabBtns.size(); ++j) {
                    tabBtns[j]->setChecked(j == idx);
                }
                stack->setCurrentIndex(idx);
            });
        }

        root->addLayout(tabRow);
        root->addWidget(stack);
        popup->adjustSize();

        const QPoint btnGlobal = btn->mapToGlobal(QPoint(0, 0));
        QPoint pos(btnGlobal.x(), btnGlobal.y() - popup->height() - 6);
        if (QScreen* scr = QGuiApplication::screenAt(btnGlobal)) {
            const QRect avail = scr->availableGeometry();
            if (pos.y() < avail.top() + 8) {
                pos.setY(btnGlobal.y() + btn->height() + 6);
            }
            if (pos.x() + popup->width() > avail.right() - 8) {
                pos.setX(avail.right() - popup->width() - 8);
            }
            if (pos.x() < avail.left() + 8) {
                pos.setX(avail.left() + 8);
            }
        }
        popup->move(pos);
        popup->show();
    });

    return btn;
}

inline QPushButton* createEmojiPickerButton(QLineEdit* targetInput, QWidget* parent,
                                            int heightPx = 34) {
    QPointer<QLineEdit> safeInput(targetInput);
    return createEmojiPickerButtonCallback(
        [safeInput](const QString& em) {
            if (safeInput && safeInput->isEnabled()) {
                safeInput->insert(em);
                safeInput->setFocus();
            }
        },
        parent, heightPx);
}

inline QPushButton* createEmojiPickerButton(QPlainTextEdit* targetInput, QWidget* parent,
                                            int heightPx = 34) {
    QPointer<QPlainTextEdit> safeInput(targetInput);
    return createEmojiPickerButtonCallback(
        [safeInput](const QString& em) {
            if (safeInput && safeInput->isEnabled()) {
                safeInput->insertPlainText(em);
                safeInput->setFocus();
            }
        },
        parent, heightPx);
}

}  // namespace travel::ui
