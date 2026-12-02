cmake_minimum_required(VERSION 3.20)
project(travel_system VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# 若未手动传入 CMAKE_PREFIX_PATH，自动探测本机常见 Qt 6 安装目录
if(NOT DEFINED CMAKE_PREFIX_PATH)
    foreach(QT_CANDIDATE
        "E:/Qt/6.8.3/mingw_64"
        "D:/Qt/6.8.3/mingw_64"
        "C:/Qt/6.8.3/mingw_64")
        if(EXISTS "${QT_CANDIDATE}/lib/cmake/Qt6")
            list(APPEND CMAKE_PREFIX_PATH "${QT_CANDIDATE}")
            break()
        endif()
    endforeach()
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

# 1. 纯 C++ 核心数据结构、算法与日记服务静态库（无 Qt 依赖，便于成员 A/B 集成与测试）
add_library(travel_diary_core STATIC
    src/core/text_search.cpp
    src/core/compression.cpp
    src/services/diary_service.cpp
)
target_include_directories(travel_diary_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 2. 成员 C Qt 6 桌面前端程序（旅游日记社区 + 压缩存储 + AIGC 动画 + 算法基准对比）
add_executable(travel_diary_app
    include/ui/diary_main_window.h
    src/aigc/aigc_animator.cpp
    src/ui/diary_main_window.cpp
    src/ui/main.cpp
)
target_include_directories(travel_diary_app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(travel_diary_app PRIVATE
    travel_diary_core
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
)

if(WIN32)
    set_target_properties(travel_diary_app PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# 3. 成员 C 单元测试与多算法性能基准测试程序
add_executable(test_member_c
    tests/test_member_c.cpp
)
target_link_libraries(test_member_c PRIVATE
    travel_diary_core
)

enable_testing()
add_test(NAME member_c_unit_and_benchmark COMMAND test_member_c)
