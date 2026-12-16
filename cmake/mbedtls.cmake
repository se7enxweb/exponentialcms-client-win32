# Mbed TLS from its source tree EXP_MBEDTLS_DIR, as a static library exp_mbedtls configured by
# config/exp_mbedtls_config.h (on top of Mbed TLS's default configuration). Every file of library/ is compiled; what
# the configuration leaves out compiles to nothing.
#
# SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
# SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later

file(GLOB EXP_MBEDTLS_SOURCES "${EXP_MBEDTLS_DIR}/library/*.c")
# exp_seed.c is the platform glue Mbed TLS calls (entropy, clock), so it lives in the same library
add_library(exp_mbedtls STATIC ${EXP_MBEDTLS_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/src/exp_seed.c")
target_compile_definitions(exp_mbedtls PUBLIC MBEDTLS_USER_CONFIG_FILE="exp_mbedtls_config.h"
                                       PRIVATE _WIN32_WINNT=0x0500 WINVER=0x0500)
target_include_directories(exp_mbedtls PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/config" "${EXP_MBEDTLS_DIR}/include"
                                       PRIVATE "${EXP_MBEDTLS_DIR}/library")
if(NOT MSVC)
  target_compile_options(exp_mbedtls PRIVATE -w)
endif()
target_link_libraries(exp_mbedtls PUBLIC ws2_32 advapi32)
set_target_properties(exp_mbedtls PROPERTIES OUTPUT_NAME expmbedtls)
install(TARGETS exp_mbedtls ARCHIVE DESTINATION lib)
