/* OV3660 Zephyr video adapter. Register programming stays in the vendor driver. */
#define DT_DRV_COMPAT ovti_ov3660
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/video.h>
#include <zephyr/video/video.h>
#include "video_common.h"
#include "ov3660.h"
#include "zephyr_port.h"

static const struct i2c_dt_spec bus = I2C_DT_SPEC_INST_GET(0);
static sensor_t sensor;
static struct video_format current;
static struct video_ctrl quality;
static bool streaming;

/* OV3660 uses 16-bit register addresses, unlike the OV2640. */
int SCCB_Read16(uint8_t address, uint16_t reg)
{
    uint8_t request[] = {reg >> 8, reg}, value;
    int err = i2c_write_read(bus.bus, address, request, sizeof(request), &value, 1);
    return err ? err : value;
}
int SCCB_Write16(uint8_t address, uint16_t reg, uint8_t value)
{
    uint8_t request[] = {reg >> 8, reg, value};
    return i2c_write(bus.bus, request, sizeof(request), address);
}

static const struct video_format_cap formats[] = {
    {.pixelformat = VIDEO_PIX_FMT_RGB565, .width_min = 240, .width_max = 240,
     .height_min = 240, .height_max = 240, .width_step = 1, .height_step = 1},
    {.pixelformat = VIDEO_PIX_FMT_JPEG, .width_min = 320, .width_max = 320,
     .height_min = 240, .height_max = 240, .width_step = 1, .height_step = 1},
    {0}
};
static int set_format(const struct device *dev, struct video_format *fmt)
{
    if (streaming) { return -EBUSY; }
    bool jpeg = fmt->pixelformat == VIDEO_PIX_FMT_JPEG;
    if (fmt->type != VIDEO_BUF_TYPE_OUTPUT || fmt->height != 240 ||
        fmt->width != (jpeg ? 320 : 240) ||
        (!jpeg && fmt->pixelformat != VIDEO_PIX_FMT_RGB565)) { return -ENOTSUP; }
    int err = sensor.set_pixformat(&sensor, jpeg ? PIXFORMAT_JPEG : PIXFORMAT_RGB565);
    if (!err) { err = sensor.set_framesize(&sensor, jpeg ? FRAMESIZE_QVGA : FRAMESIZE_240X240); }
    /* Format tables wake the sensor; keep it asleep until DMA is ready. */
    if (!err) { err = SCCB_Write16(bus.addr, 0x3008, 0x42); }
    if (err) { return -EIO; }
    fmt->pitch = jpeg ? 0 : fmt->width * 2;
    fmt->size = fmt->pitch * fmt->height;
    current = *fmt;
    return 0;
}
static int get_format(const struct device *dev, struct video_format *fmt)
{ *fmt = current; return 0; }
static int get_caps(const struct device *dev, struct video_caps *caps)
{ caps->format_caps = formats; return 0; }
static int set_stream(const struct device *dev, bool enable, enum video_buf_type type)
{
    if (type != VIDEO_BUF_TYPE_OUTPUT) { return -ENOTSUP; }
    int err = SCCB_Write16(bus.addr, 0x3008, enable ? 0x02 : 0x42);
    if (!err) { streaming = enable; }
    return err;
}
static int set_ctrl(const struct device *dev, uint32_t id)
{
    if (id != VIDEO_CID_JPEG_COMPRESSION_QUALITY) { return -ENOTSUP; }
    return sensor.set_quality(&sensor, quality.val) ? -EIO : 0;
}
static int init(const struct device *dev)
{
    if (!i2c_is_ready_dt(&bus)) { printk("OV3660: I2C bus unavailable\n"); return -ENODEV; }
    int high = SCCB_Read16(bus.addr, 0x300a), low = SCCB_Read16(bus.addr, 0x300b);
    if (high < 0 || low < 0) {
        printk("OV3660: sensor read failed (%d, %d); check ribbon and XCLK\n", high, low);
        return -EIO;
    }
    if (((high << 8) | low) != OV3660_PID) {
        printk("OV3660: unexpected chip ID 0x%04x\n", (high << 8) | low);
        return -ENODEV;
    }
    sensor.slv_addr = bus.addr;
    sensor.xclk_freq_hz = DT_PROP(DT_CHOSEN(zephyr_camera), cam_clk);
    esp32_camera_ov3660_init(&sensor);
    int err = sensor.reset(&sensor);
    struct video_format fmt = {.type = VIDEO_BUF_TYPE_OUTPUT,
        .pixelformat = VIDEO_PIX_FMT_JPEG, .width = 320, .height = 240};
    if (!err) { err = set_format(dev, &fmt); }
    if (!err) {
        err = video_init_ctrl(&quality, dev, VIDEO_CID_JPEG_COMPRESSION_QUALITY,
            (struct video_ctrl_range){.min = 5, .max = 63, .step = 1, .def = 16});
    }
    printk("OV3660: detected ID 0x3660; initialization result=%d\n", err);
    return err ? -EIO : 0;
}
static DEVICE_API(video, api) = {
    .set_format = set_format, .get_format = get_format, .get_caps = get_caps,
    .set_stream = set_stream, .set_ctrl = set_ctrl,
};
DEVICE_DT_INST_DEFINE(0, init, NULL, NULL, NULL, POST_KERNEL,
                      CONFIG_VIDEO_INIT_PRIORITY, &api);
VIDEO_DEVICE_DEFINE(ov3660, DEVICE_DT_INST_GET(0), NULL);
