# SPDX-License-Identifier: GPL-3.0-only
# libthirdplanet.so: NACHTFAHRT's engine and app (third-planet/, unchanged but for docs/PROVENANCE.md), the host around
# them (host/) and Android (android/). The tests are built by tools/*-tests.sh.
cmake_minimum_required(VERSION 3.22)
project(thirdplanet LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(oboe REQUIRED CONFIG)
set(P third-planet/src)
set(ENGINE host/engine_android.cpp ${P}/app_unit.cpp ${P}/power.cpp ${P}/sky.cpp ${P}/progression.cpp)
set(OURS host/controls.cpp host/session.cpp host/host.cpp android/output.cpp android/jni.cpp android/usb/usb_io.cpp android/usb/usb_pump.cpp)
add_library(thirdplanet SHARED ${ENGINE} ${OURS})
target_include_directories(thirdplanet PRIVATE ${P})
# -O2 as in the null tests. Never -ffast-math: the sound would no longer be the FM-1's bit for bit.
target_compile_options(thirdplanet PRIVATE -O2 -fvisibility=hidden -ffunction-sections -fdata-sections)
set_source_files_properties(${ENGINE} PROPERTIES COMPILE_OPTIONS -w)
set_source_files_properties(${OURS} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wno-missing-field-initializers;-Wno-unused-parameter")
target_link_libraries(thirdplanet PRIVATE oboe::oboe log android)
target_link_options(thirdplanet PRIVATE -Wl,--gc-sections -Wl,-z,max-page-size=16384)
