// src/ui/app_settings.h
// 本机界面偏好：目前只管「启动体验」，后续的界面开关都加在这里。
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

    // 恢复本页默认（开屏 = 仅首次启动 + 清掉已播标记）；不动账号与登录令牌
    static void resetStartupPreferences();
};

}  // namespace travel::ui
