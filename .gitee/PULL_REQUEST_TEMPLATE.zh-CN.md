### 相关的Issue

全面升级应用三（真实游记与游客评价社区 + 真实大模型 AIGC 旅游动画）并修复应用一全部 459 个景点在高德地图中的精确纠偏定位与醒目标注问题。

### 原因（目的、解决的问题等）

1. 让应用三具备真实的旅游攻略、正反面游客实评和实时点评互动体验；
2. 让 AIGC 分区真正对接大模型视觉生成接口（支持免 Key 实时扩散生图 + 智谱 CogVideoX 真视频 MP4 / 阿里云通义万相 / 硅基流动 FLUX / OpenAI 兼容接口），结合电影级 Ken Burns 运镜、交叉淡入转场与真视频导出；
3. 让应用一全部 459 个景点跳转至高德平面图/卫星图时实现米级 GCJ-02 精准居中定位、醒目地标徽标与真实周边路网提取。

### 描述（做了什么，变更了什么）

1. **应用一 → 应用二精准坐标纠偏与全量景点支持**：
   - `src/ui/map_view.h` / `src/ui/map_view.cpp`：实现中国区精确 `wgs84ToGcj02` 火星坐标纠偏（误差 < 2 米）与亚瓦片精确像素定位 `latLonToFracTileXY`；新增 `setCustomGeoTarget(...)` 支持任意经纬度精准居中；新增 `drawFocusLandmark()` 绘制金色定位光环与深红 `★ 景点名` 地标徽标并规避邻近路口文字叠压。
   - `src/ui/member_b_main_window.h` / `.cpp`、`src/ui/unified_app_window.cpp`、`src/ui/main_window.h` / `.cpp`：跳转信号携带真实 WGS-84 经纬度直达地图核心定位，并在提取高德真实纯路网后自动将最近路口设为 `<景点名>（核心入口）` 与同步更新状态卡。
2. **应用三真实长篇游记与多用户真实点评系统**：
   - `include/common/diary_types.h`、`include/services/diary_service.h` / `src/services/diary_service.cpp`：新增 `DiaryComment` 结构、`sourceInfo` 来源标注与 `addComment(...)` 接口，升级 `.tdat` 二进制归档至 v2 格式；重写预置库为 14 篇结合马蜂窝/携程真实攻略与多用户避坑评价的详实游记（覆盖故宫、西湖、颐和园、黄山、九寨沟、兵马俑、乌镇、张家界、北邮、清华/北大、鼓浪屿、丽江、平遥、慕田峪长城）。
   - `include/ui/diary_main_window.h` / `src/ui/diary_main_window.cpp`：Tab 1 展示游记来源卡片、多条真实游客星级点评及底部实时发表评价与评分表单。
3. **应用三真大模型 AIGC 旅游动画管线**：
   - `include/aigc/aigc_animator.h` / `src/aigc/aigc_animator.cpp`：接入 5 种真实 AI 视觉引擎（免 Key 实时扩散生图 `Pollinations.ai`、智谱 `CogVideoX` 真实云端 MP4 视频生成、阿里云百炼通义万相 `Wanx`、硅基流动 `FLUX`、OpenAI `/v1/images/generations` 兼容接口）；自动去除角标、磁盘缓存、支持免 Key 频控下的多景别电影级时段调色分镜，结合 25fps Ken Burns 推拉摇移运镜、18% 交叉淡入淡出转场与漂浮光斑粒子；支持 `ffmpeg` 导出 MP4 及自研零依赖 MJPEG `.avi` 真视频导出。
   - `src/ui/main.cpp`、`.gitignore`、`tests/test_member_c.cpp`：补充 `--focus` 精准定位测试参数与 `--module=diary --demo` 自动演示参数，补充游客点评与 v2 持久化单元测试。

### 测试用例（新增、改动、可能影响的功能）

1. 全量重新编译 `ts_core`、`ts_recommend_core`、`travel_diary_core`、`travel_system.exe` 及全部测试目标，零错误零警告。
2. 运行 `ctest --test-dir build --output-on-failure`，`core_tests`、`member_c_unit_and_benchmark`（含新增游客评论与 v2 归档校验）、`member_b_unit_and_benchmark` 3/3 全部 100% PASS。
3. 实机运行程序并人工检查截屏验收：
   - `--module=route --layer=2d/sat --focus=故宫,39.915833,116.390833` 与 `--focus=天坛,39.882200,116.406600`：实测红色 `★ 故宫` 精准落在高德平面图与卫星图太和殿正中央，`★ 天坛` 精准落在祈年殿正中央，周边真实路网提取正常；
   - `--module=diary`：实测 14 篇真实长篇游记、来源标注、多用户避坑点评卡片及评论输入框渲染清晰；
   - `--module=diary --demo`：实测调用 Pollinations AI 实时生成故宫红墙初雪动画风高清画幅，4/4 幕实图、动态光影粒子与电影运镜播放正常。
