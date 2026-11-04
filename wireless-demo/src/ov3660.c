/* SPDX-License-Identifier: Apache-2.0
 * Minimal Zephyr OV3660 driver: 320x240 RGB565, automatic exposure/white balance.
 * Register initialization/timing derives from Espressif esp32-camera v2.1.3;
 * see vendor/LICENSE.esp32-camera. No FreeRTOS or Arduino dependency.
 */
#define DT_DRV_COMPAT ovti_ov3660
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/video.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/video/video.h>
#include "video_common.h"
#include "vendor/ov3660_defaults.h"

LOG_MODULE_REGISTER(lablens_ov3660, LOG_LEVEL_INF);
struct ov3660_config { struct i2c_dt_spec bus; };
struct ov3660_data { struct video_format format; bool streaming; };

static int write_reg(const struct device *dev, uint16_t reg, uint8_t value)
{
 const struct ov3660_config *cfg = dev->config;
 uint8_t data[] = {reg >> 8, reg & 0xff, value};
 return i2c_write_dt(&cfg->bus, data, sizeof(data));
}

static int read_reg(const struct device *dev, uint16_t reg, uint8_t *value)
{
 const struct ov3660_config *cfg = dev->config;
 uint8_t address[] = {reg >> 8, reg & 0xff};
 return i2c_write_read_dt(&cfg->bus, address, sizeof(address), value, 1);
}

static int set_format(const struct device *dev, struct video_format *fmt)
{
 struct ov3660_data *data = dev->data;
 if (fmt->type != VIDEO_BUF_TYPE_OUTPUT || fmt->width != 320 || fmt->height != 240 ||
     fmt->pixelformat != VIDEO_PIX_FMT_RGB565) return -ENOTSUP;
 if (data->streaming) return -EBUSY;
 fmt->pitch = 640;
 fmt->size = 153600;
 data->format = *fmt;
 return 0;
}

static int get_format(const struct device *dev, struct video_format *fmt)
{
 *fmt = ((struct ov3660_data *)dev->data)->format;
 return 0;
}

static int set_stream(const struct device *dev, bool enabled, enum video_buf_type type)
{
 struct ov3660_data *data = dev->data;
 if (type != VIDEO_BUF_TYPE_OUTPUT) return -ENOTSUP;
 int err = write_reg(dev, SYSTEM_CTROL0, enabled ? 0x02 : 0x42);
 if (!err) data->streaming = enabled;
 return err;
}

static const struct video_format_cap formats[] = {
 {.pixelformat = VIDEO_PIX_FMT_RGB565, .width_min = 320, .width_max = 320,
  .width_step = 1, .height_min = 240, .height_max = 240, .height_step = 1},
 {0},
};

static int get_caps(const struct device *dev, struct video_caps *caps)
{
 ARG_UNUSED(dev);
 caps->format_caps = formats;
 caps->min_vbuf_count = 2;
 return 0;
}

static int init_sensor(const struct device *dev)
{
 const struct ov3660_config *cfg = dev->config;
 if (!i2c_is_ready_dt(&cfg->bus)) return -ENODEV;
 uint8_t high, low;
 int err = read_reg(dev, 0x300a, &high);
 if (!err) err = read_reg(dev, 0x300b, &low);
 if (err) return err;
 if (high != 0x36 || low != 0x60) {
  LOG_ERR("Expected OV3660, read PID %02x%02x", high, low);
  return -ENODEV;
 }
 for (size_t i = 0; sensor_default_regs[i][0] != REGLIST_TAIL; ++i) {
  uint16_t reg = sensor_default_regs[i][0];
  if (reg == REG_DLY) k_msleep(sensor_default_regs[i][1]);
  else {
   err = write_reg(dev, reg, sensor_default_regs[i][1]);
   if (err) return err;
  }
 }
 /* QVGA 4:3 crop, binning and scale; 16 MHz XCLK, approx. 8 MHz PCLK.
  * RGB565 high byte first on the sensor bus; DVP byte order is not inverted.
  */
 static const uint16_t qvga[][2] = {
  {0x501f, 0x01}, {0x4300, 0x61},
  {0x3800, 0x00}, {0x3801, 0x00}, {0x3802, 0x00}, {0x3803, 0x00},
  {0x3804, 0x08}, {0x3805, 0x1f}, {0x3806, 0x06}, {0x3807, 0x0b},
  {0x3808, 0x01}, {0x3809, 0x40}, {0x380a, 0x00}, {0x380b, 0xf0},
  {0x380c, 0x08}, {0x380d, 0xfc}, {0x380e, 0x03}, {0x380f, 0x0f},
  {0x3810, 0x00}, {0x3811, 0x08}, {0x3812, 0x00}, {0x3813, 0x02},
  {0x5001, 0xa3}, {0x3820, 0x01}, {0x3821, 0x01}, {0x4514, 0xaa},
  {0x4520, 0x0b}, {0x3814, 0x31}, {0x3815, 0x31},
  {0x303a, 0x00}, {0x303b, 0x08}, {0x303c, 0x11}, {0x303d, 0x02},
  {0x3824, 0x04}, {0x460c, 0x22}, {0x3008, 0x42},
 };
 for (size_t i = 0; i < ARRAY_SIZE(qvga); ++i) {
  err = write_reg(dev, qvga[i][0], qvga[i][1]);
  if (err) return err;
 }
 struct video_format fmt = {.type = VIDEO_BUF_TYPE_OUTPUT, .pixelformat = VIDEO_PIX_FMT_RGB565,
                            .width = 320, .height = 240};
 LOG_INF("OV3660 detected; configured 320x240 RGB565 capture");
 return set_format(dev, &fmt);
}

static DEVICE_API(video, ov3660_api) = {
 .set_format = set_format, .get_format = get_format, .get_caps = get_caps, .set_stream = set_stream,
};
static const struct ov3660_config config = {.bus = I2C_DT_SPEC_INST_GET(0)};
static struct ov3660_data data;
DEVICE_DT_INST_DEFINE(0, init_sensor, NULL, &data, &config, POST_KERNEL,
                      CONFIG_VIDEO_INIT_PRIORITY, &ov3660_api);
VIDEO_DEVICE_DEFINE(lablens_ov3660, DEVICE_DT_INST_GET(0), NULL);
