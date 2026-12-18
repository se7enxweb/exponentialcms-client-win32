# exponentialcms-client-win32 - CMake for MSVC (Visual Studio 2017 and later) and MinGW-w64 (native or cross).
#
#   cmake -B build -A x64                                       MSVC, WinHTTP (Windows 7 SP1 and later)
#   cmake -B build -A Win32                                     MSVC, 32-bit
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake    MinGW-w64 from Linux
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-i686.cmake -DEXP_TRANSPORT=mbedtls -DEXP_MBEDTLS_DIR=/path/to/mbedtls
#                                                               the legacy build: Windows 2000/XP/Vista, Winsock + Mbed TLS
#   cmake -B build                                              (not Windows) the portable core and its tests only
#
# EXP_TRANSPORT: winhttp (the default), mbedtls (Winsock + Mbed TLS from the source tree EXP_MBEDTLS_DIR, built here
# with config/exp_mbedtls_config.h) or plain (Winsock, http:// only). Writes libexpclient (expclient.lib with MSVC), expcat.exe
# and ExpReader.exe; `cmake --install` puts them with the headers into a directory to zip.
#
# SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
# SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later

cmake_minimum_required(VERSION 3.16)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" EXP_VERSION LIMIT_COUNT 1)
project(exponentialcms-client-win32 VERSION ${EXP_VERSION} LANGUAGES C)

set(EXP_TRANSPORT "winhttp" CACHE STRING "winhttp, mbedtls or plain")
set_property(CACHE EXP_TRANSPORT PROPERTY STRINGS winhttp mbedtls plain)
set(EXP_MBEDTLS_DIR "" CACHE PATH "the Mbed TLS source tree (EXP_TRANSPORT=mbedtls)")
option(EXP_BUILD_EXAMPLES "expcat and ExpReader" ON)
option(EXP_BUILD_TESTS "the decoder test and the mock server tests" ON)

set(EXP_CORE src/exp_json.c src/exp_client.c src/exp_api.c)

if(MSVC)
  # the static runtime: the programs need no Visual C++ redistributable
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS)
  add_compile_options(/W3)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

