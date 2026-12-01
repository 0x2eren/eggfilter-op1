cmake_minimum_required(VERSION 3.16)
project(EggEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(EggEngine WIN32
    src/main.cpp
    src/engine.cpp
    src/bridge.cpp
    src/detect_color.cpp
)

target_include_directories(EggEngine PRIVATE src ../../driver)
target_compile_definitions(EggEngine PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(EggEngine PRIVATE kernel32 user32 gdi32 d3d11 dxgi setupapi hid ole32 winmm)

find_package(onnxruntime QUIET)
if (onnxruntime_FOUND)
    target_compile_definitions(EggEngine PRIVATE EGG_HAVE_ORT)
    target_link_libraries(EggEngine PRIVATE onnxruntime)
endif()
