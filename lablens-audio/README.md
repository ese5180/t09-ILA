# LabLens microphone capture bring-up

Standalone Zephyr application for `xiao_esp32s3/esp32s3/procpu/sense`.
Capture only: no sound detection, RMS computation, D0 output, OTA, or Memfault.
No fabricated samples or fallback source. Existing `lablens-gpio` is preserved.

## Driver approach

`drivers/i2s_lablens_pdm.c` is an application-local Apache-2.0 adaptation of
Zephyr `v4.4.0-15374-g8445f9958c75`'s `drivers/i2s/i2s_esp32.c`, retaining its
DMA, queues, slab ownership, trigger/error handling and device initialization.
The copied code intentionally retains upstream structure to keep the hardware
changes reviewable; unused TX paths are excluded by RX-only devicetree.
The stock driver is disabled using `CONFIG_I2S_ESP32=n`; CMake and compile-time
guards reject double ownership. I2S1 is disabled. No installed SDK files change.

The replacement configure path accepts only I2S0 RX, 16 kHz, 16-bit mono,
640-byte frames and controller clocking. It configures the installed Espressif
HAL for PDM-to-PCM conversion, left slot, 8S decimation and a target 1.024 MHz
PDM clock (PCM rate x 64). MCLK target is 4.096 MHz; the HAL calculates its
fractional divider. GPIO42 uses the RX WS signal in PDM mode; GPIO41 is data.
The I2S API format field is not a standard/PDM selector in this local backend.
The HAL source and clock-divider helper are linked explicitly because the stock
driver's Kconfig option normally controls them.

Left-slot selection and clocking are implementation assumptions requiring board
validation. A binary that links is not evidence of working microphone capture.

## Build

From `closed-loop-starter`:

```sh
source ~/zephyrproject/.venv/bin/activate
export ZEPHYR_BASE=~/zephyrproject/zephyr
export ZEPHYR_SDK_INSTALL_DIR=~/zephyr-sdk-1.0.1
west build --no-sysbuild -b xiao_esp32s3/esp32s3/procpu/sense \
  -d build/lablens-audio lablens-audio -- \
  -DUSER_CACHE_DIR="$PWD/build/cache"
```

No flashing is authorized. This is a simple-boot image at offset 0; a future
flash would replace the existing boot path rather than perform an OTA update.

## Output and hardware test

After starting capture, discard ten 20 ms frames (200 ms). Process real signed
PCM blocks and return each to the slab. Each 50-frame summary reports uptime,
frame/sample totals, elapsed capture time, min, max, mean, mean-square, nonzero
and clipping counts. Min/max/mean/mean-square/counts describe the last 16000
samples; frame/sample totals are cumulative after settling. Mean-square units
are PCM counts squared, not RMS or calibrated SPL. AC mean-square can be
estimated as mean-square minus mean squared, allowing for integer rounding.

Read timeout, malformed block, configuration/start/device errors are explicit
and stop capture; there is no synthetic fallback or silent retry. A stall or
invalid stream must be investigated, not reported as silence. Serial output
contains summaries rather than a raw audio recording. A later raw PCM export
will be useful for listening and spectrum verification before detector tuning.

See [pass criteria](../lablens-audio-pass-test.md) and [bench log](../BENCH.md).
After approval, save quiet/speech/clap USB logs and evaluate the numerical
criteria. No runtime samples, electrical clock measurements, or current results
exist yet. Saleae and PPK2 tests remain pending.

## AI-assisted iterations

1. Inspected installed Zephyr/HAL: hardware PDM support exists, stock driver
   configures only standard I2S. Wrote pass criteria before firmware.
2. Copied/adapted driver locally, added RX-only overlay and real-sample statistics.
3. Build 1: configuration succeeded; sandbox blocked ccache writes.
4. Build 2: exit 0, ELF and ESP32-S3 binary generated; two deprecated macro
   warnings in main. Updated to current controller-clock option names.
5. Final build result is recorded in BENCH.md and captures/lablens-audio-build-3.log.
