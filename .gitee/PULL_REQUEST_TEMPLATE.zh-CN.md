### 相关的Issue

全局 UI 视觉与交互优化：统一设计系统 + 一体化侧边栏主窗口 + 首页概览引导 + 三大业务界面美化。

### 原因（目的、解决的问题等）

将成员 A（路网导航）、成员 B（推荐/查询/周边/多用户）、成员 C（旅游日记/压缩/AIGC）整合为一个简明易懂、画面精美、可无缝切换的现代桌面旅游应用，同时 100% 兼容原有 `--module`、`--demo`、`--shot` 命令行验收参数。

### 描述（做了什么，变更了什么）

1. **新增全局统一视觉主题 (`src/ui/app_theme.h`)**：统一全应用字体、卡片圆角阴影、语义化按钮层级（主色/次要/翡翠强调/紫韵强调）、交替行表格、现代滑块与滚动条样式。
2. **新增一体化主窗口 (`src/ui/unified_app_window.h/.cpp`)**：左侧深海蓝渐变导航栏支持在「首页概览」「景点推荐与检索」「智能路网导航」「旅游日记与 AIGC」四大页面间零重启无缝切换；首页提供渐变 Hero 横幅、4 张实时数据卡片及「旅游前 → 旅游中 → 旅游后」三步交互式引导卡片。
3. **三大子界面统一美化**：
   - `src/ui/main_window.cpp`：新增顶部快捷体验栏（「一键体验示例路线」「重置视角」）、地图卡片与路网拥挤度/节点图例条、按钮视觉分级。
   - `src/ui/member_b_main_window.cpp` 与 `src/ui/diary_main_window.cpp`：移除冗余局部样式并继承全局主题，统一标题与徽章风格、启用表格交替行配色与舒适行高。
4. **入口与构建更新**：更新 `src/ui/main.cpp` 与 `CMakeLists.txt`，默认启动 `UnifiedAppWindow`，保留全部命令行单模块与自动截图能力。
5. 更新 `.gitee/ISSUE_TEMPLATE.zh-CN.md` 与 `.gitee/PULL_REQUEST_TEMPLATE.zh-CN.md`。

### 测试用例（新增、改动、可能影响的功能）

1. 使用 Qt 6.8.3 + MinGW 13.1.0 + CMake + Ninja 全量编译 54 个目标全部通过，并自动完成 `windeployqt` 自包含部署。
2. 运行 `ctest --test-dir build --output-on-failure`：成员 A（`core_tests`）、成员 B（`member_b_unit_and_benchmark`）、成员 C（`member_c_unit_and_benchmark`）3/3 全部 100% PASS。
3. 运行 `travel_system.exe` 分别截取一体化首页、路网导航演示页与日记社区页实际运行画面，人工核验排版、对比度与控件交互正常。
