# 17 评论点赞 / 点踩 / 回复

> 关联：[06 日记 · 检索 · 压缩 · AIGC](06_member_c_design_and_test.md)、[10 服务器存储](10_server_storage.md)、[16 响应性优化](16_performance.md)

## 需求

旅游日记的点评原本是**只读的一段 HTML**：作者、星级、来源、日期、正文，看完就没了。
新增三件事：

1. **点赞 / 点踩**：给某条点评表态，一人一票、可取消、赞踩互斥；
2. **回复**：对某条点评追问细节（楼中楼）；
3. 计数与「我投过什么票」要能持久化，离线看本地归档、联网看服务器，两边表现一致。

## 一、为什么把按钮做成锚点

详情区是一个 `QTextBrowser`：标题、正文、标签、压缩指标、评论全在同一份富文本里连续滚动。
如果给评论区换成真正的 `QPushButton` 列表，就必须在浏览器下方再插一个独立滚动区——
两套滚动条并排，滚到评论处会出现「里面滚还是外面滚」的经典困惑。

所以沿用现有结构：**把点赞/点踩/回复做成带自定义 scheme 的锚点**。

```html
<a href='react:like:7' style='text-decoration:none;'>
  <span style='background:#dbeafe;color:#1d4ed8;padding:2px 9px;border-radius:9px;'>👍 3</span>
</a>
```

四条前提缺一不可，任何一条不成立功能就是死的（而截图完全看不出来）：

1. `setOpenLinks(false)` + `setOpenExternalLinks(false)`，否则点锚点会被当成外链；
2. 点击必须真的发出 `anchorClicked`（自定义 scheme 也一样）；
3. 锚点要能被命中——三个 pill 挤在同一行，最容易互相压到；
4. **拿到 href 之后必须能解读**——README 曾经漏了这条，于是「能点到但读不懂」的
   静默失效发生了（见 §4 第 5 条）。

这四条不是靠推理确认的，`tests/anchor_probe.cpp` 用**真实控件 + 合成鼠标事件**跑了一遍：
找到锚点字符位置 → `cursorRect()` 取矩形中心 → 发 `QMouseButtonPress/Release` → 断言收到
`anchorClicked` 且 href 正确 → 再把 href 喂给界面同一个 `parseCommentHref()` 断言动作与 id。
href 的生成与解析都来自 `include/ui/comment_action.h`，探针不另写一份格式。19 项全部 PASS。
该探针不进 ctest（需要 GUI 平台插件）。

### 重绘时的滚动位置

点一次赞要重新渲染整份 HTML（计数变了），而 `setHtml` 会把文档滚回顶部——
点赞后视线被拽回开头是不能接受的。所以渲染前记住 `verticalScrollBar()->value()`，
`QTimer::singleShot(0)` 等重新排版完再恢复。

## 二、一人一票怎么表示

`DiaryComment` 里存的是**投票人名单**，不是裸计数：

```cpp
int likes = 0, dislikes = 0;
std::vector<std::string> likedBy, dislikedBy;
```

只存计数做不到三件事：① 同一个人重复点要判重；② 再点同向要能取消；
③ 赞踩互斥切换时得知道该撤哪一票。十几个演示账号的规模下，名单直接落盘比另建映射表简单，
也不会出现「计数与名单不一致」这种只能靠猜的脏数据。本地投票时计数一律从名单重算。

> 但这条规则**不能用在服务端数据上**——见下面第四个坑。

服务端则用独立的 `comment_reactions(comment_id, uid)` 表，主键天然保证一人一票；
读取时按查看者聚合出 `myReaction`，计数用 `COUNT(*)`。

## 三、楼中楼只做一层

- `parentId == 0`：顶层点评；非 0：回复该评论。
- 回复一条回复时，**挂到它所属的主评下面**，并在提示条里写成「主评作者 › 被回复人」。
  不做无限嵌套：三层以后缩进吃掉半个屏幕，手机端更没法看，主流社区（B站/微博）也都只做一层。
- 孤儿回复（父评论被删、或跨端数据不一致）提升为顶层，而不是从界面消失——
  否则用户会以为自己那条回复没发出去。
- **回复不参与评分**：只有顶层点评才计入 `ratingSum / ratingCount`。否则「追问一句」
  和「打一次分」等价，均分会被闲聊无限稀释。

## 四、五个踩过的坑

1. **计数被「我这一票」覆盖**。
   服务端返回的评论带 `likes/dislikes`（真实计数）和 `myReaction`（我自己那一票）。
   客户端把 `myReaction` 还原成名单后，`ensureCommentIds()` 里那段「用名单重算计数」
   直接把我名单的 size 当成了总数——服务端明明 3 个赞，界面显示 1 甚至 0。
   修法：**计数以数据源为准**，只有本地投票（`reactToComment`）才从名单重算。

2. **读取时没带令牌**。
   `GET /api/diaries` 原本是匿名请求，服务端算不出 `myReaction`，于是永远返回 0，
   界面就永远画不出「我赞过」的选中态。修法：读取也带上 Bearer；`request()` 内部
   只在真的有 token 时才加头，未登录依然安全。

3. **登录后不重新拉取**。
   窗口构造时的首次拉取发生在登录之前（匿名视角）。登录完成后若不再拉一次，
   整场会话的选中态都是错的，要重启才对。修法：记住「这份数据是按谁的视角拉的」
   （`fetchedViewerUid_`），身份一变就重新拉。

