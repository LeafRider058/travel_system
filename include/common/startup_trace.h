// include/common/startup_trace.h
// 启动链路分段计时。
//
// 为什么需要它：220 个站点的程序化路网生成、用户表/日记载入、全局样式表折算
// 全都压在启动路径上，但此前没有任何测量——「启动有点慢」只能靠体感，
// 也无法判断该优化哪一段。
//
// 为什么不用 Qt：这个头文件会被 services/ 层（ts_core 目标，纯 C++ 不链 Qt）
// 和 ui/ 层同时引用，所以只能用标准库。
//
// 设计约束：
//   · 平时完全关闭，不做任何 IO，不给正常启动增加负担
//   · 需要时设环境变量 TRAVEL_TRACE_STARTUP=1，跑一次就能拿到每段毫秒数
//   · 只记「相对构建时的累计时间」，相邻差值即该段耗时
#pragma once

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace ts {

class StartupTrace {
public:
    static StartupTrace& instance() {
        static StartupTrace trace;
        return trace;
    }

    bool enabled() const { return enabled_; }

    void mark(const std::string& name) {
        if (!enabled_) return;
        marks_.push_back({name, elapsedMs()});
    }
    void mark(const char* name) {
        if (!enabled_ || name == nullptr) return;
        mark(std::string(name));
    }

    // 打到目前为止的全部里程碑。首次上屏时调用一次。
    void dump() { flush("startup"); }

    // 只打上次 dump 之后新增的里程碑。
    // 为什么需要：页面预热发生在首屏之后几百毫秒，那时启动报告早就打完了；
    // 若共用同一个 dumped_ 标记，预热耗时永远拿不到。分开阶段打，
    // 两段报告各看各的，互不干扰。
    void dumpStage(const char* stageName) { flush(stageName); }

private:
    using Clock = std::chrono::steady_clock;

    // cursor_ 之前的是上一阶段已经打过的，本次只打新增部分；
    // 首行的 prev 取「上一条已打里程碑的时间」，于是相邻两阶段能首尾相接地读。
    void flush(const char* stageName) {
        if (!enabled_ || cursor_ >= marks_.size()) return;
        std::fprintf(stderr, "\n=== %s trace ===\n", stageName != nullptr ? stageName : "startup");
        int prev = (cursor_ == 0) ? 0 : marks_[cursor_ - 1].second;
        for (size_t i = cursor_; i < marks_.size(); ++i) {
            const auto& m = marks_[i];
            std::fprintf(stderr, "  +%5d ms  (total %5d ms)  %s\n", m.second - prev, m.second,
                         m.first.c_str());
            prev = m.second;
        }
        std::fprintf(stderr, "  ---- total %d ms ----\n\n", prev);
        std::fflush(stderr);
        cursor_ = marks_.size();
    }

    StartupTrace() {
        const char* env = std::getenv("TRAVEL_TRACE_STARTUP");
        enabled_ = (env != nullptr && env[0] != '\0' && env[0] != '0');
        clock_ = Clock::now();
    }

    int elapsedMs() const {
        return static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - clock_).count());
    }

    Clock::time_point clock_{};
    std::vector<std::pair<std::string, int>> marks_;
    size_t cursor_ = 0;   // 已打印到的位置（见 flush）
    bool enabled_ = false;
};

inline void startupMark(const char* name) {
    StartupTrace::instance().mark(name);
}
inline void startupMark(const std::string& name) {
    StartupTrace::instance().mark(name);
}

}  // namespace ts
