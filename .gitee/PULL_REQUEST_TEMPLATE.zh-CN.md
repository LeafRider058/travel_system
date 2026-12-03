### 相关的Issue

全面升级「智游 · TravelAI」桌面端全局 UI 视觉质感，并将项目的无黑窗快捷打开方式直接部署在文件夹最外层。

### 原因（目的、解决的问题等）

1. 让用户在项目最外层即可像原生桌面软件一样一键零黑窗打开系统，并拥有定制应用图标；
2. 统一并提升全应用 4 个核心视图的现代视觉层次、控件辨识度与交互便捷性。

### 描述（做了什么，变更了什么）

1. **最外层打开方式与定制应用图标**：
   - 生成多分辨率定制应用图标 [resources/app_icon.ico](resources/app_icon.ico) 与 [resources/travel_system.rc](resources/travel_system.rc)，在 [CMakeLists.txt](CMakeLists.txt) 中兼容含空格目录的 MinGW `windres` 嵌入图标并在构建后自动调用 [scripts/create_root_shortcut.ps1](scripts/create_root_shortcut.ps1) 于项目最外层生成带图标的原生快捷方式 `智游·个性化旅游系统.lnk`（`*.lnk` 已加入 `.gitignore`）。
   - 在项目最外层新增零黑窗一键启动器 [启动智游系统.vbs](启动智游系统.vbs)（已编译时静默直启 GUI，未编译时自动触发构建），并升级 [run.bat](run.bat) 支持 `E:\Qt` 自动发现与无参数双击后台直启。
   - 更新 [README.md](README.md) 快速启动说明。
2. **全局视觉主题与矢量图标系统**：
   - 新增 [src/ui/app_icons.h](src/ui/app_icons.h) 自绘 2x 超采样品牌 Logo 与侧边导航矢量图标，并在 [src/ui/main.cpp](src/ui/main.cpp) 设置窗口/任务栏应用图标。
   - 升级 [src/ui/app_theme.h](src/ui/app_theme.h)：自动生成高分抗锯齿下拉/微调箭头图标彻底修复全部 `QComboBox`/`QSpinBox` 箭头显示；新增现代胶囊分段标签页、柔和卡片阴影 `applyCardShadow`、渐变主按钮、通透浅色画布与细腻滚动条。
3. **首页与三大应用模块界面精修**：
   - [src/ui/unified_app_window.h](src/ui/unified_app_window.h) / [src/ui/unified_app_window.cpp](src/ui/unified_app_window.cpp)：深海蓝侧边栏升级品牌锁屏与矢量图标；Hero 横幅按钮扩容并新增「体验 AI 旅游动画」直达；新增 4 张顶部彩条数据卡与 6 张「精选实景地标 · 一键直达高德精准定位」快捷卡（故宫、西湖、天坛、黄山、九寨沟、北邮）。
   - [src/ui/member_b_main_window.cpp](src/ui/member_b_main_window.cpp)：排行榜行高与列宽优化、Top 3 金银铜高亮与坐标精准展示。
   - [src/ui/main_window.cpp](src/ui/main_window.cpp)：聚焦任意 459 个真实景点时左侧园区下拉框同步显示 `★ 实时定位：<景点名>`，切换回预置园区自动清理。
   - [src/ui/diary_main_window.cpp](src/ui/diary_main_window.cpp)：加宽用户下拉框消除文字裁切，优化游记列表列宽/行高，消除 AIGC 分镜列表横向滚动条与裁切。

### 测试用例（新增、改动、可能影响的功能）

1. 全量编译（含 `windres` 嵌入定制图标 + 自动生成最外层快捷方式）零错误零警告通过。
2. 运行 `ctest --test-dir build --output-on-failure`，3/3 单元测试（成员 A/B/C）100% PASS。
3. 实机截屏人工逐像素复核：首页概览、景点推荐、高德实景导航、旅游日记与 AIGC 动画全部界面均清晰美观，下拉/微调箭头锐利、卡片按钮与快捷地标卡完整无裁切；根目录 `智游·个性化旅游系统.lnk`、`启动智游系统.vbs` 与 `run.bat` 就绪。
