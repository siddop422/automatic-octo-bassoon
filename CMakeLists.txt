cmake_minimum_required(VERSION 3.21)

cmake_policy(SET CMP0091 NEW)
project(HarrowPointLight LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Use the static MSVC runtime so the executable is less dependent on
# separately installed Visual C++ runtime DLLs.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(FetchContent)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(raylib)

add_executable(lighthouse Qwen_cpp_20261225_843upuvwc.cpp)
target_link_libraries(lighthouse PRIVATE raylib)

if(MSVC)
    target_compile_options(lighthouse PRIVATE /W4 /O2)
    target_compile_definitions(lighthouse PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(lighthouse PRIVATE -O2 -Wall -Wextra)
endif()
