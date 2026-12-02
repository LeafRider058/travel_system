### 相关的Issue

修复 `Dataset::siteInfo` 中 200 个景区/高校站点的归属城市与实际地点不符的问题。

### 原因（目的、解决的问题等）

将原先与名称无关的取模城市分配替换为逐一对应的真实城市映射表，消除「北京大学 · 成都」等错配问题。

### 描述（做了什么，变更了什么）

1. 在 `src/storage/dataset.cpp` 中为 `kScenicNames[30]` 与 `kCampusNames[30]` 分别补充一一对应的真实城市表 `kScenicRegions[30]` 和 `kCampusRegions[30]`（如 西湖→杭州、颐和园→北京、北京大学/清华大学/北京邮电大学→北京、复旦大学/上海交通大学→上海、武汉大学→武汉、厦门大学→厦门等）。
2. 修改 `Dataset::siteInfo(int index)` 按站点真实索引取对应城市。
3. 更新 `.gitee/ISSUE_TEMPLATE.zh-CN.md` 与 `.gitee/PULL_REQUEST_TEMPLATE.zh-CN.md`。

### 测试用例（新增、改动、可能影响的功能）

1. 全量重新编译 `ts_core`、`ts_recommend_core`、`travel_system.exe` 及全部测试目标零警告通过。
2. 运行 `ctest --test-dir build --output-on-failure`，全部 3 组单元测试（成员 A/B/C）100% PASS。
