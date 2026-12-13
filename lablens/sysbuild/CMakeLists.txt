# SPDX-License-Identifier: Apache-2.0
set(LABLENS_SIGNING_KEY "${APP_DIR}/.keys/lablens-signing.pem" CACHE FILEPATH "MCUboot signing key")
file(TO_CMAKE_PATH "${LABLENS_SIGNING_KEY}" lablens_key)
if(NOT EXISTS "${lablens_key}")
  message(FATAL_ERROR "Signing key missing: ${lablens_key}")
endif()
set(SB_CONFIG_BOOT_SIGNATURE_KEY_FILE "\"${lablens_key}\"" CACHE STRING "LabLens signing key" FORCE)
find_package(Sysbuild REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sysbuild LANGUAGES)
