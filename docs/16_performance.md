# 16 响应性优化：流式对话、瓦片治理与启动提速

> 关联：[11 矢量瓦片与地图渲染](11_vector_tiles.md)、[15 双主题](15_dark_mode.md)、[13 设置页与本机偏好](13_app_settings.md)

## 需求

四个来自实际使用的问题，按「用户能感知到」的严重程度排序：

1. **点「发送」后整个窗口卡死**：AI 对话要等模型吐完全文才刷新，这期间拖动窗口、
   点别的页签、切会话全部无响应。最坏情况 45 秒（HTTP 超时值）。
2. **回复只能「整篇蹦出来」**：长回答要干等十几秒，期间看不出程序是否还活着。
3. **同样的提问重复计费**：重发同一句话、切走再切回来，又打一次接口。
4. **地图瓦片只写不清**：来回浏览几十个站点后 `cache/tiles/` 攒下几十万张永不访问的 PNG。
5. **启动慢**：冷启动到能操作要一秒半以上，体感是「点了图标之后有一段黑屏」。

## 一、AI 对话：把「等」从 UI 线程里拿掉

### 为什么不是「把 chat() 丢进线程池」

原实现 `LlmClient::chat()` 内部用 `QEventLoop` 死等 `QNetworkReply::finished`。
它阻塞的是**调用它的那个线程**，所以在 UI 线程调用就是整窗冻结。

直觉方案是 `moveToThread` 到工作线程再回调。这里没走这条路，原因有三：

1. `QNetworkAccessManager` 本身已经是异步的，它真正的等待发生在底层 socket，
   不需要再套一层线程；
2. 跨线程回调要把 `ChatReply`、配置、历史消息全序列化/拷贝一遍，还要处理
   线程退出时机，代码量与出错面都变大；
3. **流式输出要求「边到边显示」**——数据本来就该一小块一小块回到 UI 线程，
   套线程反而多一次跨线程排队。

所以做的是：**事件驱动 + 流式解析**。新增 `LlmStreamSession`（`include/aigc/llm_stream.h`），
全在主线程，靠 `readyRead` 增量解析 SSE，任何时刻都不进 `QEventLoop`。

| 文件 | 职责 |
| --- | --- |
| `include/aigc/llm_stream.h` / `src/aigc/llm_stream.cpp` | 流式会话：连接、SSE 解析、重试、超时、收尾 |
| `include/aigc/llm_client.h` / `src/aigc/llm_client.cpp` | 请求构造、协议解析、回复缓存（流式与非流式共用） |
| `src/ui/ai_chat_widget.cpp` | 气泡增量刷新、节流、停止、徽标 |

### 三家协议的 SSE 形状不一样

流式解析不能只写一份 `data:` 提取器就结束，三家的 delta 路径完全不同：

| 提供商 | 增量路径 | 结束信号 |
| --- | --- | --- |
| OpenAI 兼容（DeepSeek / Kimi / 智谱 …） | `choices[0].delta.content` | `data: [DONE]` |
| Google Gemini | `candidates[].content.parts[].text`（**一次可能多个 part，必须拼接**） | 断流（无 `[DONE]`） |
| Anthropic Claude | `content_block_delta` 的 `delta.text` | `message_stop` |

统一收口在 `LlmClient::parseStreamDelta(provider, json, &text, &done)`，
`test_llm_api` 对它逐家断言（含「`message_start` 不产文本」「垃圾行不崩」这类边界）。

### 请求构造只写一份

流式与非流式必须对同一份配置生成**字节级一致**的请求体，否则
「同一句话，流式和非流式结果不一样」会变成长期排查负担。
所以抽出 `LlmClient::buildChatHttpRequest(cfg, systemPrompt, history, streaming)`，
`chat()` 与 `LlmStreamSession` 都调它，差异只有 `stream` 字段与三家各自的 URL 后缀
（Gemini 走 `:streamGenerateContent?alt=sse`，Anthropic 走 `"stream": true`）。

### 四条不能省的约束

1. **`done` 标记必须自收尾**。有些服务端发完 `data: [DONE]` 不关连接，
   只等 `finished` 会白等到 30 秒 stall 超时，用户看到「字都出完了按钮还在转」。
   所以收到 `done` 且已累积文本就立即收尾。没有 `done` 的协议（Gemini）继续等断流。
2. **产出过内容就不能重试**。一旦 `accumulated_` 非空，重试会让用户看到重复的半截回复，
   比失败更糟。判据：`accumulated_.isEmpty() && isRetryableStatus(status) && attempt_ < 3`。
3. **失败结果永不入缓存**。否则一次网络抖动会被缓存住，之后重发同一句永远拿同一个错误。
4. **缓存键必须包含全部影响输出的输入**：provider + model + temperature + systemPrompt + 完整 history，
   取 SHA1。漏掉任何一项都会「换个提示词拿到旧答案」。

### 重试与超时

