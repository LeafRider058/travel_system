// src/ui/app_settings.cpp
#include "app_settings.h"

#include <QDateTime>
#include <QSettings>

namespace travel::ui {

namespace {

// 与 UserSession 用同一组 org/app：本机只留一份配置，清理时不用记两处。
// QSettings 是 QObject（不可拷贝），所以每个函数就地构造，不做「返回 QSettings」的包装。
constexpr const char* kSettingsOrg = "TravelAI";
constexpr const char* kSettingsApp = "ZhiYou";

constexpr const char* kSplashModeKey = "app/splash/mode";
constexpr const char* kSplashShownAtKey = "app/splash/shownAt";

QString modeKey(AppSettings::SplashMode mode) {
    switch (mode) {
        case AppSettings::SplashMode::kAlways:
            return QStringLiteral("always");
        case AppSettings::SplashMode::kNever:
            return QStringLiteral("never");
        case AppSettings::SplashMode::kFirstRun:
        default:
            return QStringLiteral("first");
    }
}

}  // namespace

AppSettings::SplashMode AppSettings::splashMode() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    const QString value = store.value(QString::fromUtf8(kSplashModeKey)).toString();
    if (value == QStringLiteral("always")) return SplashMode::kAlways;
    if (value == QStringLiteral("never")) return SplashMode::kNever;
    return SplashMode::kFirstRun;  // 未设置 / 写坏都回到默认
}

void AppSettings::setSplashMode(SplashMode mode) {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    store.setValue(QString::fromUtf8(kSplashModeKey), modeKey(mode));
    store.sync();
}

QString AppSettings::splashModeName(SplashMode mode) {
    switch (mode) {
        case SplashMode::kAlways:
            return QStringLiteral("每次启动都播放");
        case SplashMode::kNever:
            return QStringLiteral("不播放，直接进入界面");
        case SplashMode::kFirstRun:
        default:
            return QStringLiteral("仅首次启动播放");
    }
}

bool AppSettings::splashShown() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    return !store.value(QString::fromUtf8(kSplashShownAtKey)).toString().isEmpty();
}

QString AppSettings::lastSplashText() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    const QString raw = store.value(QString::fromUtf8(kSplashShownAtKey)).toString();
    if (raw.isEmpty()) return QString();
    const QDateTime at = QDateTime::fromString(raw, Qt::ISODate);
    if (!at.isValid()) return QString();
    return at.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

void AppSettings::noteSplashCompleted() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    store.setValue(QString::fromUtf8(kSplashShownAtKey),
                   QDateTime::currentDateTime().toString(Qt::ISODate));
    store.sync();
}

void AppSettings::resetSplashFirstRun() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    store.remove(QString::fromUtf8(kSplashShownAtKey));
    store.sync();
}

bool AppSettings::shouldPlaySplash() {
    switch (splashMode()) {
        case SplashMode::kNever:
            return false;
        case SplashMode::kAlways:
            return true;
        case SplashMode::kFirstRun:
        default:
            return !splashShown();
    }
}

void AppSettings::resetStartupPreferences() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    store.remove(QString::fromUtf8(kSplashModeKey));
    store.remove(QString::fromUtf8(kSplashShownAtKey));
    store.sync();
}

}  // namespace travel::ui
