# SPDX-License-Identifier: Apache-2.0
file(TO_CMAKE_PATH "${APP_DIR}/.keys/lablens-signing.pem" lablens_key)
if(NOT EXISTS "${lablens_key}")
  message(FATAL_ERROR "Restore .keys/lablens-signing.pem before building. See README.")
endif()
set(SB_CONFIG_BOOT_SIGNATURE_KEY_FILE "\"${lablens_key}\"" CACHE STRING "LabLens signing key" FORCE)
find_package(Sysbuild REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sysbuild LANGUAGES)