| 状态 | 处理 |
| --- | --- |
| 网络层（status 0）/ 408 / 429 / 5xx | 指数退避重试，最多 3 次尝试，延迟 `400 << (n-1)` ms |
| 400 / 401 / 403 | 立即失败，不重试（重试也不会变） |
| 30 秒无任何字节 | 判定 stall，主动断开 |

退避用 `QTimer::singleShot`，不用 `QThread::msleep`——这条路径跑在主线程，睡就是卡界面。

### 收尾的两个细节

- `teardownReply()` 必须**先 `disconnect` 再 `abort` 再 `deleteLater`**，
  否则 `abort` 自己会触发一次 `finished`，回调重入正在拆的对象。
- 缓存命中时用 `QTimer::singleShot(0, ...)` 异步发信号。同步发的话，
  调用方 `connect` 还没执行完，信号就丢了。

### 增量刷新为什么是 60 ms

逐 token 调 `setText()` 会触发富文本重排，35 段一次不落地刷反而更卡。
策略：距上次刷新 ≥60 ms 就立刻刷，否则排一次 60 ms 后的合并刷新（`flushScheduled_` 去重）。
增量期正文用 `Qt::PlainText`——完整 Markdown 转换只在**最终收尾**做一次。

## 二、地图瓦片：从「只写不清」到 LRU 淘汰

`cache/tiles/` 是纯 PNG 文件缓存，原先只写不删。新增 `pruneTileCacheIfNeeded()`：

- 上限 3000 张（单张约 25 KB，约 75 MB 量级；此前为 8000 / 12000，已收紧避免本地缓存膨胀）；
- 超出后按修改时间从旧到新，删到上限的 70%——留出余量，避免每写一张就扫一遍目录；
- **每 64 次写盘才真正扫一次目录**：`entryInfoList` 遍历几千个文件是毫秒级开销，不能每张都做。

顺带修掉一个隐蔽 bug：`map_view.cpp` 里两处**手拼** `cacheFile` 路径，格式互不一致，
导致「刚下载的瓦片下次找不到、又要重下一遍」。现在统一走 `tileCachePath(layer, z, x, y)`。

## 三、启动：先测量，再动手

### 加了计时才知道钱花在哪

`include/common/startup_trace.h` 提供分段计时，环境变量 `TRAVEL_TRACE_STARTUP=1` 开启，
关闭时零开销（连 `std::getenv` 都只读一次）。

**为什么不用 Qt**：这个头会被 `services/` 层引用，而 `ts_core` 是纯 C++ 目标、不链 Qt。
第一版用了 `QElapsedTimer`，`ts_core` 直接编译失败（`QElapsedTimer: No such file or directory`）。
最终实现是 `std::chrono::steady_clock` + `std::vector` + `std::getenv`。

**为什么分阶段打**：页面预热发生在首屏之后几百毫秒，那时启动报告早打完了。
所以 `dump()` 打启动段、`dumpStage("warm-up")` 打预热段，各看各的，互不污染。

### 五轮找错方向的实验（方法论留档）

第一直觉是「全局样式表解析太慢」，于是一路做对照实验：

| 实验 | 假设 | 结果 |
| --- | --- | --- |
| `TRAVEL_NO_QSS=1` 跳过全局 QSS | QSS 解析慢 | 只省约 140 ms，且界面难看，回滚 |
| `TRAVEL_NO_THEME_HOOK=1` 去掉主题换算 | 颜色换算器慢 | 只省约 140 ms，回滚 |
| 去掉 `background: transparent` | 透明背景拖慢合成 | 反而从 490 ms 涨到 725 ms（波动），回滚 |
| `setWidgetResizable(false)` | 布局重算 | 无变化，回滚 |
| 删 `QScrollArea > QWidget > QWidget` 选择器 | 选择器匹配慢 | 无变化，回滚 |

**结论**：`sidebar: setWidget 490 ms` 是 Qt 在 Win32 上装配 `QScrollArea` 的固有成本，
不是我们的 QSS / 主题问题。三次试验全部回滚，保持 diff 聚焦。

**这条弯路的价值**：如果一开始就凭感觉去重构主题系统，会白改两三百行、性能还不变。

### 真正的发现：后四页在首屏根本看不到

| 阶段 | 优化前 | 优化后 |
| --- | ---: | ---: |
| 主题就绪 | 0 ms | 0 ms |
| 骨架布局 | 0 ms | 1 ms |
| 侧栏 | 501 ms | 524–598 ms（Qt 固有） |
| 建 0 号站点路网 | 34 ms | 34 ms |
| 首屏两页 | 182 ms | 164–183 ms |
| 主窗口构造完成 | 24 ms | 21–24 ms |
| 首屏上屏 | 86 ms | 211–234 ms |
| **合计** | **1654 ms** | **约 985 ms**（三次取中位） |

做法：**页面按需创建**。

