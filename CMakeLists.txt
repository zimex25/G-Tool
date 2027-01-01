cmake_minimum_required(VERSION 3.15)
project(GTool VERSION 1.1.3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/O2 /W3 /utf-8)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
else()
    add_compile_options(-O2 -Wall)
endif()

file(GLOB CORE_SOURCES ${CMAKE_SOURCE_DIR}/src/gt_*.cpp)

# zstd's v0.6 decoder (Asphalt Xtreme's textures), from the zstd sources (BSD)
add_library(zstd06 STATIC src/third_party/zstd/legacy/zstd_v06.c src/third_party/zstd/legacy/zstd_err.c)
target_include_directories(zstd06 PUBLIC src/third_party/zstd/legacy)

# ---- command line tool (all platforms) ----
add_executable(gtool_cli ${CORE_SOURCES} src/main_cli.cpp)
target_include_directories(gtool_cli PRIVATE src)
target_link_libraries(gtool_cli zstd06)
if(WIN32)
    target_link_libraries(gtool_cli ole32 shell32)
endif()

# ---- Windows GUI ----
if(WIN32)
    add_executable(GTool WIN32 ${CORE_SOURCES} src/main_win32.cpp src/gtool.rc)
    target_include_directories(GTool PRIVATE src)
    target_link_libraries(GTool zstd06)
    target_compile_definitions(GTool PRIVATE UNICODE _UNICODE)
    target_link_libraries(GTool comctl32 comdlg32 shell32 ole32 uxtheme opengl32 gdi32)
    set_source_files_properties(src/gtool.rc PROPERTIES COMPILE_FLAGS "-I${CMAKE_SOURCE_DIR}/src")
    if(MINGW)
        target_link_options(GTool PRIVATE -static -static-libgcc -static-libstdc++ -municode)
        target_link_options(gtool_cli PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endif()
