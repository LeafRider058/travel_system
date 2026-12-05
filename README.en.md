# LLM-Powered Personalized Travel System · travel_system

> Course project for *Data Structures* — School of Computer Science, Beijing University of Posts and Telecommunications
> Term: Sep 2026 – Jan 2027

![C++](https://img.shields.io/badge/C%2B%2B-17-blue)
![Qt](https://img.shields.io/badge/Qt-6-green)
![CMake](https://img.shields.io/badge/CMake-3.20%2B-lightgrey)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux-orange)

---

## 1. Overview

**travel_system** is a personalized travel system for **scenic areas and university campuses**. It covers the full journey:

- **Before the trip** — recommend destinations by popularity, rating and personal interest, with name / category / multi-keyword search.
- **During the trip** — single-target navigation and multi-stop route planning over the real internal road network, supporting shortest-distance, shortest-time and mixed-transport shortest-time strategies; nearby service facilities can be queried for any selected location.
- **After the trip** — write and browse travel diaries with exact lookup, full-text search and lossless compressed storage, and turn photos plus text descriptions into travel animations via AIGC.

The graded core of this project is **not** merely "getting the features working" but **designing the data structures ourselves, implementing the core algorithms ourselves, and comparing multiple algorithms** in both complexity and measured runtime. All core searching, sorting, graph, text-retrieval and compression algorithms are hand-written — STL containers or algorithms are **not** used as shortcuts on the critical path (see the "self-implementation red lines" in [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md)).

> Status: **the data-structure and algorithm libraries are complete and tested** (`ts_tests` 90 assertions, `test_member_b` 3255 assertions, `test_member_c` all green), and **all three windows — road-network navigation, recommendation/search and the diary community — are wired to the real back end and runnable** (`travel_system.exe --module=route|memberb|diary`). Accounts, interest profiles, favourites, visit history and diaries are now **stored on a server** (`http://47.93.87.66:8710`, SQLite + HTTP API) with an automatic local-file fallback when offline — see [docs/10_server_storage.md](docs/10_server_storage.md). See Section 7, "Roadmap".

---

## 2. Features

| Module | Feature | Core algorithm (self-implemented) |
| :--- | :--- | :--- |
| **Recommendation** | Rank destinations by popularity / rating / interest; Top-10 without a full sort, supporting dynamic updates | Hand-written **min-heap** Top-K; hand-written quicksort / merge sort for three-way comparison; **indexed heap** for O(log N) single-item score updates |
| | Multi-condition search by name, category and keyword, with re-sorting by popularity and rating | Hand-written **Trie** + **inverted index (2-gram intersection)** + **dynamic hash table** |
| **Route planning** | Single-target optimal path (shortest distance / shortest time) | **Dijkstra** with hand-written binary heap, `A*` |
| | Mixed-transport shortest time (campus: walking + bicycle; scenic area: walking + shuttle) | **Layered graph / state-expanded shortest path** |
| | Multi-stop round trip (start → n targets → start) | Three-way comparison: **backtracking / branch-and-bound**, **bitmask DP (Held-Karp)**, **nearest-neighbour + 2-opt** |
| **Facility lookup** | Facilities within a radius sorted by **real road-network distance** (straight-line distance is forbidden), category filtering, lookup by category name | **Early-exit Dijkstra with radius pruning** (one single-source pass replaces per-target queries) + hand-written heapsort |
| **Travel diaries** | Post text / image / video diaries; views count as popularity; ratings; recommendation | Hand-written **dynamic hash table**, hand-written red-black tree / skip list for comparison |
| | Query by destination, exact lookup by title, full-text search over content | **KMP / BM / Aho-Corasick** + tokenized inverted index |
| | Compressed diary storage | **Huffman** vs **LZ77 / LZW**: compression ratio and codec time compared |
| **AIGC animation** | Turn spot photos and text into storyboards, stylized images and short videos | LLM API + FFmpeg composition |

---

## 3. Data Requirements

The course enforces hard lower bounds on dataset size. The **actually delivered values** in this repository are:

| Dimension | Course minimum | Delivered here | Where it lives / how it is verified |
| :--- | :--- | :--- | :--- |
| Scenic areas / campuses | ≥ 200 | **471 real attractions** (459 Wikipedia-sourced + 12 curated Shanghai entries) + **220 procedural sites** (100 scenic + 120 campus) | `data/raw/attractions.csv`, `Dataset::siteCount()`; `validate_data.py` |
| Buildings per site | ≥ 20 | **20** (attractions / teaching buildings / dormitories / offices / library) | `src/storage/dataset.cpp`; `ts_tests` assertions |
| Service facilities | ≥ 10 categories, ≥ 50 instances | **10 categories, 52 instances** (shop, canteen, restroom, clinic, parcel station, parking lot, …) | same as above |
| Edges in the internal directed road graph | ≥ 200 | **348 directed arcs per site** (174 bidirectional roads expanded, 121 nodes) | same as above |
| Users | ≥ 10 | **12 demo accounts** (with interest profiles, favourites and view history) | `data/users/users.csv`; `test_member_b` assertions |

**Data provenance and licensing**: the real attraction data comes from Wikidata (CC0 1.0) and Chinese Wikipedia (CC BY-SA 4.0); popularity comes from the Wikimedia Pageviews API (CC0). Everything is **key-free and no commercial site is scraped**, so third parties can reproduce it independently. Field semantics, coverage and known gaps are documented in [data/README.md](data/README.md).

**Road model**: congestion `c ∈ (0, 1]`, real speed `v = c × v₀`. Congestion varies over time (double peak at 8:00 and 18:00) to model peak and off-peak periods.

---

## 4. Tech Stack

| Layer | Choice | Actual usage |
| :--- | :--- | :--- |
| Language and standard | C++17 | Whole repository, UTF-8 without BOM, 4-space indentation |
| Build system | CMake ≥ 3.20 + Ninja | 3 static libraries + 8 executables (7 console + 1 Qt GUI), `enable_testing()` wired into CTest |
| GUI | Qt 6 (Widgets + QGraphicsView vector drawing) | Three windows share `travel_system.exe`: road-network navigation, recommendation/search (4 tabs) and the diary community, switched with `--module=route` / `memberb` / `diary` |
| Networking | Qt Network (`QNetworkAccessManager`) | Shared by the storage API (HTTP/JSON) and the AIGC calls; **no libcurl**; the only blocking waits happen after a user click and time out after 8 s |
| JSON | Qt JSON (`QJsonDocument`) | Request and response parsing; **no third-party JSON library** |
| Media | FFmpeg (CLI, optional) | Composes an MP4 when `ffmpeg` exists, otherwise exports a PNG frame sequence |
| Persistence | Server-side SQLite 3 + HTTP/JSON (`server/`), local CSV / `.tdat` as offline fallback | Accounts, profiles, favourites, history and diaries live on the server; attractions and the road graph still ship with the client |
| Data collection | Python 3 standard library | `urllib` + hand-written regex parsing; **no requests / bs4 / pandas** |
| Version control | Git + Gitee | `master` trunk, Conventional Commits |

**Layered architecture**:

```text
+----------------------------------------------------------------------------------+
|                   Presentation (Qt 6 Widgets / QGraphicsView)                    |
|   Road navigation (A)  |  Recommend & search, 4 tabs (B)  |  Diary community (C) |
+----------------------------------------------------------------------------------+
|                         Service layer (C++ services)                             |
|   RouteService(A) | NearbyService(B) | UserService(B) | DiaryService(C)          |
+----------------------------------------------------------------------------------+
|                         Core algorithm layer                                     |
|   ShortestPathSolver: Dijkstra / A* / radius-pruned Dijkstra       (A)           |
|   MultiModalSolver: layered-graph shortest path                    (A)           |
|   TspPlanner: branch-and-bound / bitmask DP / 2-opt                (A)           |
|   RecommendEngine: three Top-K algorithms                          (B)           |
|   PoiQueryEngine: Trie + inverted index + hash table               (B)           |
|   TextSearch: KMP/BM/AC + inverted index  Compression: Huffman/LZ77 (C)          |
+----------------------------------------------------------------------------------+
|              Self-implemented data structures (all hand-written)                 |
|   ArrayList | MinIndexHeap | BinaryHeap | DirectedGraph (chained adjacency)      |
|   HashTable (FNV-1a chaining) | SkipList | Trie | IndexedTopK                    |
+----------------------------------------------------------------------------------+
|                     Storage & external interfaces                                |
|  471-attraction CSV | 220-site generator | LLM API (storyboard, FFmpeg)          |
|  Server SQLite: accounts / profiles / favourites / history / diaries             |
|  Local CSV + .tdat: offline fallback, ready to serve when the server is gone     |
```

---

## 5. Repository Layout

```text
travel_system/
├── CMakeLists.txt                    # top-level build script (3 static libs + 8 executables)
├── run.bat                           # one-click launch (Windows); builds if missing, self-contained
├── run.sh                            # one-click launch (Git Bash / Linux / macOS)
├── server/                           # server-side storage (Python 3 stdlib + SQLite, no deps)
│   ├── server.py                     # HTTP/JSON API + token auth + table access
│   ├── schema.sql                    # schema (WAL, foreign keys, cascade deletes)
│   ├── travel-system.service         # systemd unit (boot start, restart on crash)
│   └── deploy.sh                     # one-shot deploy (upload + install + restart + check)
├── config/server.json                # server address (--server > env var > this file > default)
├── AGENTS.md                         # repository-level coding rules and red lines (AI + human)
├── README.md / README.en.md          # Chinese / English documentation
├── docs/                             # process documents and course deliverables
│   ├── AI_COLLABORATION_PLAN.md      # 3-person collaboration plan: split, milestones, doc matrix
│   ├── 01_requirements.md            # requirements analysis and use-case diagram (member B)
│   ├── 02_architecture.md            # overall design and interface contracts (member A)
│   ├── 03_data_dictionary.md         # data structures and data dictionary (member B)
│   ├── 04_routing_detail.md          # routing design and algorithm comparison (member A)
│   ├── 05_llm_evaluation.md          # LLM comparison and capability summary
│   ├── 06_member_c_design_and_test.md# diary / search / compression / AIGC design (member C)
│   ├── 07_recommend_query_detail.md  # recommendation / search / nearby design (member B)
│   ├── 09_env_and_issues.md          # environment setup and issue log
│   ├── 10_server_storage.md          # server storage: design, schema, deploy, verify, rollback
│   ├── 11_vector_tiles.md            # vector-tile map: rendering, zoom, route fitting
│   ├── 12_splash_animation.md        # splash animation "AI Route Network": design and integration
│   ├── 13_app_settings.md            # settings page: splash policy, UI scale, shortcuts
│   └── 14_ui_redesign.md             # UI redesign: deep-sea → aurora theme and token system
├── data/
│   ├── README.md                     # field dictionary, provenance, coverage, reproduction
│   ├── raw/                          # three-stage attraction pipeline: SPARQL → enrich → CSV
│   └── users/users.csv               # 12 demo accounts (digests only, no plaintext passwords)
├── scripts/crawler/                  # data collection and validation (Python 3, stdlib only)
│   ├── fetch_attractions.py          # three-stage crawler with resume and offline rebuild
│   └── validate_data.py              # encoding / count / dedup / coordinate / field checks
├── tools/
│   ├── seed_users.cpp                # generates the initial multi-user dataset
│   └── remote_check.cpp              # end-to-end storage self-check (register / profile / diary)
├── include/                          # public headers (contract layer, synced by all three)
│   ├── common/                       # types.h / poi_types.h / diary_types.h
│   ├── ds/                           # ArrayList, MinIndexHeap, BinaryHeap, DirectedGraph,
│   │                                 # HashTable, SkipList, Trie, TopK (all hand-written)
│   ├── core/                         # shortest_path / multimodal / tsp / text_search /
│   │                                 # compression / recommend / poi_query
│   ├── services/                     # route_service / diary_service / nearby_service /
│   │                                 # user_service
│   ├── storage/                      # dataset / csv_reader / attraction_catalog / user_store
│   ├── aigc/                         # LLM storyboard generation and animation rendering
│   └── ui/                           # Qt UI headers (diary_main_window.h)
├── src/                              # implementations mirroring include/ (core / services /
│                                     # storage / aigc / ui)
│   └── ui/                           # main.cpp (module selector) / main_window (A) /
│                                     # member_b_main_window (B) / diary_main_window (C) /
│                                     # remote_store (HTTP client for server storage)
└── tests/                            # unit tests and benchmarks
    ├── test_core.cpp                 # member A: graph and road-network algorithms (90 assertions)
    ├── test_member_b.cpp             # member B: recommendation / search / nearby / users (3255 + bench)
    ├── test_member_c.cpp             # member C: search / compression / diary (with benchmarks)
    └── bench_routing.cpp             # member A: batch routing benchmark, CSV output
```

---

## 6. Build and Run

> Every command below was verified on **Windows 11 + Qt 6.11.1 (mingw_64) + MinGW-w64 GCC 13.1.0 + CMake 3.30 + Ninja**.
> Linux with GCC 11+ works the same way (point Qt at your own installation).

### 6.1 Prerequisites

| Dependency | Version | Notes |
| :--- | :--- | :--- |
| Compiler | GCC 11+ / MSVC 2022 / Clang 14+ | Must support C++17 |
| CMake | ≥ 3.20 | 3.30+ recommended |
| Qt | 6.2+ (Widgets / Gui / Core / Network) | **Optional**: the GUI target is skipped automatically, core libraries and tests still build |
| Ninja | any | MinGW Makefiles also works |
| Python | 3.9+ (data scripts only) | Standard library only, no pip install needed |

> **Important**: on Windows, a Qt program must be built with **the same MinGW toolchain that Qt was built with** (e.g. `Qt/Tools/mingw1310_64`).
> Linking Qt6 with a different g++ fails with `undefined reference to '__imp___argc'` (incompatible `libQt6EntryPoint.a`).

### 6.2 Build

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

### 6.3 Run and Test

#### One-click launch (recommended)

Two launcher scripts ship in the repository root. **No PATH setup and no system-wide Qt install are required**:

| Case | Command | Effect |
| :--- | :--- | :--- |
| Windows, double-click | `run.bat` | Opens the module selector (routing / recommend / diary) |
| Windows, command line | `run.bat memberb` | Goes straight to member B's recommend / query / nearby / users window |
| Git Bash / Linux / macOS | `./run.sh memberb` | Same as above |
| Pass any argument through | `run.bat --module=diary --demo` | Arguments are forwarded verbatim to `travel_system.exe`, including `--shot` and `--shot-dir` |

What the scripts do:

1. If `build/bin/travel_system.exe` is missing, they locate CMake / Ninja / MinGW / Qt and perform one Release build.
2. They launch from the repository root so that relative `data/` paths resolve.
3. They only modify the environment of the current process — **no system changes, no administrator rights** — and pause on a non-zero exit code so the code stays visible.

> **Why it just works**: after building the GUI target, `CMakeLists.txt` runs `windeployqt` to copy the Qt 6 runtime, the platform plugin (`platforms/qwindows.dll`), the image and TLS plugins, plus the MinGW runtime (`libgcc_s_seh-1.dll`, `libstdc++-6.dll`, `libwinpthread-1.dll`) into `build/bin/`. That directory is therefore **self-contained**: copying it to a machine without Qt still runs, which makes it a ready-made `run.exe` deliverable for the course.
> A build with `-DTS_BUILD_GUI=OFF` produces only the core libraries and tests, with no GUI and no deployment step.

#### Manual run

```bash
./build/bin/ts_tests.exe          # member A: graph and routing, 90 assertions
./build/bin/test_member_b.exe     # member B: recommend/search/nearby/users, 3255 assertions + 4 benchmarks
./build/bin/test_member_c.exe     # member C: search/compression/diary, with benchmark tables
./build/bin/ts_bench.exe          # member A: batch routing benchmark, CSV output

./build/bin/travel_system.exe                      # first launch: splash (2.84 s) → login page; later launches go straight in
./build/bin/travel_system.exe --no-splash          # skip the splash for this run
./build/bin/travel_system.exe --splash             # force the splash for this run (does not consume "first launch")
./build/bin/travel_system.exe --reset-splash       # clear "already played", so the next launch counts as first
./build/bin/travel_system.exe --splash --shot sp.png  # capture one splash frame (1.6 s) and exit
./build/bin/travel_system.exe --module=route       # member A: road-network navigation and map
./build/bin/travel_system.exe --module=route       # member A: road-network navigation and map
./build/bin/travel_system.exe --module=memberb     # member B: recommend / query / nearby / users
./build/bin/travel_system.exe --module=diary       # member C: diary community / compression / AIGC
./build/bin/travel_system.exe --module=route --demo --shot ui.png
                                                   # member A: plan a sample route and screenshot
./build/bin/travel_system.exe --module=memberb --demo --shot-dir shots/
                                                   # member B: drive all 4 tabs and screenshot each
./build/bin/remote_check.exe --server=http://47.93.87.66:8710
                                                   # storage self-check: register → profile → diary → read back
```

#### Splash animation · AI-computed route network

On startup a 2.84 s splash plays: a scan wave lights up 15 city nodes from west to east, the AI lays out two
dashed alternatives, converges them into one glowing trunk line (Kunming → Chengdu → Lanzhou → Xi'an → Zhengzhou
→ Wuhan → Hangzhou → Beijing), a cursor runs along it and the whole card fades upward into the login page.
Nodes sit at their real relative geographic positions, and city labels make it read as a map of China.

It is a single self-painted `QWidget` (`src/ui/splash_screen.cpp`, no image assets): one timeline drives every
element, the background is rendered once and blitted per frame, and the stroke animation and the cursor share the
same length-slicing helper. Click or press `Esc` to skip.

`--shot` / `--demo` / `--module=*` skip the splash by default so screenshots never capture it; use
`--splash --shot` to grab a splash frame.

**The default policy is "first launch only"**: the splash plays in full once on a fresh machine and later launches
go straight to the login page. Change it under *Personal centre → Settings → Startup*, or use `--reset-splash`
to replay the first-run experience. Design notes: [docs/12_splash_animation.md](docs/12_splash_animation.md);
settings and preference storage: [docs/13_app_settings.md](docs/13_app_settings.md).

#### Personal centre · Settings (machine-local preferences)

The gear in the personal-centre header (or the "Local settings" link on the logged-out card) opens a settings
page that does **not** require login and is **not tied to an account** — it describes this machine, so switching
users, going offline or losing the server changes nothing.

| Setting | Options | Notes |
| :--- | :--- | :--- |
| Splash animation | First launch only (default) / Every launch / Never | "Preview once" replays it without consuming the first-run chance; "Reset to first launch" clears the played flag |
| UI scale | 90% / 100% (default) / 110% | Whole-window scaling — fonts, spacing and icons together; takes effect after a restart, and "Restart now" does it in one click |
| Keyboard shortcuts | read-only | `Ctrl+1…6` switches pages, `Ctrl+P` opens Settings (`Ctrl+,` also works but is often grabbed by the IME), `Esc` skips the splash |
| Remember sign-in | on / off | Shares the preference and token with the login page's "Remember me"; "Clear local token" only clears the token, the current session stays |
| Account data location | read-only | Absolute paths of `users.csv` and `avatars/`, plus a button to open the folder |

The badge in the top-right corner shows **which data source was actually used** this run
(green "Server data" / blue "Local data"). If the server is configured but unreachable the client falls back
to the local CSV, the badge turns blue and the card says so.

Preferences live in `QSettings` (`TravelAI` / `ZhiYou`, keys `app/splash/*` and `app/ui/scale`), next to — but
independent from — the auto-login token; "Restore defaults" resets only these three keys.

#### Server storage (accounts / profiles / favourites / history / diaries)

Accounts and diaries go to `http://47.93.87.66:8710` by default. Address precedence:
`--server=<url>` > `TS_SERVER_URL` > `config/server.json` > compiled-in default.
When the server is unreachable the client silently falls back to `data/users/users.csv`
and `data/diaries.tdat`, so the UI never blocks.

```bash
./build/bin/travel_system.exe --module=memberb                                 # default server
./build/bin/travel_system.exe --module=diary --server=http://127.0.0.1:8799    # local dev server
TS_SERVER_URL=http://127.0.0.1:9 ./build/bin/travel_system.exe --module=diary  # force local-only mode

python server/server.py --host 127.0.0.1 --port 8799 --db /tmp/travel.db       # run a server locally
```

Deployment, schema, migration and rollback are documented in
[docs/10_server_storage.md](docs/10_server_storage.md).

Data preparation (finished data is already committed; the commands below only reproduce or extend it):

```bash
python scripts/crawler/fetch_attractions.py build   # rebuild the CSV offline from JSON (seconds, deterministic)
python scripts/crawler/validate_data.py             # data self-check
./build/bin/seed_users.exe data/users/users.csv     # regenerate the 12 demo accounts (password demo1234)
```

> The demo password is `demo1234` for every account. The CSV stores only a digest ("FNV-1a, 1024 rounds, per-user salt") — **never plaintext**.

### 6.4 LLM API configuration

The AIGC module needs an LLM API key. **Never hard-code a key or commit it to the repository** — inject it through environment variables:

```bash
export TRAVEL_LLM_API_KEY="your-api-key"
export TRAVEL_LLM_BASE_URL="https://api.example.com/v1"
```

A git-ignored `config/secrets.local.json` is also supported. Without a key the AIGC module degrades to an **offline storyboard template**, so the UI and the tests still run end to end.

---

## 7. Roadmap

| Phase | Time | Goal | Status |
| :--- | :--- | :--- | :---: |
| 1. Requirements and contracts | 2026.9 | Requirements, architecture, frozen `include/` contracts, data collection | ✅ Done: 471 real attractions + 220-site generator + 12 users |
| 2. Data structures and algorithm library | 2026.10 | MinHeap, Trie, HashTable, graph, Dijkstra/`A*`, TSP, KMP/AC, Huffman/LZ77 | ✅ Done: 8 hand-written structures + 20+ algorithms, all unit-tested and benchmarked |
| 3. Integration and Qt UI | 2026.11 | Multi-user, recommendation/search, map navigation, nearby facilities, diary community | ✅ Done: all three windows (routing, recommend/search with 4 tabs, diary) run against the real back end |
| 4. AIGC and comparative experiments | 2026.12 | Animation generation, algorithm benchmarks, LLM comparison | 🟡 In progress: storyboard generation and 25 fps rendering done (with offline fallback); evaluation draft exists |
| 5. Server-side storage | 2026.12 | Move accounts / profiles / favourites / history / diaries to a server, keep an offline fallback | ✅ Done: `server/` (Python + SQLite) + `RemoteStore`; deployed at 47.93.87.66:8710 with 12 accounts and 30 diaries migrated |
| 6. Documents and packaging | before 2027.1 | 9 documents, `report.doc`, packaged `run.exe` | ⬜ Not started |

Measured numbers per module are in [docs/04_routing_detail.md](docs/04_routing_detail.md), [docs/07_recommend_query_detail.md](docs/07_recommend_query_detail.md) and [docs/06_member_c_design_and_test.md](docs/06_member_c_design_and_test.md).

---

## 8. Team

| Member | Responsibilities | Core modules | Lead author of |
| :---: | :--- | :--- | :--- |
| **A (lead)** | Architecture, interface contracts, mainline merges, packaging `run.exe` | Directed graph, Dijkstra/`A*`, layered multi-transport routing, multi-stop TSP (branch-and-bound / bitmask DP / 2-opt), `QGraphicsView` map | Overall design, routing design, `report.doc` |
| **B** | Data engineering, multi-user management, recommendation and search | Top-K min-heap, Trie, inverted index / hash table, early-exit Dijkstra | Requirements and use cases, data dictionary, recommendation design |
| **C** | Diary community, full-text search and compression, AIGC and testing | Dynamic hash table, red-black tree / skip list, KMP/BM/AC, Huffman/LZ77, AIGC integration | Diary / compression / AIGC design, LLM evaluation, tests and user manual |

See [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md) for the full split and interface boundaries.

---

## 9. Conventions

### 9.1 Branching

| Branch | Purpose |
| :--- | :--- |
| `master` | Only compilable, demoable stable versions; force push forbidden |
| `dev` | Daily integration branch, full-team sync at least once a week |
| `feat/a-routing`, `feat/b-recommend`, `feat/c-diary-aigc` | Personal feature branches |
| `fix/<issue-desc>` | Defect fixes |

### 9.2 Commit messages

Conventional Commits prefixes:

```text
feat(routing): implement layered-graph walk+shuttle mixed shortest time
perf(recommend): switch Top-10 to a min-heap partial sort and add benchmarks
fix(diary): fix out-of-bounds crash when Huffman-decoding an empty file
docs(plan): update the three-person AI collaboration split and contracts
test(facility): add correctness test for nearby lookup on a 200-edge network
```

### 9.3 Coding constraints (red lines)

1. **Core queries must not degrade to O(n)**: attraction, facility and diary lookups must go through an index, never a linear scan.
2. **Core data structures must be hand-written**: no `std::sort`, `std::priority_queue`, `std::unordered_map`, `std::string::find` on the critical path of sorting, searching, graph, text-retrieval or lossless-compression code.
3. **At least 2 algorithms per core feature**: multiple implementations behind one interface for complexity analysis and measured comparison.
4. **Contracts first**: cross-module interactions are declared in `include/` and reviewed before any `.cpp` is written.
5. **Memory safety**: business objects use smart pointers; hand-written containers implement Rule of Five and RAII.

---

## 10. Documents

| Document | Contents | Status |
| :--- | :--- | :---: |
| [AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md) | 3-person collaboration plan: goals, architecture, split, milestones, 8-document matrix | ✅ |
| [01 Requirements and use cases](docs/01_requirements.md) | Background, use-case diagram and descriptions, non-functional requirements, traceability matrix | ✅ |
| [02 Overall design](docs/02_architecture.md) | Goals and hard constraints, layered architecture, key data structures, algorithm inventory, contracts | ✅ |
| [03 Data structures and data dictionary](docs/03_data_dictionary.md) | Data layers, CSV field dictionary, structure specs, entity relationships, scale check | ✅ |
| [04 Routing design and algorithm comparison](docs/04_routing_detail.md) | Pseudocode, complexity and measurements for Dijkstra/`A*`/layered graph/TSP | ✅ |
| [05 LLM capability evaluation](docs/05_llm_evaluation.md) | Cross-model comparison and development capability summary | 🟡 Draft |
| [06 Diary / search / compression / AIGC design](docs/06_member_c_design_and_test.md) | Member C module design, benchmarks and user instructions | ✅ |
| [07 Recommendation / search / nearby design](docs/07_recommend_query_detail.md) | Member B pseudocode, complexity tables, measurements and edge cases | ✅ |
| [09 Environment and issues](docs/09_env_and_issues.md) | Development environment, setup steps, common build and link problems | ✅ |
| [10 Server storage and deployment](docs/10_server_storage.md) | Current state, schema, API list, deployment commands, verification, rollback | ✅ |
| [11 Vector tiles and map rendering](docs/11_vector_tiles.md) | Tile format, parse/render pipeline, precision and performance trade-offs | ✅ |
| [12 Splash animation "AI-computed route network"](docs/12_splash_animation.md) | Layered artwork, 2.84 s timeline, integration, startup policy, pitfalls | ✅ |
| [13 Personal-centre settings and local preferences](docs/13_app_settings.md) | Settings layout, three splash policies, UI scaling, shortcuts, remember-me semantics, storage keys, verification, 11 pitfalls | ✅ |
| [data/README.md](data/README.md) | Provenance and licensing, field dictionary, coverage, known gaps, reproduction | ✅ |

The course requires the final delivery folder to be named `name1-name2-name3` and to contain `report.doc`, `run.exe`, `source_code/` and `document/`.

---

## 11. Contributing

1. Fork the repository and switch to `dev`;
2. Create a `feat/<module>-<summary>` branch;
3. Follow the "coding constraints (red lines)" in 9.3 and add the corresponding unit and benchmark tests;
4. Open a Pull Request against `dev`; at least one teammate must review before merging.

**Security note**: LLM API keys, `config/secrets*.json`, `build/`, `*.exe` and temporary AIGC videos are all blocked by `.gitignore` — never force-add them.

---

## 12. Acknowledgements

- Course instructor: Zhang Haiyang (School of Computer Science)
- Reference products: Amap, Mafengwo, Ctrip (differentiation: **road-network-level, inside scenic-area/campus** personalized navigation and community)

This is a course project for *Data Structures* at Beijing University of Posts and Telecommunications. All rights reserved by the authors.
