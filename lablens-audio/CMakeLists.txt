cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(lablens_audio)
option(LABLENS_DUTY_CYCLE "Pause PDM reception for one second per second of audio" OFF)
if(LABLENS_DUTY_CYCLE)
  target_compile_definitions(app PRIVATE LABLENS_DUTY_CYCLE=1)
endif()
if(CONFIG_I2S_ESP32)
  message(FATAL_ERROR "Stock ESP32 I2S driver must remain disabled")
endif()
target_sources(app PRIVATE src/main.c src/activity.c drivers/i2s_lablens_pdm.c
  ${ZEPHYR_HAL_ESPRESSIF_MODULE_DIR}/components/esp_hal_i2s/i2s_hal.c
  ${ZEPHYR_HAL_ESPRESSIF_MODULE_DIR}/components/hal/hal_utils.c)
