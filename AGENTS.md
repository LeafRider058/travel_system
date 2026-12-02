# AGENTS.md — 给 AI 助手的仓库级规则

> 本文件供所有 AI 编程工具（Cursor / Claude / DeepSeek / GPT / Gemini 等）自动读取。
> 任何 AI 生成的代码进入本仓库前，必须满足以下约束；人工 Review 时逐条对照。

## 1. 语言与构建

- C++17，UTF-8 无 BOM，4 空格缩进，行宽 100。
- 构建统一走 CMake（≥ 3.20），禁止把 IDE 工程文件提交进仓库。
- 目标平台：Windows（MinGW-w64 / MSVC）+ Linux（GCC 11+）。

## 2. 自研红线（课程考核核心，不可协商）

1. **`src/ds/` 与 `src/core/` 中禁止**使用 `std::sort`、`std::priority_queue`、
   `std::unordered_map`、`std::map`、`std::set`、`std::string::find` 等现成容器/算法
   顶替应手写的数据结构与算法。
2. 所有核心查询 **不得退化为 O(n)**：景点、设施、日记检索必须走索引
   （Trie / 倒排 / 哈希），周边查询必须走图距离而非直线距离。
3. 每类核心功能 **≥ 2 种算法**，放在同一接口下，便于复杂度与实测对比。
4. 新算法必须有对应的 **单元测试 + 基准测试**，并在 `docs/` 记录实测数据。

允许使用的标准库：`<cstdint>`、`<cmath>`、`<chrono>`、`<string>`（仅用于名称等非核心字段）、
I/O 与容器仅限测试与 UI 层。

## 3. 内存与接口

- 业务对象用 `std::unique_ptr` / `std::shared_ptr`；自研容器必须显式实现
  Rule of Five（析构、拷贝构造、拷贝赋值、移动构造、移动赋值）。
- 跨模块交互 **契约先行**：先在 `include/` 定义结构体与接口，评审合并后再写 `.cpp`。
- 公共头文件只放声明与 inline 小函数，实现放 `src/`。

## 4. 命名与风格

- 类型 `PascalCase`；函数 `camelCase`；成员变量 `xxx_`；常量 `kXxx`。
- 文件：头文件 `snake_case.h`，实现 `snake_case.cpp`。
- 每个手写数据结构/算法文件顶部写明：**功能、时间复杂度、空间复杂度、边界条件**。

## 5. 提交与分支

- 分支：`master`（可演示）← `dev`（集成）← `feat/<成员>-<模块>`、`fix/<问题>`。
- 提交信息用 Conventional Commits：`feat(routing): ...` / `fix(diary): ...`。
- 禁止提交：`build/`、`*.exe`、`*.obj`、API Key、`config/secrets*.json`、AIGC 临时视频。

## 6. 给 AI 的提示词模板

```text
目标：实现 <接口头文件路径> 中的 <函数名>。
约束：
  - 时间复杂度 ≤ <...>，空间复杂度 ≤ <...>
  - 禁止使用 <STL 容器/算法清单>
  - 必须处理边界：空图 / 不连通 / 起终点相同 / 非法索引 / 权重为 0
  - 保持 <复杂度目标> 的同时给出单元测试用例
输出：仅给出 .cpp 实现 + 测试，不要修改 include/ 下的契约。
```
