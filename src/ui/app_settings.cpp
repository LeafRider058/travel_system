// src/ui/app_settings.cpp
#include "app_settings.h"

#include <QByteArray>
#include <QDateTime>
#include <QSettings>
#include <QtGlobal>

namespace travel::ui {

namespace {

// 与 UserSession 用同一组 org/app：本机只留一份配置，清理时不用记两处。
// QSettings 是 QObject（不可拷贝），所以每个函数就地构造，不做「返回 QSettings」的包装。
constexpr const char* kSettingsOrg = "TravelAI";
constexpr const char* kSettingsApp = "ZhiYou";

constexpr const char* kSplashModeKey = "app/splash/mode";
constexpr const char* kSplashShownAtKey = "app/splash/shownAt";
constexpr const char* kUiScaleKey = "app/ui/scale";
constexpr const char* kThemeModeKey = "app/ui/theme";
constexpr const char* kMotionKey = "app/ui/motion";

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

QString themeKey(AppSettings::ThemeMode mode) {
    switch (mode) {
        case AppSettings::ThemeMode::kDark:
            return QStringLiteral("dark");
        case AppSettings::ThemeMode::kSystem:
            return QStringLiteral("system");
        case AppSettings::ThemeMode::kLight:
        default:
            return QStringLiteral("light");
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
    store.remove(QString::fromUtf8(kUiScaleKey));
    store.remove(QString::fromUtf8(kThemeModeKey));
    store.remove(QString::fromUtf8(kMotionKey));
    store.sync();
}

// ---------------------------------------------------------------------------
// 外观：界面动效
// ---------------------------------------------------------------------------
bool AppSettings::motionEnabled() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    return store.value(QString::fromUtf8(kMotionKey), true).toBool();
}

void AppSettings::setMotionEnabled(bool on) {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    store.setValue(QString::fromUtf8(kMotionKey), on);
    store.sync();
}

// ---------------------------------------------------------------------------
// 外观：主题
// ---------------------------------------------------------------------------
AppSettings::ThemeMode AppSettings::themeMode() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    const QString value = store.value(QString::fromUtf8(kThemeModeKey)).toString();
    if (value == QStringLiteral("dark")) return ThemeMode::kDark;
    if (value == QStringLiteral("system")) return ThemeMode::kSystem;
    return ThemeMode::kLight;  // 未设置 / 写坏都回到浅色
}

void AppSettings::setThemeMode(ThemeMode mode) {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    store.setValue(QString::fromUtf8(kThemeModeKey), themeKey(mode));
    store.sync();
}

QString AppSettings::themeModeName(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::kDark:
            return QStringLiteral("深色");
        case ThemeMode::kSystem:
            return QStringLiteral("跟随系统");
        case ThemeMode::kLight:
        default:
            return QStringLiteral("浅色");
    }
}

// ---------------------------------------------------------------------------
// 界面缩放
// ---------------------------------------------------------------------------
AppSettings::UiScale AppSettings::uiScale() {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    // 存的是 "90" / "100" / "110"，不是枚举序号：以后加 125% 也不会挤掉已经存下的值
    const QString raw = store.value(QString::fromUtf8(kUiScaleKey)).toString().trimmed();
    if (raw == QStringLiteral("90")) return UiScale::kCompact;
    if (raw == QStringLiteral("110")) return UiScale::kComfort;
    return UiScale::kNormal;  // 未设置 / 写坏都回到 100%
}

void AppSettings::setUiScale(UiScale scale) {
    QSettings store(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    store.setValue(QString::fromUtf8(kUiScaleKey),
                   QString::number(static_cast<int>(uiScaleFactor(scale) * 100.0)));
    store.sync();
}

double AppSettings::uiScaleFactor(UiScale scale) {
    switch (scale) {
        case UiScale::kCompact:
            return 0.9;
        case UiScale::kComfort:
            return 1.1;
        case UiScale::kNormal:
        default:
            return 1.0;
    }
}

double AppSettings::uiScaleFactor() {
    return uiScaleFactor(uiScale());
}

QString AppSettings::uiScaleName(UiScale scale) {
    switch (scale) {
        case UiScale::kCompact:
            return QStringLiteral("90% · 紧凑");
        case UiScale::kComfort:
            return QStringLiteral("110% · 更大");
        case UiScale::kNormal:
        default:
            return QStringLiteral("100% · 默认");
    }
}

void AppSettings::applyUiScaleEnvironment() {
    const double factor = uiScaleFactor();
    if (qFuzzyCompare(factor, 1.0)) return;
    // 外部显式指定时让外部赢：验收脚本可能用 QT_SCALE_FACTOR 固定画面尺寸
    if (!qEnvironmentVariableIsEmpty("QT_SCALE_FACTOR")) return;
    // '%' 数字格式：1.1 → "1.10"，避免本地化小数点
    qputenv("QT_SCALE_FACTOR", QByteArray::number(factor, 'f', 2));
}

}  // namespace travel::ui
