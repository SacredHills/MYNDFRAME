cmake_minimum_required(VERSION 3.21)
project(MyndFrame VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Test Concurrent OpenGL Network)
find_package(Qt6 6.4 QUIET OPTIONAL_COMPONENTS Multimedia)
# libzip: pkg-config first (Linux/Homebrew; Debian's CMake package config is broken),
# then the CMake package (vcpkg on Windows).
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(LIBZIP QUIET IMPORTED_TARGET libzip)
endif()
if(TARGET PkgConfig::LIBZIP)
  set(MYND_ZIP_TARGET PkgConfig::LIBZIP)
else()
  find_package(libzip CONFIG REQUIRED)
  set(MYND_ZIP_TARGET libzip::zip)
endif()

# Qt Advanced Docking System (LGPL-2.1): free-form docking (any panel, including the canvas, can be docked anywhere). Built as a shared
# library so the LGPL relinking obligation is met by simply replacing the library. Pinned to a release tag.
include(FetchContent)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC OFF CACHE BOOL "" FORCE)
FetchContent_Declare(qtads
  GIT_REPOSITORY https://github.com/githubuser0xFFFF/Qt-Advanced-Docking-System.git
  GIT_TAG v5.1.1)
FetchContent_MakeAvailable(qtads)

if(MSVC)
  add_compile_options(/W3 /permissive- /utf-8 /Zc:__cplusplus)
  add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

# ---- Engine library: document model, drawing, compositing, project IO (no widgets) ----
add_library(myndcore STATIC
  src/Core/Settings.cpp
  src/Core/UndoCommands.cpp
  src/Core/ProjectIO.cpp
  src/Core/Autosave.cpp
  src/Core/Exporter.cpp
  src/Core/Ffmpeg.cpp
  src/Mcp/McpServer.cpp
  src/Core/SvgExport.cpp
  src/Core/VideoExport.cpp
  src/Scene/VectorShape.cpp
  src/Scene/TextContent.cpp
  src/Scene/Animation.cpp
  src/Scene/Property.cpp
  src/Scene/ShapeMorph.cpp
  src/Scene/Playback.cpp
  src/Scene/Layer.cpp
  src/Scene/LayerFx.cpp
  src/Graphics/Effects.cpp
  src/Graphics/GpuEffects.cpp
  src/Audio/AudioClip.cpp
  src/Audio/AudioMixer.cpp
  src/Scene/Document.cpp
  src/Drawing/BrushEngine.cpp
  src/Drawing/FloodFill.cpp
  src/Graphics/Compositor.cpp
  src/Scene3D/Scene3D.cpp
  src/Scene3D/Anim3D.cpp
  src/Scene3D/Render3D.cpp
  src/Scene3D/RenderGpu.cpp
  src/Scene3D/ModelImport.cpp
  src/Scene3D/ImportObj.cpp
  src/Scene3D/ImportGltf.cpp
  src/Scene3D/ImportFbx.cpp
)
target_include_directories(myndcore PUBLIC src)
if(TARGET Qt6::Multimedia)
  target_link_libraries(myndcore PUBLIC Qt6::Multimedia)
  target_compile_definitions(myndcore PUBLIC MYND_HAS_MULTIMEDIA)
  message(STATUS "Qt Multimedia found: audio decoding (MP3/OGG/...) and playback enabled")
else()
  message(WARNING "Qt Multimedia not found: audio playback and non-WAV decoding are disabled")
endif()
target_link_libraries(myndcore PUBLIC Qt6::Core Qt6::Gui Qt6::Network Qt6::Concurrent Qt6::OpenGL ${MYND_ZIP_TARGET})

# ---- Application UI ----
add_library(myndui STATIC
  src/UI/EditorSession.cpp
  src/UI/Tools.cpp
  src/UI/CanvasView.cpp
  src/UI/Panels.cpp
  src/UI/EffectsPanel.cpp
  src/UI/Icons.cpp
  src/UI/AnimationActions.cpp
  src/UI/TimelinePanel.cpp
  src/UI/ExposureSheet.cpp
  src/UI/OnionSkinPanel.cpp
  src/UI/PropertiesPanel.cpp
  src/UI/GraphEditor.cpp
  src/UI/SymbolActions.cpp
  src/UI/SymbolPanel.cpp
  src/UI/Scene3DActions.cpp
  src/UI/Scene3DPanel.cpp
  src/UI/Viewport3D.cpp
  src/UI/AudioEngine.cpp
  src/UI/Workspaces.cpp
  src/UI/McpTools.cpp
  src/UI/MainWindow.cpp
)
target_link_libraries(myndui PUBLIC myndcore Qt6::Widgets ads::qtadvanceddocking-qt6)

# On Windows the DLL must sit next to every executable that uses it.
function(mynd_copy_ads target)
  if(WIN32)
    add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:ads::qtadvanceddocking-qt6> $<TARGET_FILE_DIR:${target}>)
  endif()
endfunction()

add_executable(myndframe src/main.cpp)
target_link_libraries(myndframe PRIVATE myndui)
mynd_copy_ads(myndframe)
if(WIN32)
  set_target_properties(myndframe PROPERTIES WIN32_EXECUTABLE ON)  # GUI subsystem: no console window
elseif(APPLE)
  set_target_properties(myndframe PROPERTIES MACOSX_BUNDLE ON)
endif()

# Console helper for AI apps that start MCP servers as programs (stdin/stdout); forwards to the running app.
add_executable(myndframe-mcp src/mcp_bridge.cpp)
target_link_libraries(myndframe-mcp PRIVATE Qt6::Core Qt6::Network)

# ---- Tests ----
enable_testing()
function(myndframe_test name)
  if(NOT EXISTS ${CMAKE_SOURCE_DIR}/tests/${name}.cpp)
    return()
  endif()
  add_executable(${name} tests/${name}.cpp)
  target_link_libraries(${name} PRIVATE myndui Qt6::Test)
  mynd_copy_ads(${name})
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()
myndframe_test(test_animation)
myndframe_test(test_playback)
myndframe_test(test_property)
myndframe_test(test_symbols)
myndframe_test(test_scene3d)
myndframe_test(test_import3d)
myndframe_test(test_anim3d)
myndframe_test(test_layer3d)
myndframe_test(test_effects)
myndframe_test(test_gpu_effects)
myndframe_test(test_gpu_render3d)
myndframe_test(test_export)
myndframe_test(test_document)
myndframe_test(test_projectio)
myndframe_test(test_drawing)
myndframe_test(test_compositor)
myndframe_test(test_ui_workflow)
myndframe_test(test_ui_animation)
myndframe_test(test_ui_keyframes)
myndframe_test(test_audio)
myndframe_test(test_video)
myndframe_test(test_svg)
myndframe_test(test_mcp)
myndframe_test(test_ui_audio)
myndframe_test(test_ui_3d)
