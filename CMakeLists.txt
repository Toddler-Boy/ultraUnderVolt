cmake_minimum_required (VERSION 4.2.0 FATAL_ERROR)

# The C++ runtime goes into the exe, so it runs without the Visual C++ Redistributable
set (CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
set (CMAKE_CONFIGURATION_TYPES Debug Release)

set (CMAKE_CXX_FLAGS_DEBUG "/Od /Zi /GS- /EHsc")
set (CMAKE_CXX_FLAGS_RELEASE "/O1 /Ob1 /clang:-Oz /GF /GS- /Gy /Gw /EHsc /DNDEBUG")
set (CMAKE_EXE_LINKER_FLAGS_RELEASE "/INCREMENTAL:NO /OPT:REF /OPT:ICF /DEBUG:NONE")

file (READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" VERSION)
string (STRIP "${VERSION}" VERSION)

project (
	ultraUnderVolt
	VERSION ${VERSION}
	LANGUAGES CXX)

set_property (DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")

set (CMAKE_CXX_STANDARD 23)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS OFF)

add_compile_options (/MP)

add_subdirectory (Source/ultra-tiny)

add_executable (ultraUnderVolt WIN32
	Source/AppUpdate.h
	Source/Card.cpp
	Source/Card.h
	Source/CrashCheck.cpp
	Source/CrashCheck.h
	Source/Curve.cpp
	Source/Curve.h
	Source/Driver.cpp
	Source/Driver.h
	Source/GUI_EditorWindow.cpp
	Source/GUI_EditorWindow.h
	Source/LogonRun.cpp
	Source/LogonRun.h
	Source/Main.cpp
	Source/Presets.cpp
	Source/Presets.h
	Source/Profile.cpp
	Source/Profile.h
	Source/StartupTask.cpp
	Source/StartupTask.h
	Source/Tuning.cpp
	Source/Tuning.h
	Source/VfBuffers.cpp
	Source/VfBuffers.h)

target_compile_definitions (ultraUnderVolt PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX APP_VERSION="${VERSION}")
target_compile_options (ultraUnderVolt PRIVATE /W4 /GR-)
target_link_libraries (ultraUnderVolt PRIVATE ultra-tiny-updater d2d1 dwrite dwmapi taskschd wevtapi secur32 ole32 oleaut32 shell32 uuid)
set_property (DIRECTORY PROPERTY VS_STARTUP_PROJECT ultraUnderVolt)

# Curve math, buffer layout and the profile file; no GPU needed
add_executable (ultraUnderVolt_tests
	Source/Curve.cpp
	Source/Profile.cpp
	Source/VfBuffers.cpp
	Tests/Tests.cpp)

target_include_directories (ultraUnderVolt_tests PRIVATE Source)
target_compile_definitions (ultraUnderVolt_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options (ultraUnderVolt_tests PRIVATE /W4)
target_link_libraries (ultraUnderVolt_tests PRIVATE shell32 ole32)
