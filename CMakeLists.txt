# 学生成绩管理系统 —— CMake 构建（Visual Studio / CLion / Linux 通用）
#   cmake -B build
#   cmake --build build --config Release
cmake_minimum_required(VERSION 3.10)
project(StudentGradeSystem C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(LIB_SOURCES
    src/util.c src/student.c src/storage.c src/stats.c src/analysis.c
    src/json.c src/config.c src/ai_client.c src/report.c src/ui.c
    src/web.c src/web_page.c)

if(MSVC)
    # 源码是 UTF-8，必须加 /utf-8，否则中文字符串会乱码
    add_compile_options(/utf-8 /W3)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra)
    if(NOT WIN32)
        add_compile_definitions(_POSIX_C_SOURCE=200809L)
    endif()
endif()

add_executable(sms ${LIB_SOURCES} src/main.c)
add_executable(test_all ${LIB_SOURCES} tests/test_all.c)
target_include_directories(test_all PRIVATE src)

if(WIN32)
    target_link_libraries(sms ws2_32 advapi32)
    target_link_libraries(test_all ws2_32 advapi32)
else()
    target_link_libraries(sms m)
    target_link_libraries(test_all m)
endif()

enable_testing()
add_test(NAME unit_tests COMMAND test_all WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
