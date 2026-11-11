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
set(version_file "${lablens_app_dir}/firmware-version.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${version_file}")
if(DEFINED LABLENS_VERSION)
  set(version "${LABLENS_VERSION}")
else()
  file(READ "${version_file}" version)
  string(STRIP "${version}" version)
endif()
if(NOT version MATCHES "^(0|[1-9][0-9]*)[.](0|[1-9][0-9]*)[.](0|[1-9][0-9]*)$")
  message(FATAL_ERROR "Expected a firmware version such as 1.0.1, got '${version}'")
endif()
if(CMAKE_MATCH_1 GREATER 255 OR CMAKE_MATCH_2 GREATER 255 OR CMAKE_MATCH_3 GREATER 65535)
  message(FATAL_ERROR "Version exceeds MCUboot's major.minor.patch limits (255.255.65535)")
endif()
set(wireless-demo_CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION "\"${version}+0\"" CACHE STRING "Signed application version" FORCE)
find_package(Sysbuild REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sysbuild LANGUAGES)
