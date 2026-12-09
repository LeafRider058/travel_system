// src/ui/app_settings.h
// 本机界面偏好：启动体验（开屏）与界面缩放。后续的界面开关都加在这里。
//
// 为什么独立成一个模块而不是塞进 UserSession：
//   ① 开屏动画发生在登录页之前，那时还没有「当前用户」，偏好必须能脱离账号读取；
//   ② 这些选择描述的是「这台机器」（大屏演示机想每次都播、自己的笔记本只想看一次），
//      不是某个账号的属性，跟着账号走反而会在换人登录时互相覆盖；
//   ③ main.cpp 要在构造任何窗口之前就知道播不播，静态接口调用起来最直接。
//
// 存储用 QSettings（org/app 与 UserSession 一致：TravelAI / ZhiYou），
// 键统一挂在 app/ 前缀下，恢复默认时整组删除即可，不会碰到登录令牌。
#pragma once

#include <QString>

namespace travel::ui {

class AppSettings {
public:
    // 启动时开屏动画的策略
    enum class SplashMode {
        kFirstRun = 0,  // 默认：本机第一次启动播一次，之后直接进界面
        kAlways = 1,    // 每次启动都播（演示 / 验收用）
        kNever = 2,     // 从不播放
    };

    static SplashMode splashMode();
    static void setSplashMode(SplashMode mode);
    static QString splashModeName(SplashMode mode);  // 下拉框文案

    // 「本机已经完整播放过」的标记（空 = 从未播放）
    static bool splashShown();
    static QString lastSplashText();  // 2026-12-05 16:20；空串表示从未播放

    // 正常播放（含用户按 Esc / 单击跳过）结束后调用，记录已播时间。
    // 预览开屏不调用：预览不应该消耗「首次启动」的机会。
    static void noteSplashCompleted();

    // 清掉已播标记：下次启动重新按「首次」处理
    static void resetSplashFirstRun();

    // 只按用户偏好判定；命令行 --splash / --no-splash 的优先级在 main.cpp 处理
    static bool shouldPlaySplash();

    // ---- 界面缩放 ----
    // 为什么用环境变量 QT_SCALE_FACTOR 而不是 QApplication::setFont：
    //   界面的字号绝大多数写在 QSS 里（font-size:12.5px），改全局 QFont 只影响
    //   没显式设字号的那部分控件，缩放会「一半生效一半不生效」。QT_SCALE_FACTOR
    //   是整窗等比缩放，px 与图标、间距一起变，视觉上才是一致的大小。
    //   代价是它只能由 Qt 在 QApplication 构造时读取 → 改完必须重启才生效，
    //   所以设置页配了「立即重启」按钮，并在提示里写明。
    enum class UiScale {
        kCompact = 0,  // 90%
        kNormal = 1,   // 100%（默认）
        kComfort = 2,  // 110%
    };

    static UiScale uiScale();
    static void setUiScale(UiScale scale);
    static QString uiScaleName(UiScale scale);  // 下拉框文案
    static double uiScaleFactor(UiScale scale);
    static double uiScaleFactor();  // 当前偏好对应的倍率

    // 必须在构造 QApplication 之前调用一次：把倍率写进 QT_SCALE_FACTOR。
    // 外部已经显式设了 QT_SCALE_FACTOR（CI / 调试脚本）时不覆盖。
    static void applyUiScaleEnvironment();

    // ---- 外观：主题 ----
    // 为什么放在「本机偏好」而不是账号里：主题是这台机器的屏幕舒适度问题，
    // 换个人登录不该被改掉；而且「跟随系统」这种选项本身就只跟本机有关。
    // 存 "light" / "dark" / "system" 三个字符串而不是数字：
    // 万一以后加一档，旧的配置文件也不会因为枚举错位而读出别的东西。
    enum class ThemeMode {
        kLight = 0,  // 浅色
        kDark = 1,   // 深色
        kSystem = 2, // 跟随系统
    };

    static ThemeMode themeMode();
    static void setThemeMode(ThemeMode mode);
    static QString themeModeName(ThemeMode mode);  // 下拉框文案

    // ---- 外观：界面动效 ----
    // 页面切换 / 弹窗 / 按钮反馈 / 列表载入 / 面板展开的过渡动画（默认开启）。
    // 关闭后所有动效退化为“直接到最终状态”，供低配机器 / 投影演示 / 前庭敏感用户使用。
    static bool motionEnabled();
    static void setMotionEnabled(bool on);

    // 恢复本页默认（开屏 = 仅首次启动 + 清掉已播标记，界面缩放 = 100%，
    // 主题 = 跟随系统）；不动账号与登录令牌
    static void resetStartupPreferences();
};

}  // namespace travel::ui