# ------------------------------------------------------------------ not Windows: the core and its tests only
if(NOT WIN32)
  add_library(expclient STATIC ${EXP_CORE} tests/stub_net.c)
  target_include_directories(expclient PUBLIC include PRIVATE src)
  target_compile_options(expclient PRIVATE -Werror)
  if(EXP_BUILD_TESTS)
    enable_testing()
    add_executable(test_decode tests/test_decode.c)
    target_include_directories(test_decode PRIVATE src)
    target_link_libraries(test_decode PRIVATE expclient)
    add_test(NAME decode COMMAND test_decode WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    # the core's HTTP/1.1 against a mock server in memory (the test is the transport): GET, POST with a JSON body,
    # If-None-Match and 304, problems
    add_executable(test_http tests/test_http.c ${EXP_CORE})
    target_include_directories(test_http PRIVATE include src)
    target_compile_options(test_http PRIVATE -Werror)
    add_test(NAME http COMMAND test_http WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    # the portable core and the CLI as strict C89 (the transports use Windows headers that are not)
    add_custom_target(c89 ALL
      COMMAND ${CMAKE_C_COMPILER} -std=c89 -pedantic-errors -Wall -Wextra -Wno-unused-parameter
              -Wdeclaration-after-statement -Werror -fsyntax-only -I${CMAKE_CURRENT_SOURCE_DIR}/include
              -I${CMAKE_CURRENT_SOURCE_DIR}/src ${EXP_CORE} examples/cli/expcat.c
      WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      COMMENT "the core and expcat as strict C89")
  endif()
  return()
endif()

# ------------------------------------------------------------------ the transport
if(EXP_TRANSPORT STREQUAL "winhttp")
  set(EXP_NET src/exp_net_winhttp.c)
  set(EXP_NET_DEFS EXP_NATIVE_HTTP _WIN32_WINNT=0x0601 WINVER=0x0601)
  set(EXP_NET_LIBS winhttp)
elseif(EXP_TRANSPORT STREQUAL "mbedtls" OR EXP_TRANSPORT STREQUAL "plain")
  set(EXP_NET src/exp_net_mbedtls.c)
  set(EXP_NET_DEFS _WIN32_WINNT=0x0500 WINVER=0x0500)
  set(EXP_NET_LIBS ws2_32)
  if(EXP_TRANSPORT STREQUAL "plain")
    list(APPEND EXP_NET_DEFS EXP_NO_TLS)
  else()
    if(NOT EXISTS "${EXP_MBEDTLS_DIR}/include/mbedtls/ssl.h")
      message(FATAL_ERROR "EXP_MBEDTLS_DIR must name a Mbed TLS source tree (scripts/fetch-deps.sh)")
    endif()
    include(cmake/mbedtls.cmake)
    list(APPEND EXP_NET_LIBS exp_mbedtls advapi32)
  endif()
else()
  message(FATAL_ERROR "EXP_TRANSPORT must be winhttp, mbedtls or plain")
endif()
message(STATUS "exponentialcms-client-win32 ${EXP_VERSION}: transport ${EXP_TRANSPORT}")

add_library(expclient STATIC ${EXP_CORE} ${EXP_NET})
target_include_directories(expclient PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>
                                     PRIVATE src)
target_compile_definitions(expclient PRIVATE ${EXP_NET_DEFS})
target_link_libraries(expclient PUBLIC ${EXP_NET_LIBS})
if(MSVC)
  set_target_properties(expclient PROPERTIES OUTPUT_NAME expclient)
endif()

if(MINGW)
  # one file to copy: no libgcc or winpthread DLLs beside the programs
  set(EXP_STATIC_LINK -static -static-libgcc)
  if(EXP_TRANSPORT STREQUAL "winhttp")
    set(EXP_OS_VERSION 6,--minor-subsystem-version,1)
  else()
    # the PE header says Windows 2000 (5.0), so the loader of Windows 2000 and XP accepts the programs
    set(EXP_OS_VERSION 5,--minor-subsystem-version,0)
  endif()
endif()

if(EXP_BUILD_EXAMPLES)
  add_executable(expcat examples/cli/expcat.c)
  target_link_libraries(expcat PRIVATE expclient)
  add_executable(ExpReader WIN32 examples/reader/ExpReader.c examples/reader/ExpReader.rc)
  target_compile_definitions(ExpReader PRIVATE UNICODE _UNICODE ${EXP_NET_DEFS})
  target_include_directories(ExpReader PRIVATE examples/reader)
  target_link_libraries(ExpReader PRIVATE expclient comctl32 shell32)
  if(MSVC)
    # MSVC embeds the manifest itself (from the source list); windres takes it from the .rc
    target_sources(ExpReader PRIVATE examples/reader/ExpReader.manifest)
    set_source_files_properties(examples/reader/ExpReader.rc PROPERTIES COMPILE_DEFINITIONS EXP_NO_RC_MANIFEST)
  endif()
  if(MINGW)
    foreach(t expcat ExpReader)
      target_link_options(${t} PRIVATE ${EXP_STATIC_LINK} -Wl,--major-subsystem-version,${EXP_OS_VERSION})
    endforeach()
  endif()
  install(TARGETS expcat ExpReader RUNTIME DESTINATION .)
endif()

if(EXP_BUILD_TESTS)
  enable_testing()
  add_executable(test_decode tests/test_decode.c)
  target_include_directories(test_decode PRIVATE src)
  target_link_libraries(test_decode PRIVATE expclient)
  if(MINGW)
    target_link_options(test_decode PRIVATE ${EXP_STATIC_LINK})
  endif()
  add_test(NAME decode COMMAND test_decode WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  if(EXP_TRANSPORT STREQUAL "winhttp")
    # WinHTTP against a Winsock mock server on 127.0.0.1: the method, the JSON body, If-None-Match, the ETag, problems
    add_executable(test_winhttp tests/test_winhttp.c)
    target_link_libraries(test_winhttp PRIVATE expclient ws2_32)
    if(MINGW)
      target_link_options(test_winhttp PRIVATE ${EXP_STATIC_LINK})
    endif()
    add_test(NAME winhttp COMMAND test_winhttp WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  endif()
endif()

install(TARGETS expclient ARCHIVE DESTINATION lib)
install(DIRECTORY include/exponential DESTINATION include)
install(DIRECTORY examples DESTINATION .)
install(FILES README.md CHANGELOG.md LICENSING.md LICENSE-MIT LICENSE-LGPL-2.1-or-later LICENSE-GPL-2.0-or-later
        DESTINATION .)
