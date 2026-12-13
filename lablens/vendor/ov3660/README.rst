OV3660 sensor register driver
============================
Source: https://github.com/espressif/esp32-camera
Revision: f5257073e2a41c945eb618570a76063b8e4eed18

ov3660.c and ov3660*.h come from sensors/ and sensors/private_include/.
sensor.c and sensor.h come from driver/ and driver/include/.
Original copyright notices are retained. See LICENSE-APACHE and LICENSE-MIT.

Local change: ov3660.c includes zephyr_port.h instead of the ESP-IDF transport,
FreeRTOS and logging headers. The port provides Zephyr I2C and delay calls;
LCD_CAM owns the external sensor clock. Register tables are unchanged.
The application adapter is ../../drivers/video_ov3660.c.
