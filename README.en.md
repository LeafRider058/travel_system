# LLM-Powered Personalized Travel System · travel_system

> Course project for *Data Structures* — School of Computer Science, Beijing University of Posts and Telecommunications
> Term: Sep 2026 – Jan 2027

![C++](https://img.shields.io/badge/C%2B%2B-17-blue)
![Qt](https://img.shields.io/badge/Qt-6-green)
![CMake](https://img.shields.io/badge/CMake-3.20%2B-lightgrey)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux-orange)

---

## 1. Overview

**travel_system** is a personalized travel system for **scenic areas and university campuses**. It covers the whole journey:

- **Before the trip** — recommend destinations by popularity, rating and personal interest, with name / category / multi-keyword search.
- **During the trip** — single-target navigation and multi-stop route planning over the real internal road network, supporting shortest-distance, shortest-time and mixed-transport shortest-time strategies; nearby service facilities can be queried for any selected location.
- **After the trip** — write and browse travel diaries with exact lookup, full-text search and lossless compressed storage, and turn photos plus text descriptions into travel animations via AIGC.

The graded core of this project is **not** merely "getting the features working" but **designing the data structures ourselves, implementing the core algorithms ourselves, and comparing multiple algorithms** in both complexity and measured runtime. All core searching, sorting, graph, text-retrieval and compression algorithms are hand-written — STL containers or algorithms are **not** used as shortcuts on the critical path (see the "self-implementation red lines" in [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md)).

> Status: **requirements analysis and the collaboration plan are complete; the core code is under development.** Per-module progress is in Section 7, "Roadmap".

---

## 2. Features

| Module | Feature | Core algorithm (self-implemented) |
| :--- | :--- | :--- |
| **Recommendation** | Rank destinations by popularity / rating / interest; Top-10 without a full sort, supporting dynamic updates | Hand-written **min-heap** Top-K; hand-written quicksort / merge sort |
| | Multi-condition search by name, category and keyword, with re-sorting by popularity and rating | Hand-written **Trie** + **inverted index / dynamic hash table** |
| **Route planning** | Single-target optimal path (shortest distance / shortest time) | Binary-heap **Dijkstra**, **A\*** |
| | Mixed-transport shortest time (campus: walking + bicycle; scenic area: walking + shuttle) | **Layered graph / state-expanded shortest path** |
| | Multi-stop round trip (start → n targets → start) | **Backtracking / branch-and-bound**, **bitmask DP (Held-Karp)**, **nearest-neighbour + 2-opt** |
| **Facility lookup** | Facilities within a radius sorted by **real road-network distance** (straight-line distance is forbidden), category filtering, lookup by category name | **Early-exit Dijkstra with radius pruning** + hand-written heapsort |
| **Travel diaries** | Post text / image / video diaries; views count as popularity; ratings; recommendation | Hand-written dynamic hash table, red-black tree / skip list for comparison |
| | Query by destination, exact lookup by title, full-text search over content | **KMP / BM / Aho-Corasick** + tokenized inverted index |
| | Compressed diary storage | **Huffman** vs **LZ77 / LZW**: compression ratio and codec time compared |
| **AIGC animation** | Turn spot photos and text into storyboards, stylized images and short videos | LLM API + FFmpeg composition |

---

## 3. Data Requirements

The course enforces hard lower bounds on dataset size:

| Dimension | Minimum | Our approach |
| :--- | :--- | :--- |
| Scenic areas / campuses | ≥ 200 | Real OSM and campus POI data; internal topology may reuse a template |
| Buildings per site | ≥ 20 | Attractions, teaching buildings, offices, dormitories, etc. |
| Service facilities | ≥ 10 categories, ≥ 50 instances | Shops, restaurants, restrooms, libraries, canteens, supermarkets, cafés, clinics, parcel stations, parking lots, etc. |
| Edges in the internal directed road graph | ≥ 200 | Intersections and buildings are vertices; edges carry length, ideal speed, congestion and a transport-mode mask |
| Users | ≥ 10 | Multi-user registration, login, permissions and persisted interest tags |

**Road model**: congestion `c ∈ (0, 1]`, real speed `v = c × v₀`. Congestion may vary over time to model peak and off-peak periods.

---

## 4. Tech Stack

| Layer | Choice |
| :--- | :--- |
| Language | C++17 |
| Build | CMake ≥ 3.20 |
| GUI | Qt 6 (Widgets + QGraphicsView for vector maps) |
| Networking | Qt Network / libcurl |
| JSON | nlohmann/json |
| Media | FFmpeg (CLI) |
| Persistence | SQLite or a custom binary / compressed file format |
| Version control | Git + Gitee |

**Layered architecture**:

```text
+-----------------------------------------------------------------------+
|                  Presentation (Qt 6 UI / QGraphicsView)                |
|  Login & profile | Recommendation & search | Vector map navigation |    |
|  Nearby facilities | Diaries & AIGC                                    |
+-----------------------------------------------------------------------+
|                     Service layer (C++ services)                       |
|  UserService | RecommendService | RouteService | FacilityService | DiaryService |
+-----------------------------------------------------------------------+
|          Self-implemented data structures & algorithms                 |
|  MinHeap(Top-K) | HashTable | Trie | DirectedGraph | Dijkstra/A*       |
|  TSP(Branch&Bound / DP / 2-opt) | KMP/AC | Huffman/LZ77                |
+-----------------------------------------------------------------------+
|                Persistence & external interfaces                       |
|  Bulk import (CSV/JSON) | Binary/compressed storage | LLM HTTP API      |
+-----------------------------------------------------------------------+
```

---

## 5. Repository Layout

```text
travel_system/
├── CMakeLists.txt                # top-level build script
├── AGENTS.md                     # coding rules and red lines for AI assistants
├── docs/                         # process docs and drafts of the 8 deliverables
│   ├── AI_COLLABORATION_PLAN.md  # 3-person collaboration plan (delivered)
│   ├── 01_requirements.md        # requirements analysis and use-case diagram
│   ├── 02_architecture.md        # architecture and module interface contracts
│   ├── 03_data_dictionary.md     # data structures and data dictionary
│   ├── 04_detailed_design.md     # detailed design and algorithm comparison
│   ├── 05_llm_evaluation.md      # LLM comparison and capability summary
│   └── 06_test_and_manual.md     # test report and user manual
├── data/                         # initial dataset (≥200 sites, road networks, users, diaries)
├── include/                      # public headers (contract layer, synced by all three)
│   ├── common/                   # shared models (User, Spot, Node, Edge, Diary)
│   ├── ds/                       # self-implemented structures (Heap, HashMap, Trie, Graph)
│   └── services/                 # pure-virtual service interfaces
├── src/
│   ├── ds/                       # data structure implementations
│   ├── core/                     # core algorithms (multiple strategies for comparison)
│   ├── services/                 # business logic
│   ├── storage/                  # persistence and bulk import
│   ├── aigc/                     # LLM client and travel-animation generation
│   └── ui/                       # Qt 6 UI and map view
└── tests/                        # unit tests and algorithm benchmarks
```

---

## 6. Build and Run

> The core code is not on the main branch yet; the commands below describe the planned workflow and apply once the code lands.

### 6.1 Prerequisites

| Dependency | Version |
| :--- | :--- |
| Compiler | MSVC 2022 / GCC 11+ / Clang 14+ (C++17 required) |
| CMake | ≥ 3.20 |
| Qt | 6.5+ (Widgets, Network) |
| FFmpeg | 6.0+ (AIGC animation only) |

### 6.2 Build

```bash
git clone https://gitee.com/chen-yexiang/travel_system.git
cd travel_system

cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j
```

On Windows with MSVC, point CMake at your Qt installation when it is not on `PATH`:

```bash
cmake -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.5.0/msvc2019_64"
```

### 6.3 Run

```bash
./build/bin/travel_system              # Linux
build\bin\Release\travel_system.exe    # Windows
```

The initial dataset under `data/` is imported on first launch; it can be re-imported from the "Data management" view.

### 6.4 LLM API configuration

The AIGC module needs an LLM API key. **Never hard-code a key or commit it to the repository** — inject it through environment variables:

```bash
export TRAVEL_LLM_API_KEY="your-api-key"
export TRAVEL_LLM_BASE_URL="https://api.example.com/v1"
```

A git-ignored `config/secrets.local.json` is also supported.

---

## 7. Roadmap

| Phase | Time | Goal | Status |
| :--- | :--- | :--- | :---: |
| 1. Requirements & contracts | 2026.9 | Requirements, architecture, frozen `include/` contracts, data collection | 🟡 Planned; contracts pending |
| 2. Data structures & algorithm library | 2026.10 | MinHeap, Trie, HashTable, graph, Dijkstra/A\*, TSP, KMP/AC, Huffman/LZ77 | ⬜ Not started |
| 3. Integration & Qt UI | 2026.11 | Multi-user, recommendation/search, map navigation, nearby facilities, diary community | ⬜ Not started |
| 4. AIGC & comparative experiments | 2026.12 | Animation generation, algorithm benchmarks, LLM comparison | ⬜ Not started |
| 5. Documents & packaging | before 2027.1 | 8 documents, `report.doc`, packaged `run.exe` | ⬜ Not started |

---

## 8. Team

| Member | Responsibilities | Core modules | Lead author of |
| :---: | :--- | :--- | :--- |
| **A (lead)** | Architecture, interface contracts, mainline merges, packaging `run.exe` | Directed graph, Dijkstra/A\*, layered multi-transport routing, multi-stop TSP (branch-and-bound / bitmask DP / 2-opt), `QGraphicsView` map | Overall design, routing design, `report.doc` |
| **B** | Data engineering, multi-user management, recommendation and search | Top-K min-heap, Trie, inverted index / hash table, early-exit Dijkstra | Requirements & use cases, data dictionary, recommendation design |
| **C** | Diary community, full-text search and compression, AIGC and testing | Dynamic hash table, red-black tree / skip list, KMP/BM/AC, Huffman/LZ77, AIGC integration | Diary / compression / AIGC design, LLM evaluation, tests and manual |

See [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md) for the full split and interface boundaries.

---

## 9. Collaboration Rules

### 9.1 Branches

| Branch | Purpose |
| :--- | :--- |
| `master` | Stable, compilable, demo-ready only; force-push forbidden |
| `dev` | Daily integration; at least one full-team sync per week |
| `feat/a-routing`, `feat/b-recommend`, `feat/c-diary-aigc` | Personal feature branches |
| `fix/<issue-desc>` | Bug fixes |

### 9.2 Commit messages

Conventional Commits prefixes:

```text
feat(routing): layered walking + shuttle shortest-time strategy
perf(recommend): switch Top-10 to partial sort with a min-heap, add benchmarks
fix(diary): fix out-of-bounds crash when decoding an empty Huffman file
docs(plan): update the 3-person split and interface contracts
test(facility): add correctness tests for nearby lookup on a 200-edge network
```

### 9.3 Coding red lines

1. **No core query may degrade to O(n)** — spot, facility and diary lookups must go through an index, never a linear scan.
2. **Core data structures must be hand-written** — sorting, searching, graph, text retrieval and lossless compression must not be replaced by `std::sort`, `std::priority_queue`, `std::unordered_map` or `std::string::find`.
3. **At least two algorithms per core feature** — multiple implementations behind one interface, for complexity analysis and measured comparison.
4. **Contract-first** — define structs and interface signatures in `include/` and review them before generating any `.cpp` implementation.
5. **Memory safety** — business objects use smart pointers; hand-written structures define RAII destruction and the Rule of Five.

---

## 10. Documents

| Document | Content | Status |
| :--- | :--- | :---: |
| [AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md) | Collaboration plan: goals, architecture, split, milestones, 8-deliverable matrix | ✅ |
| 01 Requirements & use cases | Functional requirements, use-case diagram, data scale | ⬜ |
| 02 Overall design | Environment, layered architecture, modules and interfaces | ⬜ |
| 03 Data structures & dictionary | Structure definitions, memory layout, persistence format | ⬜ |
| 04 Detailed design & algorithm comparison | Flow charts, pseudocode, multi-algorithm experiments | ⬜ |
| 05 LLM evaluation | Cross-model comparison and capability summary | ⬜ |
| 06 Test report & user manual | Functional tests, benchmarks, install and usage guide | ⬜ |

The final submission folder must be named `Name1-Name2-Name3` and contain `report.doc`, `run.exe`, `source_code/` and `document/`.

---

## 11. Contributing

1. Fork the repository and work against the `dev` branch.
2. Create a `feat/<module>-<summary>` branch.
3. Follow Section 9.3, "Coding red lines", and add unit tests plus benchmarks.
4. Open a Pull Request into `dev`; merge after at least one teammate reviews it.

**Security**: LLM API keys, `config/secrets*.json`, `build/`, `*.exe` and temporary AIGC videos are ignored by `.gitignore` — do not force-add them.

---

## 12. Acknowledgements

- Course instructor: Zhang Haiyang, School of Computer Science
- Reference products: Amap, Mafengwo, Ctrip — our differentiation is **road-network-level** personalized navigation and community inside scenic areas and campuses.

This is a course project for the *Data Structures* course at BUPT. All rights reserved by the authors.
