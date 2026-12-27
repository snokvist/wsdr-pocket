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
               src/map_page.cpp src/dsp.cpp src/node_api.cpp src/node_page.cpp src/elrs_page.cpp)
target_link_libraries(wsdr-pocket PRIVATE wsdrcore iqdsp PkgConfig::FFTW3F Threads::Threads)
target_compile_options(wsdr-pocket PRIVATE -Wall -Wextra)
add_dependencies(wsdr-pocket wsdr_fw)

# The ELRS page's receiver, a program of its own (it runs as root). The decoder and the hop follower are fpvNOW's, from its
# tree as it is there: what is to be changed in them is changed there.
set(FPVNOW ${CMAKE_CURRENT_SOURCE_DIR}/external/fpvNOW)
if(NOT EXISTS ${FPVNOW}/src/elrs_follow.cpp)
  message(FATAL_ERROR "external/fpvNOW missing: git submodule update --init external/fpvNOW")
endif()
add_library(elrs STATIC ${FPVNOW}/third_party/wsdr-studio/elrs.cpp ${FPVNOW}/src/elrs_follow.cpp)
target_link_libraries(elrs PUBLIC PkgConfig::FFTW3F)
# (-fno-math-errno: sqrtf as an instruction, not libm's, which is newer than the device's when this is cross-built)
target_compile_options(elrs PRIVATE -O3 -fcx-limited-range -fno-math-errno)
add_executable(elrs-rx src/elrs_rx.cpp)
target_link_libraries(elrs-rx PRIVATE elrs wsdrcore Threads::Threads)
target_compile_options(elrs-rx PRIVATE -Wall -Wextra)
