cmake_minimum_required(VERSION 3.24)
project(AsciiWallpaper LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT FFMPEG_ROOT AND DEFINED ENV{FFMPEG_ROOT} AND NOT "$ENV{FFMPEG_ROOT}" STREQUAL "")
  file(TO_CMAKE_PATH "$ENV{FFMPEG_ROOT}" FFMPEG_ROOT)
endif()
if(NOT FFMPEG_ROOT)
  message(FATAL_ERROR "Set FFMPEG_ROOT to a shared FFmpeg build: pass -DFFMPEG_ROOT=<path> or set the FFMPEG_ROOT environment variable.")
endif()

add_executable(AsciiWallpaper WIN32
  resources/app.rc
  src/main.cpp
  src/common.cpp
  src/settings.cpp
  src/thumbnail.cpp
  src/media.cpp
  src/renderer.cpp
  src/desktop.cpp
  src/app.cpp
  src/ui.cpp
)

target_include_directories(AsciiWallpaper PRIVATE src "${FFMPEG_ROOT}/include")
target_compile_definitions(AsciiWallpaper PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_compile_options(AsciiWallpaper PRIVATE /utf-8 /W3 /EHsc /MP)

set(FFMPEG_LIBS
  "${FFMPEG_ROOT}/lib/avformat.lib"
  "${FFMPEG_ROOT}/lib/avcodec.lib"
  "${FFMPEG_ROOT}/lib/avutil.lib"
  "${FFMPEG_ROOT}/lib/swscale.lib"
  "${FFMPEG_ROOT}/lib/swresample.lib"
)
target_link_libraries(AsciiWallpaper PRIVATE ${FFMPEG_LIBS}
  d3d11 dxgi d3dcompiler dcomp dwmapi ole32 oleaut32 uuid shell32 shlwapi
  psapi powrprof wtsapi32 winmm comctl32 gdi32 user32 advapi32)

set_target_properties(AsciiWallpaper PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin")

foreach(dll avcodec-63.dll avformat-63.dll avutil-61.dll swscale-10.dll swresample-7.dll)
  add_custom_command(TARGET AsciiWallpaper POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${FFMPEG_ROOT}/bin/${dll}" "$<TARGET_FILE_DIR:AsciiWallpaper>/${dll}")
endforeach()