- 启动只建用户一定能看到的两页（首页概览 + 提供 `UserSession` 的推荐页）；
- `createPage(i)` 各分支带空指针守卫，天然幂等；
- `ensurePage(i)` **必须从 0 补到 i**——`QStackedWidget` 的索引就是插入顺序，
  跳过中间某一页会让后面的页面整体前移，切页就切错；
- 跨模块 `connect` 全部搬进 `createPage()`。懒创建后这些指针在 `setupUi()` 里还是空，
  Qt 会**静默失败**，表现为「按钮点了没反应」。

### 预热：让「点哪页都是秒开」

只做懒创建的话，首次点「日记」会卡 360 ms。所以首屏稳定 600 ms 后，
逐页把剩下四页建出来，**每建一页让出一次事件循环**（`QTimer::singleShot(0)`）。

`singleShot(0)` 的语义是「等窗口系统事件队列里的事件都处理完再触发」——
这正是需要的：预热期间用户的点击/输入优先被处理，不会被四页连建挡住。

实测（`TRAVEL_TRACE_STARTUP=1`，一次完整运行）：

```text
=== warm-up trace ===
  +  368 ms  (total  1398 ms)  预热开始（首屏已稳定）
  +    0 ms  (total  1398 ms)  路由服务就绪（建 0 号站点路网）
  +  298 ms  (total  1696 ms)  预热：地图导航 就绪
  +  360 ms  (total  2056 ms)  预热：旅游日记 就绪
  +   20 ms  (total  2076 ms)  预热：AI 对话 就绪
  +  153 ms  (total  2229 ms)  预热：个人中心 就绪
  +    4 ms  (total  2233 ms)  预热完成（六页全部就绪）
```

**代价要说清楚**：预热期间每次建页会阻塞 150–360 ms。用户若恰好在那几百毫秒内操作，
有一次可感知的顿挫；换来的是之后任意切页都是 0 延迟。
`createPage` 有幂等守卫，用户抢先切换时预热只会做无用功，不会重复建页。

## 四、验证方式

| 手段 | 覆盖 |
| --- | --- |
| `stream_probe`（不进 ctest，需先起假服务） | 增量是否分批到达（≥3 段）、累积文本是否等于最终结果、**生成期间主线程是否被阻塞**（50 ms 心跳，任一次间隔 >300 ms 即 FAIL） |
| `tools/fake_llm_server.py` | 本地假 SSE 服务，把回复切成 35 片（连「，」「。」都独立）逐段下发；`python tools/fake_llm_server.py 18080 0.06`，第二参数可调出字间隔 |
| `test_tile_cache`（`tile_cache_prune`，已进 ctest） | 用 `QTemporaryDir` + `QDir::setCurrent()` 沙箱，**绝不碰真实 `cache/tiles`**；120 张 → 不超限不删 / 超限删到 70% / 不删光 / 最旧被删 / 最新保留 |
| `test_llm_api` | 三家 delta 解析、`[DONE]` / `message_stop`、流式与非流式请求体差异、缺 Key 本地拦截、缓存命中与未命中（history / systemPrompt 变化即视为不同）、**失败永不缓存**、`isRetryableStatus` |
| 截图 | 六页逐页截图确认懒创建与预热后无空白；深色 / 浅色各抓「生成中」与「生成完成」两种态 |

实测：`stream_probe` 输出 `增量 35 段 · 总耗时 2142 ms · 心跳 34 次`，三项全 PASS。

## 五、踩坑记录

1. **`QCryptographicHash::addData('|')` 编译不过**——单 `char` 会被当成 `QIODevice*` 重载，
   报 `invalid conversion from 'char' to 'QIODevice*'`。必须写字符串 `addData("|")`。
2. **`startup_trace.h` 里不能用 Qt**（见上）。第一版直接让 `ts_core` 编译失败。
3. **`stream_probe` 漏链 `Qt6::Gui`**——它间接包含 `llm_client.cpp`，里面用了 `QImage`。
   另外 `ChatProvider` 在 `travel::aigc` 里，只 `using namespace travel::aigc` 不够，外层 `travel` 也要。
4. **`RouteService` 曾被构造三次**：`RouteService()` 构造函数里已 `selectSite(0)`，
   `MainWindow` 构造函数又调了一次。`buildSite` 实测 <1 ms，不是瓶颈，
   但同一个站点建两次图是白费——已删。
5. **`createPage` 的 `connect` 位置**：懒创建后若把 `connect` 留在 `setupUi()`，
   指针为空、Qt 静默失败。这类 bug 不报错、只表现为「点了没反应」，最容易漏。
6. **测试里的 `assert` 会被 Release 裁掉**。`test_llm_api` 用自定义 `check()` 累计失败数，
   否则 Release 构建下测试「静默全过」，等于没测。

## 六、还没做的

- 流式回复目前不做「断点续传」：中途失败且已有内容时直接收尾，不续上。
- 瓦片缓存按文件数淘汰，不按总字节——层数多时单张体积差异较大，更准的做法是记总大小。
- 预热固定建四页；若将来某页变得更重，应改成只预热「与当前页相邻」的页面。
