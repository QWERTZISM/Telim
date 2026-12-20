# Telim — optional tgcalls call engine (batch 12).
#
# tgcalls   https://github.com/TelegramMessenger/tgcalls   LGPL-3.0
#           pinned to dfd598e4397bd152e6a7910b535607a62de3abf6 (the commit
#           tdesktop's dev branch pins as Telegram/ThirdParty/tgcalls)
# tg_owt    https://github.com/desktop-app/tg_owt          BSD-3-Clause
#           (WebRTC + bundled third-party code under their own licences),
#           built and installed separately, found with find_package.
#
# Both are linked as libraries; no source is copied into Telim. tgcalls is
# built here as its own static library target from its upstream sources
# (the list below is Telim's own, not tdesktop's build files). For LGPL
# compliance a distributed binary must let users relink against a
# modified tgcalls: ship the Telim object files or link tgcalls as a
# shared library (TELIM_TGCALLS_SHARED=ON).
#
#   -DTELIM_WITH_TGCALLS=ON
#   -DTELIM_TGCALLS_DIR=/path/to/tgcalls   (else fetched at the pin)
#   -Dtg_owt_DIR=/path/to/tg_owt/lib/cmake/tg_owt  (or CMAKE_PREFIX_PATH)

set(TELIM_TGCALLS_COMMIT dfd598e4397bd152e6a7910b535607a62de3abf6)
option(TELIM_TGCALLS_SHARED "Build tgcalls as a shared library" OFF)

set(TELIM_HAVE_TGCALLS OFF)
find_package(tg_owt QUIET)
if(NOT tg_owt_FOUND)
    message(WARNING "TELIM_WITH_TGCALLS: tg_owt not found (set tg_owt_DIR); "
                    "calls stay on the mock engine")
    return()
endif()

include(FetchContent)
if(NOT TELIM_TGCALLS_DIR)
    FetchContent_Declare(tgcalls_src
        GIT_REPOSITORY https://github.com/TelegramMessenger/tgcalls.git
        GIT_TAG ${TELIM_TGCALLS_COMMIT})
    FetchContent_GetProperties(tgcalls_src)
    if(NOT tgcalls_src_POPULATED)
        FetchContent_Populate(tgcalls_src)
    endif()
    set(TELIM_TGCALLS_DIR ${tgcalls_src_SOURCE_DIR})
endif()

# rnnoise (BSD-3-Clause, https://github.com/xiph/rnnoise, tag v0.1.1):
# tgcalls' group-call noise suppression needs it; Debian ships no -dev.
if(NOT TELIM_RNNOISE_DIR)
    FetchContent_Declare(rnnoise_src
        GIT_REPOSITORY https://github.com/xiph/rnnoise.git
        GIT_TAG v0.1.1)
    FetchContent_GetProperties(rnnoise_src)
    if(NOT rnnoise_src_POPULATED)
        FetchContent_Populate(rnnoise_src)
    endif()
    set(TELIM_RNNOISE_DIR ${rnnoise_src_SOURCE_DIR})
endif()
add_library(telim_rnnoise STATIC
    ${TELIM_RNNOISE_DIR}/src/celt_lpc.c ${TELIM_RNNOISE_DIR}/src/denoise.c
    ${TELIM_RNNOISE_DIR}/src/kiss_fft.c ${TELIM_RNNOISE_DIR}/src/pitch.c
    ${TELIM_RNNOISE_DIR}/src/rnn.c ${TELIM_RNNOISE_DIR}/src/rnn_data.c
    ${TELIM_RNNOISE_DIR}/src/rnn_reader.c)
set_target_properties(telim_rnnoise PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(telim_rnnoise PUBLIC ${TELIM_RNNOISE_DIR}/include)
target_compile_options(telim_rnnoise PRIVATE -w)
target_link_libraries(telim_rnnoise PUBLIC m)

set(_tgc ${TELIM_TGCALLS_DIR}/tgcalls)
file(GLOB _tgc_sources CONFIGURE_DEPENDS
    ${_tgc}/*.cpp
    ${_tgc}/v2/*.cpp
    ${_tgc}/group/*.cpp
    ${_tgc}/av1/*.cpp
    ${_tgc}/desktop_capturer/*.cpp
    ${_tgc}/platform/tdesktop/*.cpp
    ${_tgc}/third-party/*.cpp
    ${_tgc}/utils/*.cpp)
# Unit tests, Apple-only and encoder backends Telim does not ship.
# (v2_4_0_0/ is the legacy 4.0.0 signalling no registered version uses.)
list(FILTER _tgc_sources EXCLUDE REGEX ".*Test\\.cpp$")
list(FILTER _tgc_sources EXCLUDE REGEX ".*/av1/SvtAv1Encoder\\.cpp$")
list(FILTER _tgc_sources EXCLUDE REGEX ".*VideoToolbox.*")
foreach(_x IN LISTS TELIM_TGCALLS_EXCLUDE)
    list(FILTER _tgc_sources EXCLUDE REGEX "${_x}")
endforeach()

if(TELIM_TGCALLS_SHARED)
    add_library(telim_tgcalls SHARED ${_tgc_sources})
else()
    add_library(telim_tgcalls STATIC ${_tgc_sources})
endif()
set_target_properties(telim_tgcalls PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(telim_tgcalls PUBLIC ${_tgc} ${TELIM_TGCALLS_DIR})
target_compile_definitions(telim_tgcalls PUBLIC TGCALLS_USE_STD_OPTIONAL
                           WEBRTC_LINUX WEBRTC_POSIX)
target_compile_options(telim_tgcalls PRIVATE -w)
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
target_link_libraries(telim_tgcalls PUBLIC tg_owt::tg_owt telim_rnnoise ZLIB::ZLIB
                      OpenSSL::Crypto OpenSSL::SSL)
set(TELIM_HAVE_TGCALLS ON)
message(STATUS "tgcalls ${TELIM_TGCALLS_COMMIT}: live call engine ON")
