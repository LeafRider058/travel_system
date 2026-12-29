# Zhiyou · LLM-Powered Personalized Travel System

> Course project for *Data Structures* — School of Computer Science, Beijing University of Posts and Telecommunications
> Term: Sep 2026 – Jan 2027 ｜ Instructor: Haiyang Zhang

![C++](https://img.shields.io/badge/C%2B%2B-17-blue)
![Qt](https://img.shields.io/badge/Qt-6-green)
![CMake](https://img.shields.io/badge/CMake-3.20%2B-lightgrey)
![Tests](https://img.shields.io/badge/tests-149%20%2B%203282%20%2B%2070%20%2B%20all%20green-brightgreen)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux-orange)

![Integrated main window](docs/images/home.png)

---

## 1. Overview

**travel_system ("Zhiyou")** is a personalized travel system for **scenic areas and university campuses**, built around the course's three-phase journey — *before / during / after the trip*:

- **Before the trip** — recommend destinations by popularity, rating and personal interest (Top-10 without a full sort, resilient to dynamic data), with name / category / multi-keyword search.
- **During the trip** — single-target navigation and multi-stop round trips over the **real internal road network**, supporting shortest-distance, shortest-time, and mixed-transport (walking + bicycle / shuttle) shortest-time strategies; nearby facilities can be ranked by **road-network distance** for any selected location.
- **After the trip** — write and browse travel diaries with destination search, exact title lookup, full-text search and lossless compressed storage, and turn photos plus text into travel animations via AIGC.

> **The graded core is not "getting the features working" but designing the data structures ourselves, implementing the core algorithms ourselves, and comparing multiple algorithms** in complexity and measured runtime.
> Every core search, sort, graph, text-retrieval and compression algorithm is **hand-written**. Inside `src/ds/` and `src/core/` there is **no** `std::sort`, `std::priority_queue`, `std::map`, `std::unordered_map`, `std::set` or `std::string::find` standing in for a hand-written structure, and every core query goes through an index (Trie / inverted list / hash) instead of a linear scan. The red-line list lives in [AGENTS.md](AGENTS.md) and [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md).

### Status (2026-12-05)

| Area | State |
| :--- | :--- |
| Data structures & algorithms | ✅ 8 hand-written structures + 20+ algorithms, all unit-tested and benchmarked |
| Desktop UI | ✅ Integrated main window (sidebar + six pages + settings page) with a 2.84 s splash; `--module=` jumps directly to one module |
| Map rendering | ✅ Self-implemented vector tiles (zoom 13–18) + satellite pyramid + real road-skeleton extraction |
| Back end | ✅ Server-side SQLite + HTTP API (`http://47.93.87.66:8710`) with automatic offline fallback |
| Tests | ✅ `ts_tests` **149**, `test_member_b` **3282**, `test_vector_tile` **75**, `test_member_c` 5 groups + 10 benchmarks, `ts_theme_tests`, `test_llm_api` 17-provider protocol suite — all green |
| Documents | ✅ 15 process/design documents (including the collaboration plan), covering the 8 deliverables required by the course |

---

## 2. Course Requirements vs. Delivered

The 31-page course brief imposes hard constraints. Here is a point-by-point mapping.

### 2.1 Minimum dataset sizes

| Dimension | Course minimum | Delivered here | Where it lives / how it is verified |
| :--- | :--- | :--- | :--- |
| Scenic areas / campuses | **≥ 200** | **220 built-in sites** (100 scenic + 120 campus), plus a **471-attraction** catalogue for recommendation/search | `Dataset::siteCount()`, `data/raw/attractions.csv`; `ts_tests` |
| Buildings per site | **≥ 20** | **20** (campus: teaching buildings / labs / library / dorms / gym; scenic: visitor centre / viewing platform / cable-car stations / pier …) | `src/storage/dataset.cpp`; `ts_tests` |
| Facility categories | **≥ 10** | **10** (shop, restaurant, restroom, library, canteen, supermarket, café, clinic, parcel station, parking) | same as above |
| Facility instances | **≥ 50** | **52 per site** | same as above |
| Edges in the internal road graph | **≥ 200** | **348 directed arcs per site** (174 bidirectional roads expanded), **121 nodes** | same as above |
| Users | **≥ 10** | **12 demo accounts** with interest profiles, favourites and view history | `data/users/users.csv`; `test_member_b` |

> Site graphs are **directed** (junctions and buildings are vertices). Congestion is `c ∈ (0, 1]`, real speed `v = c × v₀`, with peaks at 8:00 and 18:00 to model rush hours. Besides synthetic sites, the map can **extract a real road skeleton** from Amap's road-only tile layer — the West Lake site yields 899 nodes / 989 directed edges.

### 2.2 The eight required documents

| Course deliverable | Where it is |
| :--- | :--- |
| ① Task description | [docs/01_requirements.md](docs/01_requirements.md) §1 |
| ② Functional requirements and analysis | [docs/01_requirements.md](docs/01_requirements.md) §2–§4 (use cases, non-functional requirements, traceability matrix) |
| ③ Overall design | [docs/02_architecture.md](docs/02_architecture.md) (environment, layered architecture, module split, interface contracts) |
| ④ Data structures and data dictionary | [docs/03_data_dictionary.md](docs/03_data_dictionary.md) |
| ⑤ Module design | [docs/04_routing_detail.md](docs/04_routing_detail.md), [docs/07_recommend_query_detail.md](docs/07_recommend_query_detail.md), [docs/06_member_c_design_and_test.md](docs/06_member_c_design_and_test.md), [docs/11_vector_tiles.md](docs/11_vector_tiles.md) |
| ⑥ Example runs and test results | Sections 9 and 10 below, plus the five test binaries and the benchmark tables in each design doc |
| ⑦ Evaluation and improvement | [docs/09_env_and_issues.md](docs/09_env_and_issues.md), Section 14 below |
| ⑧ User manual | Section 8 below and the user-manual chapter of [docs/06_member_c_design_and_test.md](docs/06_member_c_design_and_test.md) |

The final package (`姓名1-姓名2-姓名3/` containing `report.doc`, `run.exe`, `source_code/`, `document/`) is supported by the self-contained deployment: `build/bin/` is already populated by `windeployqt` and can be shipped as `run.exe` as-is.

---

## 3. Features

| Module | Feature | Core algorithm (all hand-written) |
| :--- | :--- | :--- |
| **Recommendation** | Rank by popularity / rating / interest; Top-10 without a full sort; dynamic updates | Hand-written **min-heap Top-K** (`O(N log K)`); hand-written median-of-three quicksort and merge sort as baselines; **indexed heap** for `O(log N)` score updates |
| | Multi-condition search with secondary filtering | Hand-written **Trie** + **inverted index (2-gram intersection)** + **chained hash table**; cost independent of candidate count |
| **Route planning** | Single-target optimal path (distance / time) | **Dijkstra** and **A\*** over a hand-written binary heap, plus an **ALT landmark lower bound** |
| | Mixed-transport shortest time (campus: walk + bicycle; scenic: walk + shuttle) | **Layered graph / state-expanded shortest path** |
| | Multi-stop round trip (start → n targets → start) | Three-way comparison: **backtracking + branch-and-bound**, **bitmask DP (Held-Karp)**, **nearest-neighbour + 2-opt** |
| **Facility lookup** | Facilities within a radius ranked by **real road distance** (straight-line is forbidden), category filter, lookup by category name | **Early-exit Dijkstra with radius pruning** (one single-source pass replaces per-target queries) + hand-written heapsort |
| **Travel diaries** | Text / image / video diaries; views count as popularity; ratings; recommendation | Hand-written **dynamic hash table** and **skip list** for exact-title lookup |
| | Destination search, exact title lookup, full-text search | **KMP / Boyer-Moore-Horspool / Aho-Corasick** + Bi-gram tokenized inverted index |
| | Compressed storage | **Huffman** (optimal prefix code) vs **LZ77** (sliding window): ratio and codec time |
| **AIGC animation** | Storyboard, stylized frames and short video from photos + text | LLM API (17 provider protocols) + FFmpeg; offline storyboard template without a key |
| **Map rendering** | Vector drawing, satellite pyramid, real road extraction | Self-implemented **TSVT vector tiles** (varint + zigzag deltas), **Zhang-Suen thinning + Douglas-Peucker + largest connected component** |

![Recommendation and search](docs/images/recommend.png)

---

## 4. Tech Stack and Architecture

| Layer | Choice | Actual usage |
| :--- | :--- | :--- |
| Language | C++17 | UTF-8 without BOM, 4-space indentation, 100-column limit |
| Build | CMake ≥ 3.20 + Ninja | 6 static libraries (3 pure C++ core libs + 3 shared internal Qt libs) + 9 default executables (1 Qt GUI + 8 CTest targets) + 6 on-demand `EXCLUDE_FROM_ALL` probes/tools |
| GUI | Qt 6 (Widgets + QGraphicsView) | One integrated window with six pages, plus a splash animation and a settings page; `--module=route|memberb|diary` still jumps to a single module |
| Networking | Qt Network (`QNetworkAccessManager`) | Shared by the storage API and AIGC calls; **no libcurl**; blocking waits only after a click, 8 s timeout |
| JSON | Qt JSON (`QJsonDocument`) | **No third-party JSON library** |
| Media | FFmpeg (CLI, optional) | MP4 when `ffmpeg` exists, otherwise a PNG frame sequence |
| Persistence | Server-side SQLite 3 + HTTP/JSON (`server/`), local CSV / `.tdat` fallback | Accounts, profiles, favourites, history and diaries on the server; attractions and graph ship with the client |
| Data collection | Python 3 standard library | `urllib` + hand-written regex; **no requests / bs4 / pandas** |
| VCS | Git + Gitee | `master` trunk, Conventional Commits, history split by module |

**Layered architecture**:

```text
+----------------------------------------------------------------------------------+
|                 Presentation (Qt 6 Widgets / QGraphicsView)                      |
|  Home · Recommend (B) · Map & navigation (A) · Diaries & AIGC (C) · AI · Profile  |
+----------------------------------------------------------------------------------+
|                          Service layer (C++ services)                            |
|   RouteService(A) | NearbyService(B) | UserService(B) | DiaryService(C)          |
+----------------------------------------------------------------------------------+
|                          Core algorithm layer                                    |
|   ShortestPathSolver: Dijkstra / A* / ALT landmarks              (A)             |
|   MultiModalSolver: layered shortest path  TspPlanner: B&B/DP/2-opt (A)          |
|   RecommendEngine: three Top-K  PoiQueryEngine: Trie+postings+hash (B)           |
|   TextSearch: KMP/BMH/AC + postings  Compression: Huffman/LZ77    (C)            |
|   MapRoadExtractor: thinning/DP/CC  VectorTile: TSVT codec        (A)            |
+----------------------------------------------------------------------------------+
|           Self-implemented data structures (no STL containers)                   |
|   ArrayList | BinaryHeap | MinHeap Top-K | IndexedTopK | DirectedGraph          |
|   HashTable (FNV-1a chaining) | SkipList | Trie (byte-level)                      |
+----------------------------------------------------------------------------------+
|                      Storage and external interfaces                            |
|  471-attraction CSV | 220-site generator | 12-user CSV | .tdat diary archive     |
|  Server SQLite (accounts / profiles / favourites / history / diaries)            |
|  LLM HTTP API | Amap tile services                                               |
+----------------------------------------------------------------------------------+
```

> **Why this split**: the core algorithm layer is fully decoupled from Qt (`travel_diary_core` / `ts_core` / `ts_recommend_core` are pure C++ static libraries), so algorithms can be driven directly by console tests and benchmarks without a GUI. That is exactly what makes the measured numbers in this repository reproducible.

---

## 5. Algorithms and Measured Comparisons

This section summarises the three main modules. Full pseudocode, complexity derivations and complete tables are in the design documents.

### 5.1 Shortest path: Dijkstra → A\* → ALT landmarks

Three implementations behind one interface; all three return identical costs (the unit test checks `lowerBound ≤ dijkstra` for every source over 121 nodes — 80 queries, all pass).

| Site | Metric | Dijkstra (μs) | A\* (μs) | A\* + landmarks (μs) | Pops D/A/L | A\* speed-up | Landmark speed-up |
| :--- | :--- | ---: | ---: | ---: | :---: | ---: | ---: |
| West Lake | distance | 3.05 | 1.61 | 1.50 | 58/15/8 | 1.90× | 2.03× |
| West Lake | time | 11.07 | 9.31 | 7.08 | 60/47/27 | 1.19× | **1.56×** |
| Emei Mountain · East | distance | 3.12 | 1.72 | 1.53 | 61/17/8 | 1.81× | 2.04× |
| Wuyuan · South campus | time | 11.21 | 9.43 | 7.58 | 63/51/32 | 1.19× | 1.48× |
| Xiamen Univ. · South campus | distance | 3.52 | 2.08 | 1.55 | 60/19/9 | 1.70× | 2.27× |

*(5 sites × 2 metrics × 300 random queries each; 8 landmarks by default, table build ≈ 0.26 ms on 121 nodes, shared by all subsequent queries)*

Key result: **under the time metric, pops drop from 47–51 to 27–32 and the speed-up rises from 1.19× to 1.46–1.57×**. The optimistic weights keep the bound valid at any time of day, so **the table never has to be rebuilt as the clock moves**.

### 5.2 Mixed transport: layered graph

State = (node, transport layer). Layer 0 is slow (walking), layer 1 is fast (bicycle / shuttle); moving along an edge costs that layer's real time, switching layers costs a transfer penalty. West Lake, parking lot → viewing platform:

| Time | Congestion | Walk only | Mixed | Speed-up |
| :--- | ---: | ---: | ---: | ---: |
| 03:00 | 0.000 | 294.9 s | 179.1 s | 39.3% |
| 08:00 | 1.000 | 415.9 s | 258.8 s | 37.8% |
| 12:00 | 0.001 | 295.1 s | 179.1 s | 39.3% |

Rush hour stretches the same path by **41%**, yet the mixed plan still beats walking — the layered graph is genuinely exploiting "detour to go faster".

### 5.3 Multi-stop tour: three algorithms

**Metric space** (real road network, triangle inequality holds):

| k | Branch & bound | Held-Karp | NN + 2-opt | Optimum |
| :---: | ---: | ---: | ---: | ---: |
| 5 | 18.1 μs / 147 nodes | 5.1 μs | 1.0 μs | 2352.8 m |
| 9 | 1547.6 μs / 2735 | 189.2 μs | 2.2 μs | 2660.6 m |
| 13 | 315602.5 μs / 309937 | 4734.4 μs | 3.3 μs | 3347.4 m |

**Asymmetric digraph** (60-node random one-way network, triangle inequality broken):

| k | Branch & bound | Held-Karp | 2-opt | 2-opt gap |
| :---: | ---: | ---: | ---: | ---: |
| 6 | 16.7 μs | 6.0 μs | 1.0 μs | +15.92% |
| 10 | 4413.4 μs | 231.0 μs | 2.7 μs | +20.29% |
| 12 | 34846.8 μs | 1313.2 μs | 2.9 μs | +20.12% |

Conclusions: ① `k ≤ 10` puts branch-and-bound and Held-Karp in the same league; as `k` grows, `O(2^k·k²)` clearly beats super-exponential growth (26× at k=12, 67× at k=13), but Held-Karp's memory grows exponentially and becomes infeasible past `k > 18`. ② Heuristics are 3–4 orders of magnitude faster but their quality depends on instance structure (0% gap on metric instances, 15%–31% on asymmetric ones). ③ Engineering choice: **the UI defaults to branch-and-bound (milliseconds and optimal for k ≤ 12) and switches to 2-opt past 12 stops with an "approximate result" notice**.

> **Lesson learned**: the classic 2-opt delta `Δ = d[a][c] + d[b][e] − d[a][b] − d[c][e]` **only holds for symmetric matrices**. Our cost matrices can be asymmetric (one-way streets, time-dependent congestion); applying the formula produced costs *below the optimum*, even negative (measured −193402 at k=6). The fix is to **re-evaluate the whole tour after each tentative reversal** and roll back if it does not improve.

### 5.4 Top-K recommendation: three sorting strategies

The course explicitly requires "users only look at the top 10, so don't sort everything". Three implementations behind one interface:

| Dataset | Algorithm | Comparisons | Time (μs) |
| :--- | :--- | ---: | ---: |
| 471 real attractions | min-heap partial sort | 529 | 20.2 |
| 5,000 synthetic | min-heap partial sort | 5,284 | 407.0 |
| 5,000 synthetic | quicksort (full) | 30,438 | 727.0 |
| 5,000 synthetic | merge sort (full) | 55,014 | 753.0 |
| 50,000 synthetic | min-heap partial sort | 50,362 | 3,879.0 |
| 50,000 synthetic | quicksort (full) | 383,672 | 8,133.0 |

All three produce identical Top-10 lists (`crossCheck = 0`), but the min-heap needs only **1/7.6** of the comparisons and does not blow up with N. Dynamic updates go through an **indexed heap + hash slot**: one score change is `O(log N)`, Top-K is `O(k log N)`, no full re-sort.

### 5.5 Multi-keyword query: index vs. linear scan

| Candidates | Method | Scanned | Time (μs) | Hits |
| ---: | :--- | ---: | ---: | ---: |
| 459 | index | **0** | 5.0 | 36 |
| 459 | linear scan (baseline) | 459 | 9.0 | 36 |
| 5,000 | index | **0** | 117.0 | 385 |
| 50,000 | index | **0** | 1,149.0 | 3,847 |
| 50,000 | linear scan (baseline) | 50,000 | 1,394.0 | 3,847 |

**The index path scans exactly 0 candidates** (posting-list intersection only), which is the direct evidence for "queries must not degrade to O(n)". Trie prefix lookup stays at 0.012–0.056 μs even with 50,000 hits.

### 5.6 Diaries: retrieval and compression

| Task | Algorithm | Scale | Time | Result |
| :--- | :--- | :--- | ---: | :--- |
| Exact title lookup | hand-written hash table | 2,000 entries × 2,000 queries | 0.31 ms | 2,000/2,000 hits |
| Exact title lookup | hand-written skip list | same | 0.66 ms | 2,000/2,000 hits |
| Top-10 recommendation | min-heap partial sort | 5,000 entries → top 10 | 0.05 ms | top-1 heat 9,998 |
| Top-10 recommendation | quicksort (full) | 5,000 entries | 1.81 ms | same |
| Full-text "gingko photography" | inverted index | 800 entries | 0.19 ms | 48 hits |
| Full-text | sequential KMP | 800 entries | 0.73 ms | 48 hits |
| Full-text | Boyer-Moore-Horspool | 800 entries | 0.37 ms | 48 hits |
| Full-text | Aho-Corasick | 800 entries | 1.55 ms | 48 hits |
| Lossless compression | Huffman | 16,490 B text | 0.26 ms | 11,915 B (72.3%, checksum PASS) |
| Lossless compression | LZ77 | 16,490 B text | 0.13 ms | 1,016 B (6.2%, checksum PASS) |

All four search algorithms return the same 48 entries, but **the inverted index is ~4× faster than running KMP per keyword**, and the gap widens with more keywords and more diaries. Aho-Corasick only wins when matching many patterns in one pass.

---

## 6. Map Rendering (the "during the trip" core)

The flat map went through a full rewrite. The early version downloaded one fixed set of 256 px raster tiles per site; zooming only stretched them, so pixels were inevitable. It now **generates vector tiles at runtime**:

1. **TSVT v1, a self-implemented binary format**: magic `TSVT`, extent 4096, varint + zigzag delta coordinates, layered (roads / buildings / water / labels); a typical tile is a few KB.
2. **Generated on demand**: `TileSource::buildTile()` builds directly from the in-memory `DirectedGraph`, `chooseTileZoom()` derives zoom 13–18, memory LRU + disk cache back it.
3. **Screen-constant widths and font sizes**: `px(scenePx) = scenePx / viewScale`, so roads do not fatten and text does not grow when zooming.
4. **Automatic label placement**: greedy by rank, no overlapping boxes.
5. **Satellite pyramid**: `layoutRasterGrid()` picks `spanX/spanY` (≤10×8) from the visible rect and `mpp = metersPerPixel(lat, zoom)`, so zooming switches level instead of stretching.
6. **Real road extraction**: from Amap's road-only layer (transparent background + coloured roads) — alpha mask + local width estimate → morphological closing → **Zhang-Suen thinning** → junction clustering + skeleton tracing + **Douglas-Peucker** → **BFS largest connected component**, then POIs mounted on real junctions, yielding a graph that is "100% on the real streets".

![Map and navigation](docs/images/routing.png)

> Pitfalls fixed along the way: ① vector scene coordinates are `(x, -y)` while the raster world rect is `(0,0,W,H)`; mixing them inflated the world rect and pushed all geometry out of view (symptom: "blank map with only dots"). ② The placeholder-tile heuristic (low unique colours + dominant colour) **wrongly rejected the road layer** — road tiles are mostly transparent by nature; dropping them meant the stitched image never completed and real-road extraction never fired. ③ `RouteService::graph_` is a member object, so switching sites rebuilds it **in place with the same address**; cache invalidation must therefore also carry a `graphKey`.

---

## 7. Repository Layout

```text
travel_system/
├── CMakeLists.txt                    # top-level build (6 static libs + 9 default targets + 6 on-demand probes/tools)
├── run.bat / run.sh                  # one-click launch (Windows / Git Bash · Linux · macOS)
├── 启动智游系统.vbs                    # silent launcher
├── 启动管理员前后端.bat                 # launch backend, web community/admin, and Qt client
├── 智游·个性化旅游系统.lnk             # Windows shortcut (generated at build time, gitignored)
├── server/                           # storage server and web frontends (Python 3 stdlib + SQLite)
│   ├── server.py                     # HTTP/JSON API + token auth + table access
│   ├── schema.sql                    # schema (WAL, foreign keys, cascade deletes)
│   ├── travel-system.service         # systemd unit
│   ├── deploy.sh                     # one-shot deploy (upload + install + restart + check)
│   └── web/                          # landing page, community hub, and admin console
├── config/
│   ├── server.json                   # server address (--server > env var > this file > default)
│   └── workbuddy.example.json        # example WorkBuddy local bridge config
├── resources/                        # app icon, Windows RC file, and workbuddy.qrc
├── AGENTS.md                         # repository-level rules and red lines
├── docs/
│   ├── README.md                     # documentation index and repo-cleanup notes
│   ├── images/                       # README screenshots
│   ├── AI_COLLABORATION_PLAN.md      # 3-person plan: split, milestones, document matrix
│   ├── 01_requirements.md            # requirements and use cases
│   ├── 02_architecture.md            # overall design and interface contracts
│   ├── 03_data_dictionary.md         # data structures and data dictionary
│   ├── 04_routing_detail.md          # routing design and algorithm comparison
│   ├── 05_llm_evaluation.md          # LLM comparison and competitor analysis
│   ├── 06_member_c_design_and_test.md# diaries / search / compression / AIGC
│   ├── 07_recommend_query_detail.md  # recommendation / search / nearby
│   ├── 09_env_and_issues.md          # environment setup and issue log
│   ├── 10_server_storage.md          # server storage: design, schema, deploy, rollback
│   ├── 11_vector_tiles.md            # vector tiles and map rendering
│   ├── 12_splash_animation.md        # splash "AI route network": layers, timeline, startup policy
│   ├── 13_app_settings.md            # settings page and local preferences: splash policy, UI scale, shortcuts
│   ├── 14_ui_redesign.md             # UI redesign: deep-sea → aurora theme and token system
│   ├── 15_dark_mode.md               # Dual theme: light softening, dark mode, semantic colour rewriting
│   ├── 16_performance.md             # Responsiveness: streaming chat, tile governance, faster startup
│   ├── 17_comment_reactions.md       # Comment like/dislike and one-level replies: anchor pills, one vote per user
│   ├── 18_admin_console.md           # Admin mode: web console + Qt console + moderation API
│   └── 19_interaction_notifications.md # Like/reply notifications delivered as direct messages
├── data/
│   ├── README.md                     # field dictionary, provenance, reproduction
│   ├── raw/                          # attraction pipeline: SPARQL → enrich → CSV (471 rows)
│   ├── diaries.tdat                   # diary archive (offline fallback)
│   └── users/users.csv               # 12 demo accounts (digests only)
├── scripts/
│   ├── crawler/                      # data collection and validation (Python 3, stdlib only)
│   ├── create_root_shortcut.ps1      # creates the root Windows shortcut post-build
│   └── start_workbuddy_bridge.bat    # manual WorkBuddy bridge launcher
├── tools/
│   ├── seed_users.cpp                # generates the initial user dataset (on-demand target)
│   ├── remote_check.cpp              # end-to-end storage self-check (on-demand target)
│   ├── fake_llm_server.py            # local mock streaming LLM server
│   └── workbuddy_bridge.mjs          # local WorkBuddy reverse-proxy bridge
├── include/                          # public headers (contract layer)
│   └── common/  ds/  core/  services/  storage/  aigc/  ui/
├── src/                              # implementations mirroring include/
│   ├── ds/ core/ services/ storage/ aigc/
│   └── ui/                           # main window, map, vector tiles, diary, auth, profile, splash, settings
└── tests/                            # unit tests, probes, and benchmarks
    ├── test_core.cpp                 # member A: graph and routing
    ├── test_member_b.cpp             # member B: recommend/search/nearby/users
    ├── test_member_c.cpp             # member C: search/compression/diary
    ├── test_itinerary_agent.cpp      # executable itinerary agent (OPTW solver + parser)
    ├── test_theme.cpp                # dual-theme semantic colour rewriting
    ├── test_llm_api.cpp              # 17-provider request/response protocol
    ├── test_tile_cache.cpp           # disk tile-cache LRU eviction
    ├── test_vector_tile.cpp          # vector tile codec, zoom derivation, style monotonicity
    ├── test_admin_backend.py         # admin console and platform full-stack tests (11 groups)
    ├── test_notifications.py         # like/reply DM notifications (24 checks)
    ├── bench_routing.cpp             # batch routing benchmark (EXCLUDE_FROM_ALL)
    └── *_probe.cpp                   # manual probes: stream / anchor / workbuddy (EXCLUDE_FROM_ALL)
```

Code size: **103 source files, ~36,000 lines** across `src` + `include` + `tests` + `tools` + `server`.

---

## 8. Build and Run

> Every command below was verified on **Windows 11 + Qt 6.11.1 (mingw_64) + MinGW-w64 GCC 13.1 + CMake 3.30 + Ninja**. Linux with GCC 11+ works the same way.

### 8.1 Prerequisites

| Dependency | Version | Notes |
| :--- | :--- | :--- |
| Compiler | GCC 11+ / MSVC 2022 / Clang 14+ | C++17 required |
| CMake | ≥ 3.20 | 3.30+ recommended |
| Qt | 6.2+ (Widgets / Gui / Core / Network) | **Optional**: the GUI target is skipped, core libraries and tests still build |
| Ninja | any | MinGW Makefiles also works |
| Python | 3.9+ (data scripts and server only) | Standard library only, no pip |

> **Important**: on Windows, Qt programs must be built with **the same MinGW toolchain Qt was built with**. A different g++ fails with `undefined reference to '__imp___argc'` (incompatible `libQt6EntryPoint.a`).

### 8.2 Build

```bash
git clone https://gitee.com/chen-yexiang/travel_system.git
cd travel_system

# Core libraries and tests only (no Qt needed)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTS_BUILD_GUI=OFF
cmake --build build

# Full build including the Qt GUI; adjust the Qt path to your machine
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="D:/Qt/6.11.1/mingw_64" \
      -DCMAKE_CXX_COMPILER="D:/Qt/Tools/mingw1310_64/bin/g++.exe"
cmake --build build
```

### 8.3 One-click launch (recommended)

No PATH setup and no need to enter `build/bin/`:

| Case | File / command | Effect |
| :--- | :--- | :--- |
| Windows shortcut (best) | double-click `智游·个性化旅游系统.lnk` | Custom icon, launches the integrated desktop app with no console window |
| Windows silent launcher | double-click `启动智游系统.vbs` | Silent launch; builds automatically when missing |
| Windows script | `run.bat` / `run.bat memberb` / `run.bat --module=memberb` | Integrated window or pass-through to one module |
| Git Bash / Linux / macOS | `./run.sh` / `./run.sh memberb` | Same as above |

The scripts: ① locate CMake / Ninja / MinGW / Qt and perform one Release build if `build/bin/travel_system.exe` is missing; ② launch from the repository root so relative `data/` paths resolve; ③ only modify the current process environment — **no system changes, no administrator rights**.

> `CMakeLists.txt` runs `windeployqt` after building the GUI target, copying the Qt runtime, the platform plugin (`platforms/qwindows.dll`), image and TLS plugins, and the MinGW runtime (`libgcc_s_seh-1.dll`, …) into `build/bin/`. That directory is **self-contained** and can be shipped directly as the course's `run.exe`.

### 8.4 Manual run

```bash
# Five test binaries
./build/bin/ts_tests.exe          # member A: graph & routing, 149 assertions
./build/bin/test_member_b.exe     # member B: recommend/search/nearby/users, 3,282 assertions + benchmarks
./build/bin/test_member_c.exe     # member C: search/compression/diary, 5 groups + 10 benchmarks
./build/bin/test_vector_tile.exe  # vector tiles & map quality helpers, 75 assertions
./build/bin/test_llm_api.exe      # 17 LLM provider protocols
./build/bin/ts_bench.exe          # member A: batch routing benchmark, CSV output

# Desktop app
./build/bin/travel_system.exe                     # first launch plays a 2.84 s splash; later launches go straight to login (guest mode available)
./build/bin/travel_system.exe --no-splash         # skip the splash for this run
./build/bin/travel_system.exe --splash            # force it for this run (does not consume the "first launch" chance)
./build/bin/travel_system.exe --reset-splash      # clear "already played", so the next launch counts as first
./build/bin/travel_system.exe --module=route      # map and navigation
./build/bin/travel_system.exe --module=memberb    # recommend / query / nearby / users (4 tabs)
./build/bin/travel_system.exe --module=diary      # diary community / compression / AIGC

# Automated acceptance and screenshots
./build/bin/travel_system.exe --module=route --demo --shot ui.png       # plan a sample route and screenshot
./build/bin/travel_system.exe --module=memberb --demo --shot-dir shots/ # drive all 4 tabs and screenshot each
./build/bin/travel_system.exe --module=route --layer sat --zoom-steps 6 # satellite map, zoom in 6 steps
./build/bin/travel_system.exe --module=route --focus "西湖,30.2528,120.1415"  # locate a spot by real coordinates

# Login / profile
./build/bin/travel_system.exe --auth=register --shot reg.png          # land on the register tab
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --page=5        # log in and jump to the profile page (custom avatar)
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --page=6        # jump to Settings: splash policy / UI scale / shortcuts
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --remember      # remember the account for next launch
./build/bin/travel_system.exe --forget-login                          # clear the remembered token

# Region filters
./build/bin/travel_system.exe --page=1 --region=浙江省                 # recommendation limited to Zhejiang (province → city)
./build/bin/travel_system.exe --page=1 --region=浙江省/杭州市           # city level
./build/bin/travel_system.exe --module=route --region=杭州市            # narrow the map's site list by city

# Storage self-check
./build/bin/remote_check.exe --server=http://47.93.87.66:8710         # register → profile → diary → read back
```

### 8.5 Server storage

Accounts, profiles, favourites, history and diaries default to `http://47.93.87.66:8710`. Address precedence:
`--server=<url>` > `TS_SERVER_URL` > `config/server.json` > compiled-in default.

```bash
./build/bin/travel_system.exe --module=memberb                                  # default server
./build/bin/travel_system.exe --module=diary --server=http://127.0.0.1:8799     # local dev server
TS_SERVER_URL=http://127.0.0.1:9 ./build/bin/travel_system.exe --module=diary   # force local-only mode

python server/server.py --host 127.0.0.1 --port 8799 --db /tmp/travel.db        # run a server locally
```

When the server is unreachable the client silently falls back to `data/users/users.csv` and `data/diaries.tdat`, so the UI never blocks. Deployment, schema, migration and rollback are documented in [docs/10_server_storage.md](docs/10_server_storage.md).

### 8.6 Splash animation and machine-local settings

![Splash animation: AI-computed route network](docs/images/splash.png)

Startup plays a 2.84 s splash, "AI-computed route network": a scan wave lights up 15 city nodes from west to east, the AI lays out two dashed alternatives, converges them into one glowing trunk line (Kunming → Chengdu → Lanzhou → Xi'an → Zhengzhou → Wuhan → Hangzhou → Beijing), and a cursor runs to the end before the card fades upward into the login page. It is a **single self-painted `QWidget`** (`src/ui/splash_screen.cpp`) with no image assets; click or press `Esc` to skip. `--shot`, `--demo` and `--module=*` skip it by default so acceptance screenshots never capture it.

The default policy is **first launch only**. The gear in the personal-centre header (or "Local settings" on the logged-out card) changes it:

| Setting | Options | Notes |
| :--- | :--- | :--- |
| Splash animation | First launch only (default) / Every launch / Never | "Preview once" replays it without consuming the first-run chance; "Reset to first launch" clears the played flag |
| UI scale | 90% / 100% (default) / 110% | Whole-window scaling — fonts, spacing and icons together; takes effect after a restart (one-click restart provided) |
| Keyboard shortcuts | read-only | `Ctrl+1…6` switches pages, `Ctrl+P` opens Settings, `Esc` skips the splash |
| Remember sign-in | on / off | Shares the preference and token with the login page's "Remember me" |
| Account data location | read-only | Absolute paths of `users.csv` and `avatars/`, with a button to open the folder |

The badge in the top-right corner shows **which data source was actually used** this run (green "Server data" / blue "Local data") — with a server configured but unreachable, the client falls back to the local CSV and the badge turns blue. Preferences live in `QSettings` (`TravelAI` / `ZhiYou`, keys `app/splash/*`, `app/ui/scale`) and are **per machine, not per account**, so switching users or losing the server changes nothing. See [docs/12_splash_animation.md](docs/12_splash_animation.md) and [docs/13_app_settings.md](docs/13_app_settings.md).

![Personal centre · Settings](docs/images/settings.png)

Profile avatars are **user-customizable**: pick an image from the avatar or its "Change" button, and it is centre-cropped to a square, scaled to 256×256 and stored as `data/users/avatars/u<uid>.png`, displayed as a circle with an initial-letter fallback; "Restore default" deletes the PNG. The avatar lives in a local file keyed by uid and is **deliberately not written into `users.csv`**, because in server mode startup rebuilds the in-memory user table from server profiles and would overwrite any extra column.

### 8.7 Data preparation and AIGC configuration

```bash
python scripts/crawler/fetch_attractions.py build   # rebuild the CSV offline from JSON (seconds, deterministic)
python scripts/crawler/validate_data.py             # data self-check (encoding/counts/dedup/coordinates/fields)
./build/bin/seed_users.exe data/users/users.csv     # regenerate the 12 demo accounts (password demo1234)
```

AIGC needs an LLM API key. **Never hard-code or commit a key** — inject it through provider-specific
environment variables (the three that also accept a base URL can point at a local stub or a proxy, handy for
verification):

```bash
export OPENAI_API_KEY="sk-..."                        # OpenAI
export OPENAI_BASE_URL="http://127.0.0.1:18080"        # optional: override the endpoint base URL
export GEMINI_API_KEY="..." GEMINI_BASE_URL="..."      # or Anthropic / DeepSeek / Kimi / Zhipu / Qwen …
```

A git-ignored `config/secrets.json` is also supported (`provider` / `api_key` / `api_base_url` / `chat_model`);
it takes precedence over the environment. Without a key the AI chat reports "missing key" inline and opens the
key panel, while diary AIGC degrades to an **offline storyboard template**, so the UI and tests still run end
to end.

> The demo password is `demo1234` for every account. The CSV stores only a digest ("FNV-1a, 1024 rounds, per-user salt") — **never plaintext**.

### 8.8 Responsiveness: streaming chat and startup tracing

AI chat is **streamed** (SSE deltas rendered as they arrive). While generating, the send button turns into a
red "停止 ■" so the reply can be stopped at any time with the text received so far kept on screen. Repeating
the same question hits the local LRU reply cache, shown as "本地缓存（零计费）" on the badge; 429 / 5xx /
network-level failures retry with exponential backoff (badge appends "重试 N 次"). The window stays fully
interactive during generation.

Startup tracing is off by default; one environment variable prints per-stage milliseconds:

```bash
TRAVEL_TRACE_STARTUP=1 ./build/bin/travel_system.exe --no-splash   # cold start breakdown
```

Measured cold start (to an operable first screen) dropped from 1654 ms to about 985 ms: only the two pages
needed for the first screen are built at launch, the remaining four are warmed up one by one after the first
screen settles (yielding the event loop between pages), so every page switch is instant. The tile disk cache
gained LRU eviction (cap 8000 tiles, pruned to 70% when exceeded) instead of growing without bound.
Design, the five control experiments and pitfalls: [docs/16_performance.md](docs/16_performance.md).

### 8.9 Likes, dislikes and replies on diary reviews

Every review in the diary detail view carries **👍 / 👎 / reply** pills:

- **One vote per user**: tapping the same pill again cancels it, tapping the opposite one moves the vote
  (like and dislike are mutually exclusive); an account is required, with an inline prompt when missing;
- **Replies**: tapping "reply" shows "replying to @someone" above the input (cancellable). Replies hang under
  the top-level review as a single-level thread and **do not count as a rating** (only top-level reviews feed
  the average score);
- **Counts and "how I voted" persist**: offline into `data/diaries.tdat` (archive raised to v4, v3 files still
  readable with comment ids auto-assigned), online into the server `comment_reactions` table.
- **Interaction notifications**: when someone likes or replies to your review, a `🔔` notice lands in your
  "traveller DMs" (the sender is that person, so you can answer right there); dislikes never notify, and
  like→cancel→like is collapsed into one message per hour. See
  [docs/19_interaction_notifications.md](docs/19_interaction_notifications.md).

The pills are rich-text anchors: href generation and parsing share one protocol in
`include/ui/comment_action.h`, and `build/bin/anchor_probe.exe` verifies both "clickable" and
"understood after click" (19 checks).
Design, the five pitfalls and the server migration: [docs/17_comment_reactions.md](docs/17_comment_reactions.md).

---

## 9. Tests and Verification

```bash
ctest --test-dir build --output-on-failure   # run all eight CTest targets
```

| Target | Coverage | Result |
| :--- | :--- | :--- |
| `ts_tests` | directed graph / shortest path / A\* / ALT bounds / layered graph / three TSP algorithms / permission model | **149 passed, 0 failed** |
| `test_member_b` | Trie / inverted index / hash / three Top-K algorithms / nearby / multi-user / attraction import | **3,282 passed, 0 failed** |
| `test_member_c` | hash table, skip list, KMP / BMH / AC, Huffman / LZ77, diary service end to end, comment like/dislike and one-level reply persistence (own counter, works under Release) | 6 groups PASS + 10 benchmarks |
| `test_vector_tile` | TSVT round trip, invalid input, zoom derivation, style monotonicity, `graphKey` cache invalidation, stitch-origin alignment, long edges crossing tiles, network extraction (closed loops / dashed-trail bridging / patch stitching / hairpin bends), unique scenic coordinates | **100 passed, 0 failed** |
| `ts_theme_tests` | Semantic colour mapping for both themes, idempotency guard, round-trip stability | **all passed** |
| `test_llm_api` | request/response protocol for 17 LLM providers; SSE delta parsing for all three shapes, stream/non-stream request parity, reply cache with failures never cached, retryable-status rules | **17 groups PASS** |
| `test_itinerary_agent` | executable itinerary agent: OPTW solver and dual-mode constraint parser | **all passed** |
| `test_tile_cache` | tile cache LRU eviction: no pruning under cap, prune to 70% over cap, never prune all, oldest first, newest kept (default cap 3,000 files) | **8 passed** |

`stream_probe` (not part of ctest; start `tools/fake_llm_server.py` first) verifies the streaming path:
incremental delivery, accumulated text equal to the final reply, and **the main thread never blocked while
generating** (50 ms heartbeat, no gap above 300 ms).

Two full-stack scripts spin up their own temp SQLite on a random port (never touching the production DB):

```bash
python tests/test_notifications.py     # like/reply → direct-message notifications, 24 checks
python tests/test_admin_backend.py     # admin / banned words / DMs / live sync regression, 11 groups
```

The tests need no network (the LLM test only builds and parses protocol payloads), no GUI and no server, so they run on a clean machine or in CI.

---

## 10. Roadmap

| Phase | Time | Goal | Status |
| :--- | :--- | :--- | :---: |
| 1. Requirements and contracts | 2026.9 | Requirements, architecture, frozen `include/` contracts, data collection | ✅ 471 attractions + 220-site generator + 12 users |
| 2. Data structures and algorithms | 2026.10 | MinHeap, Trie, HashTable, graph, Dijkstra/A\*, TSP, KMP/AC, Huffman/LZ77 | ✅ 8 structures + 20+ algorithms, all tested and benchmarked |
| 3. Integration and Qt UI | 2026.11 | Multi-user, recommend/search, map navigation, nearby, diary community | ✅ One integrated window, six pages, all wired to the real back end |
| 4. AIGC and comparisons | 2026.12 | Animation, algorithm benchmarks, LLM comparison | 🟡 Storyboard + 25 fps rendering done (with offline fallback); evaluation draft exists |
| 5. Server-side storage | 2026.12 | Move accounts/profiles/favourites/history/diaries to a server, keep fallback | ✅ `server/` + `RemoteStore`; deployed, 12 accounts and 30 diaries migrated |
| 6. Map rendering rewrite | 2026.12 | Vector tiles, satellite pyramid, real road extraction | ✅ TSVT tiles + on-demand zoom 13–18 + road skeleton |
| 7. Visual redesign and splash | 2026.12 | Deep-sea → aurora design tokens, splash animation, settings page, custom avatars | ✅ Same layout, new skin + 2.84 s self-painted splash + machine-local preferences |
| 8. Documents and packaging | before 2027.1 | 8 documents, `report.doc`, packaged `run.exe` | ⬜ Not started |

---

## 11. Team

| Member | Responsibilities | Core modules | Lead author of |
| :---: | :--- | :--- | :--- |
| **A (lead)** | Architecture, interface contracts, mainline merges, map rendering, packaging | Directed graph, Dijkstra/A\*/ALT, layered routing, multi-stop TSP, vector tiles and road extraction | Overall design, routing design, map rendering, `report.doc` |
| **B** | Data engineering, multi-user management, recommendation and search | Top-K min-heap, Trie, inverted index / hash, early-exit Dijkstra | Requirements and use cases, data dictionary, recommendation design |
| **C** | Diary community, full-text search and compression, AIGC and testing | Dynamic hash table, skip list, KMP/BMH/AC, Huffman/LZ77, AIGC integration | Diary/compression/AIGC design, LLM evaluation, testing and user manual |

Interface boundaries are detailed in [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md).

---

## 12. Conventions

### 12.1 Branches

| Branch | Purpose |
| :--- | :--- |
| `master` | Compilable, demo-ready releases only; force push forbidden |
| `dev` | Daily integration branch, full-team sync at least weekly |
| `feat/<member>-<module>` | Personal feature branches (e.g. `feat/a-routing`) |
| `fix/<issue>` | Bug-fix branches |

### 12.2 Commit messages (Conventional Commits)

```text
feat(routing): layered shortest-time strategy for walking + shuttle
perf(recommend): switch Top-10 to a min-heap partial sort with benchmarks
fix(diary): out-of-bounds crash when decoding an empty Huffman stream
docs(plan): refresh the three-person AI collaboration plan
test(vector-tile): cover graphKey cache invalidation
```

### 12.3 Red lines

1. **No O(n) core queries**: attractions, facilities and diaries must go through an index, never a linear scan.
2. **Core structures must be hand-written**: `src/ds/` and `src/core/` may not use `std::sort`, `std::priority_queue`, `std::unordered_map`, `std::map`, `std::set` or `std::string::find` as substitutes.
3. **At least two algorithms per core feature**: multiple implementations behind one interface, for complexity analysis and measured comparison.
4. **Contracts first**: define structs and interfaces in `include/`, review, then implement in `.cpp`.
5. **Memory safety**: business objects use smart pointers; hand-written structures implement the Rule of Five.
6. **Every hand-written structure/algorithm file** states its purpose, time complexity, space complexity and boundary conditions at the top.

---

## 13. Documents

| Document | Content | Status |
| :--- | :--- | :---: |
| [docs/README.md](docs/README.md) | Documentation index and repository-cleanup notes | ✅ |
| [AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md) | Three-person plan: goals, architecture, split, milestones, document matrix | ✅ |
| [01 Requirements and use cases](docs/01_requirements.md) | Background, use-case diagram and descriptions, non-functional requirements, traceability | ✅ |
| [02 Overall design](docs/02_architecture.md) | Goals and hard constraints, layered architecture, key structures, interface contracts | ✅ |
| [03 Data structures and data dictionary](docs/03_data_dictionary.md) | Data layers, CSV field dictionary, structure specs, size checklist | ✅ |
| [04 Routing design](docs/04_routing_detail.md) | Dijkstra/A\*/layered graph/TSP pseudocode, complexity, measurements | ✅ |
| [05 LLM evaluation](docs/05_llm_evaluation.md) | Cross-model comparison, required developer skills, competitor analysis | 🟡 Draft |
| [06 Diaries / search / compression / AIGC](docs/06_member_c_design_and_test.md) | Module design, benchmarks, user manual | ✅ |
| [07 Recommendation / query / nearby](docs/07_recommend_query_detail.md) | Pseudocode, complexity table, measurements, boundary conditions | ✅ |
| [09 Environment and issues](docs/09_env_and_issues.md) | Setup, configuration, common build and link problems | ✅ |
| [10 Server storage and deployment](docs/10_server_storage.md) | Schema, API list, deploy commands, verification, rollback | ✅ |
| [11 Vector tiles and map rendering](docs/11_vector_tiles.md) | TSVT format, zoom strategy, render pipeline, road extraction, measurements | ✅ |
| [12 Splash animation "AI-computed route network"](docs/12_splash_animation.md) | Layered artwork, 2.84 s timeline, integration, startup policy, pitfalls | ✅ |
| [13 Personal-centre settings and local preferences](docs/13_app_settings.md) | Settings layout, three splash policies, UI scaling, shortcuts, storage keys, verification | ✅ |
| [14 UI visual redesign](docs/14_ui_redesign.md) | Deep-sea → aurora theme, design tokens, self-painted panels, control rules, per-page roll-out | ✅ |
| [15 Dual theme: light softening and dark mode](docs/15_dark_mode.md) | Semantic colour rewriting, idempotence guard, event interception, rich-text and map blind spots, 10 pitfalls | ✅ |
| [16 Responsiveness](docs/16_performance.md) | Streaming chat over three SSE protocols, reply cache, exponential backoff, tile LRU, startup 1654 → 985 ms | ✅ |
| [17 Comment like / dislike / reply](docs/17_comment_reactions.md) | Rich-text anchor pills, one vote per user with like-dislike exclusion, one-level threads, server migration pitfalls, four bugs | ✅ |
| [18 Admin mode](docs/18_admin_console.md) | Web admin console + Qt console, ban/mute, comment moderation, banned words and audit trail | ✅ |
| [19 Interaction notifications](docs/19_interaction_notifications.md) | Like/reply events reuse direct messages, dedupe windows, nested-reply recipient rules, unread badge and amber bubbles | ✅ |
| [data/README.md](data/README.md) | Provenance and licensing, field dictionary, coverage and known gaps | ✅ |

---

## 14. Evaluation and Improvements

**What went well**

- The core algorithms are fully decoupled from Qt, so every algorithm is driven directly by console tests and benchmarks, and all measurements are reproducible.
- Every core feature keeps ≥2 algorithms and states *why* one was chosen, instead of just stacking implementations.
- Every hard-won lesson is written down in the docs and in `AGENTS.md` (asymmetric cost matrices must not use the symmetric 2-opt delta, the placeholder heuristic must not be applied to the road layer, vector and raster coordinate spaces must not be mixed).

**Known gaps**

1. **Synthetic sites still dominate**: of the 220 built-in sites, only those explicitly focused with `--focus` extract a real road network; the rest use the procedural graph. Popular sites' road networks should be pre-generated and shipped.
2. **Road extraction depends on an external tile service**: offline it degrades to the synthetic graph, and "this site has no road network" is not prominent enough yet.
3. **TSP UI ceiling**: branch-and-bound switches to a heuristic past k=12; "2-opt for the initial tour + branch-and-bound refinement" could get closer to optimal.
4. **The server is a single-node SQLite**: fine for a course demo and 12 users, but high write concurrency would need PostgreSQL or a write queue.
5. **AIGC needs an external API**: offline degradation only yields template storyboards, so video quality is limited.

**Next**

- Ship pre-generated real road networks for popular sites;
- Wire the `bench_routing` batch benchmark into CI to catch algorithm regressions;
- Finish `report.doc` and the user manual, then package for acceptance.

---

## 15. Comparison with Existing Products

| Dimension | Amap / Mafengwo / Xiaohongshu | Zhiyou (this project) |
| :--- | :--- | :--- |
| **End-to-end coverage** | Guides, navigation and travelogues live in different apps | One loop: **before → during → after the trip** |
| **Inside-site navigation** | City-road oriented; weak on campus bicycle lanes, fixed shuttle routes and time-varying congestion | Modelled as an **internal directed graph**, with mixed walk/bicycle/shuttle shortest time and multi-stop optimal tours |
| **Algorithm transparency** | Black-box recommendations, not switchable | **Fully transparent hand-written algorithms**, switchable and measurable live |
| **Offline capability** | Heavily cloud-dependent | Pure C++17 + Qt 6 locally, **Huffman / LZ77 lossless archive**, zero-dependency `run.exe` |
| **AIGC experience** | Mostly static text and images | One-click storyboard and playable **personalized travel animation** from diary content |

The 5-dimension LLM comparison and the "what skills are needed to build a system with LLMs" summary are in [docs/05_llm_evaluation.md](docs/05_llm_evaluation.md).

---

## 16. Contributing

1. Fork the repository and switch to `dev`.
2. Create a `feat/<module>-<summary>` branch.
3. Follow the red lines in Section 12.3 and add unit tests plus benchmarks.
4. Open a pull request against `dev`; at least one teammate must review it.

**Security note**: LLM API keys, `config/secrets*.json`, `build/`, `*.exe` and temporary AIGC videos are all blocked by `.gitignore` — never force-add them.

---

## 17. Acknowledgements

- Course instructor: Haiyang Zhang (School of Computer Science)
- Data: Wikidata (CC0 1.0), Chinese Wikipedia (CC BY-SA 4.0), Wikimedia Pageviews API (CC0)
- Map base tiles and road layers: Amap open tile services (course demo only)
- Reference products: Amap, Mafengwo, Ctrip (our differentiation: **inside-site, road-network-level** personalized navigation and community)

This project is coursework for the *Data Structures* course at BUPT. All rights reserved by the authors.
