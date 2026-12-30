# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.16)
project(Neo98MobileCore LANGUAGES C CXX)
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

# Use the same two minizip translation units as the iOS build or an
# existing installation. Cross builds supply their own target sysroot.
set(NEO98_MINIZIP_SOURCE "" CACHE PATH "zlib contrib/minizip source directory")
if(NEO98_MINIZIP_SOURCE)
    add_library(n98_zip_reader STATIC
        "${NEO98_MINIZIP_SOURCE}/ioapi.c" "${NEO98_MINIZIP_SOURCE}/unzip.c")
    target_compile_definitions(n98_zip_reader PRIVATE MINIZIP_FOPEN_NO_64 NOUNCRYPT)
    target_include_directories(n98_zip_reader PUBLIC "${NEO98_MINIZIP_SOURCE}")
    target_link_libraries(n98_zip_reader PRIVATE ZLIB::ZLIB)
    set_target_properties(n98_zip_reader PROPERTIES POSITION_INDEPENDENT_CODE ON)
else()
    find_path(MINIZIP_INCLUDE_DIR unzip.h PATH_SUFFIXES minizip)
    find_library(MINIZIP_LIBRARY NAMES minizip)
    if(NOT MINIZIP_LIBRARY OR NOT MINIZIP_INCLUDE_DIR)
        message(FATAL_ERROR "Install minizip or set NEO98_MINIZIP_SOURCE to zlib's contrib/minizip")
    endif()
    add_library(n98_zip_reader UNKNOWN IMPORTED)
    set_target_properties(n98_zip_reader PROPERTIES IMPORTED_LOCATION "${MINIZIP_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${MINIZIP_INCLUDE_DIR}")
endif()

# The host links the implementation of Runtime.h and its display adapter.
add_library(neo98_mobile_core STATIC Archive.cpp Audio.cpp Display.cpp Host.cpp Input.cpp Package.cpp Session.cpp)
target_compile_features(neo98_mobile_core PUBLIC cxx_std_17)
target_compile_definitions(neo98_mobile_core PUBLIC NEO98_RUNTIME_CONTENT)
target_include_directories(neo98_mobile_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(neo98_mobile_core PRIVATE n98_zip_reader ZLIB::ZLIB Threads::Threads)
set_target_properties(neo98_mobile_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Optional Win98 integration. The application supplies the guest engine and
# the platform implementation of N98Media::PlatformOutputs.
add_library(neo98_mobile_video STATIC ../runtime/Video.cpp)
target_include_directories(neo98_mobile_video PRIVATE ../../src)
target_compile_definitions(neo98_mobile_video PRIVATE NEO98_MOBILE NEO98_NO_REGISTRY_IMAGE)
target_link_libraries(neo98_mobile_video PUBLIC neo98_mobile_core)
set_target_properties(neo98_mobile_video PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CTest)
    if(BUILD_TESTING)
        foreach(test audio display display_frame dos_touch elemental_shortcut held_arrows host input package session)
            add_executable(test_${test} tests/test_${test}.cpp)
            target_compile_options(test_${test} PRIVATE -UNDEBUG)
            target_link_libraries(test_${test} PRIVATE neo98_mobile_core ZLIB::ZLIB Threads::Threads)
            add_test(NAME ${test} COMMAND test_${test})
        endforeach()
        target_include_directories(test_dos_touch PRIVATE ../../src)
        target_sources(test_audio PRIVATE ../../src/sound_mixer.cpp)
        # Run the same shared compatibility checks on development hosts.
        # Use synthetic samples so no guest disk or audio device is needed.
        foreach(test smf_timeline sound_dls sound_synth_dls win98_close_watch)
            add_executable(test_${test} ../../tools/test_${test}.cpp)
            target_compile_features(test_${test} PRIVATE cxx_std_17)
            target_compile_options(test_${test} PRIVATE -UNDEBUG)
            add_test(NAME ${test} COMMAND test_${test})
        endforeach()
        target_sources(test_sound_synth_dls PRIVATE ../../src/sound_synth.cpp)
    endif()
endif()
