# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.28.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(peripheral)

target_sources(app PRIVATE
  src/main.c
)
target_sources_ifdef(CONFIG_WIFI app PRIVATE src/wifi_support.c)
if(CONFIG_LABLENS_SENSING)
  target_sources(app PRIVATE src/sensing.c src/pdm_esp32s3.c src/ov3660.c)
  target_include_directories(app PRIVATE ${ZEPHYR_BASE}/drivers/video)
endif()
