cmake_minimum_required (VERSION 3.20)
project (ultraUnderVolt CXX)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

# The C++ runtime goes into the exe, so it runs without the Visual C++ Redistributable.
set (CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable (ultraUnderVolt WIN32
    src/crash_check.cpp
    src/main.cpp
    src/nvapi.cpp
    src/startup_task.cpp)

target_compile_definitions (ultraUnderVolt PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
target_link_libraries (ultraUnderVolt PRIVATE d2d1 dwrite dwmapi taskschd wevtapi secur32 ole32 oleaut32 shell32 uuid)

target_compile_options (ultraUnderVolt PRIVATE /W4 /permissive-)

# Curve math and buffer layout, no GPU or Windows needed.
add_executable (ultraUnderVolt_tests tests/tests.cpp)
target_include_directories (ultraUnderVolt_tests PRIVATE src)
