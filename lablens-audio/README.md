# LabLens microphone sound activity

Standalone Zephyr application for `xiao_esp32s3/esp32s3/procpu/sense`.
Real PCM capture with short-frame DC-removed RMS and D0 activity output.
No fabricated samples or fallback source, OTA, or Memfault.
Existing `lablens-gpio` is preserved. The PDM backend is unchanged from the
physically tested capture implementation.

## Activity iteration 1 (awaiting approved flash)

Requirements were written first in
[lablens-audio-activity-pass-test.md](../lablens-audio-activity-pass-test.md).
The previous physical capture trials support real acoustic response: quiet
pooled RMS 83.264 PCM counts, speech 214.925 (6.663x energy), clap maximum
one-second RMS 280.112. They do not prove short-frame detector performance.

Each 320-sample/20 ms frame uses 64-bit sums and DC-removed variance; an integer
square root yields RMS counts (not calibrated SPL). After 1 s settling, RMS
>=160 activates D0/GPIO1 and increments the event ID. While active, RMS >=110
refreshes the hold; 400 ms continuously below110 releases D0. No repeated ID
increments while active. Kconfig options `LABLENS_ACTIVATE_RMS`,
`LABLENS_RELEASE_RMS`, `LABLENS_HOLD_MS`, and `LABLENS_SETTLE_MS` configure this.
These baseline-derived initial thresholds require new hardware validation.

USB activity lines every 100 ms and on every state transition include RMS,
state, event ID, frame number, sample-derived audio time, last qualifying audio
time, and host-independent firmware uptime. Every-second acquisition summaries
remain available. No raw audio is printed. Capture errors stop acquisition and
attempt D0 LOW; GPIO failures are logged explicitly. The unchanged backend
returns generic errors for some DMA/queue/overrun failures, so the application
logs their shared failure category without claiming a more precise diagnosis.

`decision_ms` is uptime just before the state-machine decision; `audio_ms` is
derived from processed sample count and excludes settling. Neither is an
independent acoustic-onset reference. Saleae alone cannot prove sound latency.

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
  -d build/lablens-audio-activity-v1 lablens-audio -- \
  -DUSER_CACHE_DIR="$PWD/build/cache"
```

New detector flashing requires explicit approval. This is a simple-boot image at offset 0; a future
flash would replace the existing boot path rather than perform an OTA update.

Proposed command, only after approval and port identity confirmation:

```sh
west flash -d build/lablens-audio-activity-v1 --no-rebuild --runner esp32 \
  --esp-device /dev/cu.usbmodem1101 --reset-type watchdog-reset
```

No `--erase` is requested; sectors touched by the binary will be erased.
Current installed firmware cannot be identified from USB descriptors alone.

## Output and hardware test

The original capture build discarded ten frames. The detector now discards
fifty 20 ms frames (1000 ms). Process real signed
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
Prior quiet/speech/clap capture-only results are recorded in BENCH.md. After a
new approved flash, save detector serial and physical Saleae captures separately;
none exists yet for this iteration. Current measurements remain pending.

## AI-assisted iterations

1. Inspected installed Zephyr/HAL: hardware PDM support exists, stock driver
   configures only standard I2S. Wrote pass criteria before firmware.
2. Copied/adapted driver locally, added RX-only overlay and real-sample statistics.
3. Build 1: configuration succeeded; sandbox blocked ccache writes.
4. Build 2: exit 0, ELF and ESP32-S3 binary generated; two deprecated macro
   warnings in main. Updated to current controller-clock option names.
5. Final build result is recorded in BENCH.md and captures/lablens-audio-build-3.log.
6. Detector acceptance tests written; existing PDM driver reused unchanged.
   Host-only tests exercise DC rejection, RMS arithmetic, threshold equality,
   hysteresis, exact release boundary, and event IDs. These fixtures are not
   microphone data. Build/test results: BENCH.md.

## Checkoff sequence

1. Show the original user requirements and pre-code activity pass-test document.
2. Show the local PDM backend, RMS/state logic, configurable thresholds and D0 overlay.
3. Show host-test/build logs and binary hash, followed by approved flash/hash log.
4. Confirm wiring: D0 -> CH0, common GND, no power rails. Confirm actual Logic8
   through MCP; start 1 MS/s CH0 capture only after operator readiness.
5. Demonstrate 10 s quiet, five speech/silence trials, and five isolated claps.
   Save .sal/raw CSV plus serial, calculate edge counts and HIGH/LOW durations.
6. Compare each result against the written criteria. Preserve failures; make
   one targeted adjustment only if evidence warrants it and request reflash approval.
7. Report build, serial, and physical passes separately; do not claim onset
   latency without an independent sound reference. PPK2 work is a separate task.
8. Only after hardware acceptance, commit measured results and prepare the
   standalone changes on team `lablens-audio-checkoff`; do not merge to main.