4. **旧库直接起不来**。
   `CREATE INDEX ... ON diary_comments(parent_id)` 写在 `schema.sql` 里，而 `executescript`
   在 `_migrate()` **之前**执行，旧库没有这一列 → `no such column: parent_id`，
   连服务都启动不了。修法：补列之后再建索引（详见 [10 服务器存储](10_server_storage.md) §2.2）。

5. **协议两端各写一套，点赞和回复全静默失效**（最坑的一个）。
   生成端写 `react:like:7` / `reply:7`，解析端却按「固定三段 + 第二段转数字」去读：
   - `reply:7` 只有两段 → 被 `parts.size() < 3` 挡掉；
   - `react:like:7` 的第二段是 `like`，`toInt()` 得 0 → 被当成非法票型 `return`。
   两条路都是**无声退出**：不弹窗、不报错、界面不变，用户看到的就是「点了完全没反应」，
   而截图、日志、`ctest` 全都正常——`anchor_probe` 当时只验证了「锚点能点到」，
   没验证「点到之后能认出来」，所以照样 PASS。
   修法：href 的格式只在 `include/ui/comment_action.h` 里定义一次
   （`commentHref()` 生成、`parseCommentHref()` 解析，动作看首段、id 取末段），
   界面与探针都调它；探针补上解析断言，非法 href（空串、`id=0`、未知动作）必须判为无动作。
   **教训**：凡是「生成方与消费方各写一份格式」的地方，都要有共用函数 + 针对解析的断言，
   否则失效模式是静默的。

## 五、改动清单

| 文件 | 改动 |
| --- | --- |
| `include/common/diary_types.h` | `DiaryComment` 追加 `id/parentId/likes/dislikes/likedBy/dislikedBy`（**追加在末尾**，因为 30 篇种子数据用聚合初始化写死了前 5 个字段位置）；新增 `CommentThread`、`commentReactionOf()`、`buildCommentThreads()` |
| `include/services/diary_service.h` / `src/services/diary_service.cpp` | `reactToComment()`、`commentReaction()`、`ensureCommentIds()`；`addComment()` 支持 `parentId` 且回复不计分；归档格式 **v3 → v4**（读取端仍接受 v3 并自动补号） |
| `src/ui/diary_main_window.{h,cpp}` | `buildCommentsHtml()`、`onCommentAnchorClicked()`、回复模式提示条、`refreshDetailKeepingScroll()`；提交时区分「点评」与「回复」 |
| `src/ui/remote_store.{h,cpp}` | `fetchDiaries` 解析 `id/parentId/likes/dislikes/myReaction` 并带令牌；`reactComment()`；`addComment` 带上 `parentId`；`pushDiary` 带上 `id/parentId`（服务端靠它重建「旧 id → 新 id」映射，否则回复全掉成顶层） |
| `server/schema.sql` / `server/server.py` | `diary_comments.parent_id`、`comment_reactions` 表、`_migrate()` 补列与建索引、payload 输出新字段、`POST /api/diaries/<id>/comments/<cid>/react`、导入时两趟写以保住楼中楼 |
| `tests/anchor_probe.cpp` | 锚点「可点击 + 可解读」探针：生成端调 `commentHref()`，点击后调 `parseCommentHref()`，另加 7 项解析断言（不进 ctest） |
| `tests/test_member_c.cpp` | 新增 `testCommentReactionsAndReplies()`，覆盖点赞、取消、互斥、多人各计一票、非法输入、回复不计分、孤儿回复拒绝、楼中楼组装、v3 旧归档兼容 |

## 六、验证

| 手段 | 结果 |
| --- | --- |
| `test_member_c` | 全部 PASS，含「旧归档 `data/diaries.tdat` 载入 30 篇，评论已补号」 |
| `anchor_probe` | 19 项 PASS：7 项解析断言（三种合法 href、老写法 `react:1:7`、空串、`id=0`、未知动作）+ 三个 pill 的渲染、命中、点击、点击后解析 |
| 服务端联调（本地临时库） | 回复父校验 404、点赞→取消→改踩、赞踩互斥、非法 `kind` 400、按查看者返回 `myReaction` 均正确 |
| 旧库迁移 | 8 列 → 9 列（多出 `parent_id`），索引与 `comment_reactions` 表自动创建，旧点评 `parentId=0` 正常读出 |
| 截图 | 浅色/深色各一张：楼中楼缩进 + 竖线、选中态（赞蓝底 / 踩红底）、计数与服务端一致 |
| `ctest` | 7/7 |

## 七、已知限制

1. **生产服务器需要重新部署**：`47.93.87.66:8710` 上跑的还是旧 `server.py`。
   在它更新前，联网点赞会得到 `未知接口` 的提示，回复也会被当成顶层点评（旧库没有 `parent_id` 列）。
   本地离线模式不受影响。
2. **整体覆盖会重置评论 id**：`pushDiary` 沿用「删掉全部评论再重插」的既有策略，
   重新发布会换掉评论 id，挂在旧 id 上的赞踩随之消失。计数不受影响的是点赞本身，
   受影响的是「这次发布之前有人赞过」——考虑到只有作者本人会重新发布自己的日记，暂不处理。
3. **本项目测试里的 `assert` 在 Release 下被裁掉**（`-DNDEBUG`）。`test_member_c`、
   `ts_tests` 等文件正文大量使用 `assert`，实际什么都没验。新增的评论测试改用自带 `check()`
   计数，Release 下照样有效；其余用例是否也这样改，待定。
