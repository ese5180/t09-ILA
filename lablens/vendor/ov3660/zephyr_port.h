/* Zephyr transport and timing for Espressif's OV3660 register driver. */
#pragma once
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
int SCCB_Read16(uint8_t address, uint16_t reg);
int SCCB_Write16(uint8_t address, uint16_t reg, uint8_t value);
#define portTICK_PERIOD_MS 1
#define vTaskDelay(ms) k_msleep(ms)
#define ESP_LOGE(tag, fmt, ...) printk("%s: " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW ESP_LOGE
#define ESP_LOGI ESP_LOGE
#define ESP_LOGD(tag, ...) do { (void)(tag); } while (0)
/* LCD_CAM owns XCLK; sensor callbacks must not reconfigure it. */
static inline int xclk_timer_conf(int timer, unsigned hz) { return -ENOTSUP; }
