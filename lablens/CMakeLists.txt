# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.28.0)
list(APPEND ZEPHYR_EXTRA_MODULES "$ENV{ZEPHYR_BASE}/../modules/lib/memfault-firmware-sdk")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(lablens)
target_sources(app PRIVATE src/main.c src/device_info.c src/power_metrics.c)
zephyr_include_directories(config)
