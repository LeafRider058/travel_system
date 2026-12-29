cmake_minimum_required(VERSION 3.20)

project(travel_system VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# 若未手动传入 CMAKE_PREFIX_PATH，自动探测本机常见 Qt 6 安装目录
if(NOT DEFINED CMAKE_PREFIX_PATH)
    foreach(QT_CANDIDATE
        "D:/Qt/6.11.1/mingw_64"
        "E:/Qt/6.11.1/mingw_64"
        "C:/Qt/6.11.1/mingw_64"
        "E:/Qt/6.8.3/mingw_64"
        "D:/Qt/6.8.3/mingw_64"
        "C:/Qt/6.8.3/mingw_64"
        "E:/Qt/6.5.0/mingw_64"
        "D:/Qt/6.5.0/mingw_64"
        "C:/Qt/6.5.0/mingw_64")
        if(EXISTS "${QT_CANDIDATE}/lib/cmake/Qt6")
            list(APPEND CMAKE_PREFIX_PATH "${QT_CANDIDATE}")
            break()
        endif()
    endforeach()
endif()

# ==========================================================================
# 核心库（纯 C++，无 Qt 依赖，便于交叉集成与单独测试）
# ==========================================================================

# 成员 C：全文检索、无损压缩、日记服务
add_library(travel_diary_core STATIC
    src/core/text_search.cpp
    src/core/compression.cpp
    src/services/diary_service.cpp
)
target_include_directories(travel_diary_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 成员 A：有向图、最短路、分层图多交通工具、TSP
add_library(ts_core STATIC
    src/core/shortest_path.cpp
    src/core/landmark.cpp
    src/core/multimodal.cpp
    src/core/tsp.cpp
    src/core/itinerary_planner.cpp
    src/storage/dataset.cpp
    src/services/route_service.cpp
)
target_include_directories(ts_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 成员 B：Top-K 动态推荐、多关键字查询、周边设施查询、多用户、真实景点目录
add_library(ts_recommend_core STATIC
    src/core/recommend.cpp
    src/core/poi_query.cpp
    src/services/nearby_service.cpp
    src/services/user_service.cpp
    src/services/itinerary_agent.cpp
    src/storage/csv_reader.cpp
    src/storage/attraction_catalog.cpp
    src/storage/user_store.cpp
)
target_include_directories(ts_recommend_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(ts_recommend_core PUBLIC ts_core)

if(MSVC)
    target_compile_options(ts_core PRIVATE /W4 /utf-8)
    target_compile_options(ts_recommend_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(ts_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(ts_recommend_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ==========================================================================
# 单元测试与算法基准
# ==========================================================================

# 成员 A：核心算法正确性（90 项断言）与多算法性能对比
add_executable(ts_tests tests/test_core.cpp)
# 核心算法测试同时覆盖成员 B 的用户/权限模型，因此也链接推荐查询库
target_link_libraries(ts_tests PRIVATE ts_core ts_recommend_core)

add_executable(ts_bench tests/bench_routing.cpp)
target_link_libraries(ts_bench PRIVATE ts_core)

# 成员 C：日记 / 检索 / 压缩的单元测试与基准
add_executable(test_member_c tests/test_member_c.cpp)
target_link_libraries(test_member_c PRIVATE travel_diary_core)

# 成员 B：推荐 / 查询 / 周边 / 多用户的单元测试与基准
add_executable(test_member_b tests/test_member_b.cpp)
target_link_libraries(test_member_b PRIVATE ts_recommend_core)

# 可执行行程 Agent：OPTW 定向越野求解器 + 双模约束解析单元测试与基准
add_executable(test_itinerary_agent tests/test_itinerary_agent.cpp)
target_link_libraries(test_itinerary_agent PRIVATE ts_core ts_recommend_core)

# 成员 B：生成初始多用户数据集（data/users/users.csv），演示账号用 demo1234
add_executable(seed_users tools/seed_users.cpp)
target_link_libraries(seed_users PRIVATE ts_recommend_core)

enable_testing()
add_test(NAME core_tests COMMAND ts_tests)
add_test(NAME member_c_unit_and_benchmark COMMAND test_member_c)
add_test(NAME member_b_unit_and_benchmark COMMAND test_member_b)
add_test(NAME itinerary_agent_tests COMMAND test_itinerary_agent)

# ==========================================================================
# Qt 6 桌面程序（成员 A 路网导航 + 成员 C 日记社区，统一入口）
# ==========================================================================

option(TS_BUILD_GUI "Build the Qt 6 desktop GUI" ON)

if(TS_BUILD_GUI)
    # 主组件：缺失则跳过整个 GUI 目标
    find_package(Qt6 6.2 QUIET COMPONENTS Core Gui Widgets Network)
    set(_TS_QT_FOUND ${Qt6_FOUND})

    # 可选组件：Multimedia 只用于内嵌播放 AIGC 生成的 MP4。
    # 注意：find_package 会重写 Qt6_FOUND，若本机没装 Multimedia 而直接判断
    # Qt6_FOUND，会把"仅缺可选组件"误判成"Qt6 未找到"，导致 GUI 整个被跳过。
    if(_TS_QT_FOUND)
        find_package(Qt6 6.2 QUIET COMPONENTS Multimedia MultimediaWidgets)
    endif()

    if(_TS_QT_FOUND)
        message(STATUS "Qt6 found: building GUI target 'travel_system'")

        # 两个子系统共用一个可执行文件：src/ui/main.cpp 提供模块选择器，
        # 也可通过 --module=route|diary 直接进入。
        set(_TS_WIN_RES "")
        if(WIN32)
            if(MINGW)
                set(_cc_dir "")
                if(CMAKE_CXX_COMPILER)
                    get_filename_component(_cc_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
                endif()
                find_program(_WINDRES_EXE windres HINTS "${_cc_dir}")
                if(_WINDRES_EXE)
                    set(_TS_RES_OBJ "${CMAKE_CURRENT_BINARY_DIR}/travel_system_icon.o")
                    add_custom_command(
                        OUTPUT "${_TS_RES_OBJ}"
                        COMMAND "${_WINDRES_EXE}" --use-temp-file -O coff
                                -i "travel_system.rc"
                                -o "${_TS_RES_OBJ}"
                        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources"
                        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/travel_system.rc"
                                "${CMAKE_CURRENT_SOURCE_DIR}/resources/app_icon.ico"
                        COMMENT "windres: 嵌入定制应用图标 app_icon.ico"
                        VERBATIM)
                    set(_TS_WIN_RES "${_TS_RES_OBJ}")
                endif()
            else()
                set(_TS_WIN_RES "${CMAKE_CURRENT_SOURCE_DIR}/resources/travel_system.rc")
            endif()
        endif()

        add_executable(travel_system WIN32
            src/ui/main.cpp
            src/ui/app_theme.h
            src/ui/theme.cpp
            src/ui/theme.h
            src/ui/motion.cpp
            src/ui/motion.h
            src/ui/app_icons.h
            src/ui/unified_app_window.cpp
            src/ui/unified_app_window.h
            src/ui/main_window.cpp
            src/ui/main_window.h
            src/ui/map_view.cpp
            src/ui/map_view.h
            src/ui/map_road_extractor.cpp
            src/ui/map_road_extractor.h
            src/ui/map_landuse_extractor.cpp
            src/ui/map_landuse_extractor.h
            src/ui/diary_main_window.cpp
            include/ui/diary_main_window.h
            src/ui/diary_art_widgets.cpp
            src/ui/diary_art_widgets.h
            src/ui/member_b_main_window.cpp
            src/ui/member_b_main_window.h
            src/ui/user_session.cpp
            src/ui/user_session.h
            src/ui/auth_page.cpp
            src/ui/auth_page.h
            src/ui/personal_center_page.cpp
            src/ui/personal_center_page.h
            src/ui/personal_art_widgets.cpp
            src/ui/personal_art_widgets.h
            src/ui/admin_console_page.cpp
            src/ui/admin_console_page.h
            src/ui/community_hub_page.cpp
            src/ui/community_hub_page.h
            src/ui/community_art_widgets.cpp
            src/ui/community_art_widgets.h
            src/ui/app_settings.cpp
            src/ui/app_settings.h
            src/ui/splash_screen.cpp
            src/ui/splash_screen.h
            src/ui/nearby_map_widget.cpp
            src/ui/nearby_map_widget.h
            src/ui/map_tiles.cpp
            src/ui/map_tiles.h
            src/ui/map_quality.cpp
            src/ui/map_quality.h
            src/ui/remote_store.cpp
            src/ui/remote_store.h
            src/ui/local_backend.cpp
            src/ui/local_backend.h
            src/ui/vector_tile.cpp
            src/ui/vector_tile.h
            src/ui/map_style.cpp
            src/ui/map_style.h
            src/ui/tile_source.cpp
            src/ui/tile_source.h
            src/ui/map_renderer.cpp
            src/ui/map_renderer.h
            src/ui/local_tile_source.cpp
            src/ui/local_tile_source.h
            src/ui/aigc_studio_widget.cpp
            src/ui/aigc_studio_widget.h
            src/ui/ai_chat_widget.cpp
            src/ui/ai_chat_widget.h
            src/aigc/aigc_animator.cpp
            src/aigc/llm_client.cpp
            src/aigc/llm_stream.cpp
            include/aigc/llm_client.h
            include/aigc/llm_stream.h
            resources/workbuddy.qrc
            ${_TS_WIN_RES}
        )

        target_include_directories(travel_system PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
        )

        target_link_libraries(travel_system PRIVATE
            ts_core
            ts_recommend_core
            travel_diary_core
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
            Qt6::Network
        )
        if(TARGET Qt6::Multimedia AND TARGET Qt6::MultimediaWidgets)
            target_link_libraries(travel_system PRIVATE Qt6::Multimedia Qt6::MultimediaWidgets)
            target_compile_definitions(travel_system PRIVATE HAVE_QT_MULTIMEDIA=1)
            message(STATUS "Qt6 Multimedia found: in-app AI MP4 video playback enabled")
        endif()
        if(WIN32)
            target_link_libraries(travel_system PRIVATE advapi32)
        endif()

        # 主题引擎自检：换算语义正确 + 来回切换不漂移
        add_executable(ts_theme_tests
            tests/test_theme.cpp
            src/ui/theme.cpp
            src/ui/map_style.cpp
            src/ui/map_style.h
            src/ui/theme.h
            src/ui/app_settings.cpp
            src/ui/app_settings.h
            src/ui/app_theme.h
        )
        target_include_directories(ts_theme_tests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
        )
        target_link_libraries(ts_theme_tests PRIVATE
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
        )
        add_test(NAME theme_unit COMMAND ts_theme_tests)

        set_target_properties(travel_system PROPERTIES
            WIN32_EXECUTABLE ON
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

        # 部署 WorkBuddy 接入层脚本与示例配置到 build/bin/（可执行文件亦通过 workbuddy.qrc 内嵌副本兜底）
        add_custom_command(TARGET travel_system POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:travel_system>/tools"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/workbuddy_bridge.mjs"
                    "$<TARGET_FILE_DIR:travel_system>/tools/workbuddy_bridge.mjs"
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:travel_system>/config"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_CURRENT_SOURCE_DIR}/config/workbuddy.example.json"
                    "$<TARGET_FILE_DIR:travel_system>/config/workbuddy.example.json"
            COMMENT "deploy WorkBuddy bridge script & example config -> build/bin/"
            VERBATIM)

        # ------------------------------------------------------------------
        # 让 build/bin/ 自包含：构建后把 Qt 运行库、插件与 MinGW 运行时
        # 一起拷到 exe 旁边。这样直接双击 build/bin/travel_system.exe 即可
        # 运行，无需手动配置 PATH（run.bat / run.sh 也依赖这一点）。
        # ------------------------------------------------------------------
        if(WIN32)
            get_target_property(_qt_qmake Qt6::qmake IMPORTED_LOCATION)
            if(_qt_qmake)
                get_filename_component(_qt_bin_dir "${_qt_qmake}" DIRECTORY)
                find_program(WINDEPLOYQT_EXE windeployqt HINTS "${_qt_bin_dir}")
            endif()

            if(WINDEPLOYQT_EXE)
                add_custom_command(TARGET travel_system POST_BUILD
                    COMMAND "${WINDEPLOYQT_EXE}"
                            --release --no-translations --no-opengl-sw
                            --no-system-d3d-compiler --no-compiler-runtime
                            --dir "$<TARGET_FILE_DIR:travel_system>"
                            "$<TARGET_FILE:travel_system>"
                    COMMENT "windeployqt: 部署 Qt 运行时到 build/bin/"
                    VERBATIM)
            else()
                message(WARNING "windeployqt not found -> build/bin/ 可能缺少 Qt DLL，"
                                "需手动配置 PATH 或运行 run.bat。")
            endif()

            # MinGW 运行时（libgcc / libstdc++ / winpthread）不在 windeployqt 管辖范围
            if(MINGW AND CMAKE_CXX_COMPILER)
                get_filename_component(_mingw_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
                foreach(_dll
                        libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll
                        libgcc_s_dw2-1.dll)
                    if(EXISTS "${_mingw_bin_dir}/${_dll}")
                        add_custom_command(TARGET travel_system POST_BUILD
                            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                                    "${_mingw_bin_dir}/${_dll}"
                                    "$<TARGET_FILE_DIR:travel_system>"
                            COMMENT "copy ${_dll} -> build/bin/"
                            VERBATIM)
                    endif()
                endforeach()
            endif()

            # 在项目根目录自动生成带自定义图标的原生快捷方式「智游·个性化旅游系统.lnk」
            if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/create_root_shortcut.ps1")
                add_custom_command(TARGET travel_system POST_BUILD
                    COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
                            "${CMAKE_CURRENT_SOURCE_DIR}/scripts/create_root_shortcut.ps1"
                            -ProjectRoot "${CMAKE_CURRENT_SOURCE_DIR}"
                    COMMENT "create root launcher shortcut -> 智游·个性化旅游系统.lnk"
                    VERBATIM)
            endif()
        endif()

        # Gemini / OpenAI 大模型接口协议单元测试
        add_executable(test_llm_api
            tests/test_llm_api.cpp
            src/aigc/aigc_animator.cpp
            src/aigc/llm_client.cpp
            include/aigc/aigc_animator.h
            include/aigc/llm_client.h
        )
        target_include_directories(test_llm_api PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
        )
        target_link_libraries(test_llm_api PRIVATE
            Qt6::Core
            Qt6::Gui
            Qt6::Network
        )
        if(WIN32)
            target_link_libraries(test_llm_api PRIVATE advapi32)
        endif()
        set_target_properties(test_llm_api PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
        add_test(NAME llm_protocol_tests COMMAND test_llm_api)

        # 瓦片磁盘缓存淘汰逻辑（LRU 语义、上限、不误删）
        add_executable(test_tile_cache
            tests/test_tile_cache.cpp
            src/ui/map_tiles.cpp
            src/ui/map_tiles.h
        )
        target_include_directories(test_tile_cache PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
        )
        target_link_libraries(test_tile_cache PRIVATE
            ts_core
            Qt6::Core
        )
        set_target_properties(test_tile_cache PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
        add_test(NAME tile_cache_prune COMMAND test_tile_cache)

        # 流式链路手动验收工具：跑之前先起 tools/fake_llm_server.py。
        # 不进 ctest——它依赖本地假服务，CI 上没有。
        add_executable(stream_probe
            tests/stream_probe.cpp
            src/aigc/llm_client.cpp
            src/aigc/llm_stream.cpp
            include/aigc/llm_client.h
            include/aigc/llm_stream.h
        )
        target_include_directories(stream_probe PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
        )
        target_link_libraries(stream_probe PRIVATE
            Qt6::Core
            Qt6::Gui
            Qt6::Network
        )
        if(WIN32)
            target_link_libraries(stream_probe PRIVATE advapi32)
        endif()

        # 富文本「伪按钮」手动验收工具：验证锚点点击真的会发出 anchorClicked。
        # 不进 ctest——需要 GUI 平台插件，且它测的是交互而不是数据逻辑。
        add_executable(anchor_probe tests/anchor_probe.cpp)
        # 探针要和界面共用同一份 href 协议（include/ui/comment_action.h），
        # 否则它测的是自己手写的格式，解析端改坏了也照样 PASS。
        target_include_directories(anchor_probe PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
        )
        target_link_libraries(anchor_probe PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
        set_target_properties(anchor_probe PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
        set_target_properties(stream_probe PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

        # 本机 WorkBuddy 反向代理端到端验证探针（需先启动 tools/workbuddy_bridge.mjs）
        add_executable(workbuddy_probe
            tests/workbuddy_probe.cpp
            src/aigc/aigc_animator.cpp
            src/aigc/llm_client.cpp
            src/aigc/llm_stream.cpp
            include/aigc/aigc_animator.h
            include/aigc/llm_client.h
            include/aigc/llm_stream.h
            resources/workbuddy.qrc
        )
        target_include_directories(workbuddy_probe PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
        )
        target_link_libraries(workbuddy_probe PRIVATE
            Qt6::Core
            Qt6::Gui
            Qt6::Network
        )
        if(WIN32)
            target_link_libraries(workbuddy_probe PRIVATE advapi32)
        endif()
        set_target_properties(workbuddy_probe PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

        # 服务器存储端到端自检：用与 GUI 完全相同的 RemoteStore 代码路径
        # 对一个运行中的服务器做「注册 -> 画像 -> 日记」往返验证。
        # 不连数据库、不依赖 GUI，可在 CI 或部署后直接执行。
        add_executable(remote_check
            tools/remote_check.cpp
            src/ui/remote_store.cpp
            src/ui/remote_store.h
        )
        target_include_directories(remote_check PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
        )
        target_link_libraries(remote_check PRIVATE
            travel_diary_core
            Qt6::Core
            Qt6::Network
        )
        set_target_properties(remote_check PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

        # 矢量瓦片单元测试：编解码往返、非法输入、层级推导、样式单调性。
        # 只依赖 QtCore/QtGui，不需要窗口与网络。
        add_executable(test_vector_tile
            tests/test_vector_tile.cpp
            src/ui/vector_tile.cpp
            src/ui/vector_tile.h
            src/ui/map_style.cpp
            src/ui/map_style.h
            src/ui/tile_source.cpp
            src/ui/tile_source.h
            src/ui/map_quality.cpp
            src/ui/map_quality.h
            src/ui/map_renderer.cpp
            src/ui/map_renderer.h
            src/ui/map_road_extractor.cpp
            src/ui/map_road_extractor.h
            src/ui/map_landuse_extractor.cpp
            src/ui/map_landuse_extractor.h
            src/ui/map_tiles.cpp
            src/ui/map_tiles.h
        )
        target_include_directories(test_vector_tile PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
        )
        target_link_libraries(test_vector_tile PRIVATE
            ts_core
            Qt6::Core
            Qt6::Gui
        )
        set_target_properties(test_vector_tile PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
        add_test(NAME vector_tile_unit COMMAND test_vector_tile)
    else()
        message(WARNING "Qt6 not found -> GUI target skipped (core libraries and tests still build). "
                        "Pass -DCMAKE_PREFIX_PATH=<Qt>/6.8.0/mingw_64 to enable it.")
    endif()
endif()
