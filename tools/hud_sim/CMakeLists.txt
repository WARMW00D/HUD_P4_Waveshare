cmake_minimum_required(VERSION 3.20)
project(HudP4Sim LANGUAGES C CXX)

set(HUD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "Arduino sketch folder")
set(LVGL_DIR "" CACHE PATH "Optional local LVGL 8.4.0 source folder")
set(LV_CONF_PATH "${HUD_DIR}/arduino_libraries/lv_conf.h" CACHE FILEPATH "LVGL configuration shared with Arduino")
set(HUD_PLATFORM "" CACHE STRING "Vehicle platform override (MLB_EVO or MQB)")
set_property(CACHE HUD_PLATFORM PROPERTY STRINGS "" MLB_EVO MQB)
set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<0:>")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT EXISTS "${HUD_DIR}/src/HudView.cpp")
  message(FATAL_ERROR "HUD_DIR must point to the HUD_P4_Waveshare sketch folder")
endif()
if(NOT EXISTS "${LV_CONF_PATH}")
  message(FATAL_ERROR "LV_CONF_PATH must point to the RGB565 Arduino configuration")
endif()

if(LVGL_DIR)
  add_subdirectory("${LVGL_DIR}" "${CMAKE_BINARY_DIR}/lvgl" EXCLUDE_FROM_ALL)
else()
  include(FetchContent)
  FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git GIT_TAG v8.4.0 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(lvgl)
  set_target_properties(lvgl_examples lvgl_demos PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()

set(src "${HUD_DIR}/src")
add_library(hud_core STATIC
  Replay.cpp
  "${src}/HudCan.cpp"
  "${src}/HudView.cpp"
  "${src}/HudArt.cpp"
  "${src}/NavRoad.cpp"
  "${src}/CameraTracker.cpp"
)
target_include_directories(hud_core PUBLIC "${src}")
target_link_libraries(hud_core PUBLIC lvgl::lvgl)
if(HUD_PLATFORM STREQUAL "MQB")
  target_compile_definitions(hud_core PUBLIC HUD_PLATFORM=HUD_PLATFORM_MQB)
elseif(HUD_PLATFORM STREQUAL "MLB_EVO")
  target_compile_definitions(hud_core PUBLIC HUD_PLATFORM=HUD_PLATFORM_MLB_EVO)
elseif(NOT HUD_PLATFORM STREQUAL "")
  message(FATAL_ERROR "HUD_PLATFORM must be MLB_EVO or MQB")
endif()
if(MSVC)
  target_compile_options(hud_core PRIVATE /utf-8)
endif()

add_executable(hud_shot Shot.cpp)
target_link_libraries(hud_shot PRIVATE hud_core)

if(WIN32)
  add_executable(hud_sim WIN32 Window.cpp UsbScreen.cpp)
  target_compile_definitions(hud_sim PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(hud_sim PRIVATE hud_core comctl32 comdlg32 gdi32 hid ole32 setupapi shell32 user32 windowscodecs mfplat mfreadwrite mfuuid uuid)
  if(MSVC)
    target_compile_options(hud_sim PRIVATE /utf-8)
  elseif(MINGW)
    target_link_options(hud_sim PRIVATE -municode -Wl,--subsystem,windows)
    target_link_options(hud_shot PRIVATE -municode)
  endif()
endif()

# Optional pixel regression against the Python 0.2.58 reference frames.
if(NOT HUD_PLATFORM STREQUAL "MQB")
  add_executable(hud_parity EXCLUDE_FROM_ALL parity/Frames.cpp)
  target_link_libraries(hud_parity PRIVATE hud_core)
endif()
