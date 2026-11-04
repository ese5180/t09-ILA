# OV3660 register data provenance

These files come from Espressif's `esp32-camera` **v2.1.3**:

- `ov3660_regs.h`: register definitions retained from
  `sensors/private_include/ov3660_regs.h`.
- `ov3660_defaults.h`: only `sensor_default_regs` from
  `sensors/private_include/ov3660_settings.h`, with its external RAM placement
  attribute removed and a standalone include guard/header added for Zephyr.
- `LICENSE.esp32-camera`: the upstream Apache 2.0 license.

Upstream: https://github.com/espressif/esp32-camera/tree/v2.1.3

The Zephyr adapter in `../ov3660.c` supports fixed QVGA RGB565 rather than the
full upstream sensor control interface. It uses the upstream 4:3 binning/scaling
and clock configuration for 16 MHz XCLK. Validate capture timing on the physical
Sense module before relying on measured frames or colors.
