# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.28.0)
list(APPEND ZEPHYR_EXTRA_MODULES "$ENV{ZEPHYR_BASE}/../modules/lib/memfault-firmware-sdk")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(lablens)
target_sources(app PRIVATE src/main.c src/device_info.c src/power_metrics.c)
zephyr_include_directories(config)

target_sources(app PRIVATE src/transcribe.c src/transcript_store.c src/wifi_upload.c drivers/i2s_lablens_pdm.c
  src/vision.c src/vision_store.c
  vendor/oido/tasr_nemo.c vendor/oido/kernels.c
  vendor/oido/tinyasr_lm.c vendor/oido/tasr_seg.c
  ${ZEPHYR_HAL_ESPRESSIF_MODULE_DIR}/components/esp_hal_i2s/i2s_hal.c
  ${ZEPHYR_HAL_ESPRESSIF_MODULE_DIR}/components/hal/hal_utils.c)
target_include_directories(app PRIVATE vendor/oido/include vendor/oido)
target_compile_definitions(app PRIVATE M_PI=3.14159265358979323846)

# Export the signed FOTA image after Zephyr finishes linking and signing.
if(CONFIG_BOOTLOADER_MCUBOOT AND CONFIG_BUILD_OUTPUT_BIN)
  add_custom_target(export_signed_image ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/images"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${PROJECT_BINARY_DIR}/zephyr/${CONFIG_KERNEL_BIN_NAME}.signed.bin"
      "${CMAKE_CURRENT_SOURCE_DIR}/images/${CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION}.signed.bin"
    DEPENDS zephyr_final
    VERBATIM)
endif()
