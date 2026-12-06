# SPDX-License-Identifier: GPL-2.0-only
# wsdr-pocket: wifi-sdr's receiver on a 320x170 framebuffer handheld (M5Stack Cardputer Zero).
# wifi-sdr (and through it devourer) comes in as a pinned submodule; the spectrum DSP is wsdr-studio's.
cmake_minimum_required(VERSION 3.21)
project(wsdr_pocket CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/external/wifi-sdr/CMakeLists.txt)
  message(FATAL_ERROR "external/wifi-sdr missing: git submodule update --init external/wifi-sdr && "
                      "git -C external/wifi-sdr submodule update --init external/devourer")
endif()
add_subdirectory(external/wifi-sdr wifi-sdr EXCLUDE_FROM_ALL)

find_package(PkgConfig REQUIRED)
pkg_check_modules(FFTW3F REQUIRED IMPORTED_TARGET fftw3f)
find_package(Threads REQUIRED)

add_executable(wsdr-pocket src/main.cpp src/fb.cpp src/input.cpp src/lease.cpp src/radio.cpp src/plot.cpp src/spectrum_page.cpp
               src/map_page.cpp src/dsp.cpp src/node_api.cpp src/node_page.cpp)
target_link_libraries(wsdr-pocket PRIVATE wsdrcore iqdsp PkgConfig::FFTW3F Threads::Threads)
target_compile_options(wsdr-pocket PRIVATE -Wall -Wextra)
add_dependencies(wsdr-pocket wsdr_fw)
