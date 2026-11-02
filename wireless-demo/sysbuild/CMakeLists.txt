# SPDX-License-Identifier: Apache-2.0
# Make an ordinary sysbuild use the project's private key, never a sample key.
file(TO_CMAKE_PATH "${APP_DIR}" lablens_app_dir)
set(lablens_key "${lablens_app_dir}/.keys/lablens-signing.pem")
if(NOT DEFINED SB_CONFIG_BOOT_SIGNATURE_KEY_FILE OR
   "${SB_CONFIG_BOOT_SIGNATURE_KEY_FILE}" STREQUAL "")
  if(NOT EXISTS "${lablens_key}")
    execute_process(
      COMMAND "${WEST_PYTHON}" "${lablens_app_dir}/tools/demo.py" keygen
      RESULT_VARIABLE keygen_result)
    if(NOT keygen_result EQUAL 0)
      message(FATAL_ERROR "Could not generate the local LabLens signing key")
    endif()
  endif()
  set(SB_CONFIG_BOOT_SIGNATURE_KEY_FILE "\"${lablens_key}\""
      CACHE STRING "Local LabLens signing key" FORCE)
endif()
if(NOT DEFINED EXTRA_CONF_FILE)
  set(EXTRA_CONF_FILE "${lablens_app_dir}/version-1.conf" CACHE STRING "Firmware version")
endif()
find_package(Sysbuild REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sysbuild LANGUAGES)
