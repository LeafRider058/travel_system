# 09 · 环境搭建与问题记录（可直接作为 Gitee Issue 内容）

> 记录人：成员 A｜日期：2026-12-02
> 说明：以下问题均已在本地验证并给出解决办法，新同学按本文档即可一次配好环境。

## 一、开发环境（已验证可用）

| 组件 | 版本 | 安装位置 |
| :--- | :--- | :--- |
| 编译器 | MinGW-w64 GCC 16.1.0 (posix-seh) | `D:/x86_64-16.1.0-release-posix-seh-msvcrt-rt_v14-rev0/mingw64` |
| CMake | 3.30.9 | `C:/Users/12954/tools/cmake-3.30.9-windows-x86_64` |
| Qt | 6.8.0 mingw_64（Qt Widgets / Gui / Core / Svg） | `C:/Users/12954/tools/Qt/6.8.0/mingw_64` |
| 生成器 | MinGW Makefiles | — |

> Qt 6.8 官方包由 GCC 13.1 编译，本项目用 GCC 16.1 编译业务代码，二者 libstdc++ ABI 向后兼容，
> 实测链接与运行均正常（如后续换机器出现 `undefined symbol`，改用 Qt 同版本 mingw1310 工具链即可）。

## 二、配置步骤

```bash
# 1) 配置（把 Qt 路径换成自己的）
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="C:/Users/12954/tools/Qt/6.8.0/mingw_64"

# 2) 编译
cmake --build build -j 4

# 3) 跑测试（90 项断言）
./build/bin/ts_tests.exe

# 4) 跑基准，输出 CSV 到 build/bench_out
./build/bin/ts_bench.exe build/bench_out

# 5) 部署 Qt 运行库后启动界面
C:/Users/12954/tools/Qt/6.8.0/mingw_64/bin/windeployqt.exe --release --no-translations \
      --compiler-runtime build/bin/travel_system.exe
./build/bin/travel_system.exe
```

运行时截图自检：`./build/bin/travel_system.exe --demo --shot ui.png`

## 三、问题记录

### Issue #1 · pip 无法访问索引，装不上 cmake / aqtinstall

- **现象**：`pip install cmake` 直接报 `Could not find a version that satisfies the requirement cmake
  (from versions: none)`，换成清华源同样报错，且无任何网络错误细节。
- **原因**：当前机器走 HTTP 代理（`http_proxy=http://127.0.0.1:52795`），pip 的索引请求被拦截，
  只返回空结果；`curl` 直连 PyPI 却是 200，容易误判为「源的问题」。
- **解决**：不走 pip，改用官方便携包
  `https://cmake.org/files/v3.31/cmake-3.31.6-windows-x86_64.zip`（cmake.org 自带镜像，
  不经过 GitHub Release 跳转），解压即用，免管理员权限。

### Issue #2 · `winget install` 卡在交互确认

- **现象**：`winget search` 弹出 `[Y] Yes [N] No:` 等待输入，非交互环境直接挂住。
- **解决**：加 `--accept-package-agreements --accept-source-agreements`；本项目最终未依赖 winget。

### Issue #3 · Qt 在线安装器需要账号，离线包已停止发布

- **现象**：Qt 6 起官方不再提供离线安装包，在线安装器必须登录 Qt 账号。
- **解决**：直接按 aqtinstall 使用的仓库布局手工取包：
  1. 取包清单 `.../qt6_680/qt6_680/Updates.xml`，确认包名与 `DownloadableArchives`；
  2. 真实文件名带**版本前缀**，如
     `6.8.0-0-202410030750qtbase-Windows-Windows_10_22H2-Mingw-Windows-Windows_10_22H2-X86_64.7z`；
     少写前缀会 404；
  3. 包在 `.../qt6_680/qt6_680/qt.qt6.680.win64_mingw/` 目录下，不是上一级。
- **解压**：用 `7zr.exe`（7-Zip 官方单文件版，支持 .7z），无需安装。

### Issue #4 · download.qt.io 直连速度 1 KB/s

- **现象**：`download.qt.io` 下载 qtbase（22 MB）耗时超过 8 分钟仍未完成。
- **解决**：换清华镜像 `https://mirrors.tuna.tsinghua.edu.cn/qt/...`，同一文件 26 秒完成。
  实测速度：清华 2.0 MB/s ≫ 腾讯云 0.5 MB/s ≫ USTC 0.24 MB/s ≫ 官方 0.001 MB/s。
  **建议写进 README 的构建说明，避免新人重复踩坑。**

### Issue #5 · 2-opt 在非对称矩阵上算出「比最优还低」的代价（已修复，重要）

- **现象**：非对称有向图基准中，`k=6` 的 2-opt 结果代价为 **−193402**，`k=12` 比最优低 92%。
- **根因**：经典 2-opt 增量公式 `Δ = d[a][c] + d[b][e] − d[a][b] − d[c][e]` 只统计了两条边界边。
  反转区间 `[i, j]` 时，区间**内部**所有边的方向也翻转了；对称矩阵下内部代价不变，非对称下会变。
  于是 `bestCost += Δ` 的累计值与真实回路代价脱钩，越迭代越离谱。
- **修复**：`src/core/tsp.cpp` 改为「试探反转 → 整体重估回路代价 → 不优回滚」，`k ≤ 16` 时
  重估 O(k) 可忽略。修复后非对称实例的 gap 回到 15%–31% 的合理区间。
- **教训**：所有局部搜索算法在复用「对称版」增量公式前，必须先确认代价矩阵性质；
  已加入 `AGENTS.md` 的 Review 检查项。

### Issue #6 · `fitInView` 在窗口未定型时调用导致地图缩成一点

- **现象**：首次启动时整个路网被压成 30 px 的小方块，窗口最大化后才正常。
- **根因**：`rebuild()` 在构造期调用 `fitInView`，此时 viewport 尺寸还是默认值。
- **修复**：`MapView` 增加 `needsFit_` 标志，在 `resizeEvent` / `showEvent` 中补做自适应；
  用户一旦手动缩放（`wheelEvent`）就清除该标志，避免窗口缩放打断用户的视角。

### Issue #7 · QString 与自研容器混用导致编译错误

- **现象**：`QList<QGraphicsItem*>` 上调 `pushBack` 报 `has no member named 'pushBack'`。
- **原因**：项目自研容器 `ts::ArrayList` 用 `pushBack`，Qt 容器用 `append/push_back`，
  两者在 UI 层同时出现时极易混用。
- **约定**：UI 层代码只对 `ts::ArrayList` 使用 `pushBack`，Qt 容器一律用 `append`。

## 四、待办（交接口）

- [ ] 成员 B：把 `data/` 真实采集数据按 `Dataset::loadNodesCsv / loadEdgesCsv` 的格式落盘，
      替换程序化生成器；
- [ ] 成员 B：复用 `ShortestPathSolver::dijkstraRadius` 做周边设施查询（禁止直线距离）；
- [ ] 成员 C：UI 接入 AIGC 动画页；本模块的 `--shot` 截图能力可复用于测试报告配图；
- [ ] 全员：确认最终交付目录 `姓名1-姓名2-姓名3/` 的四件套。
