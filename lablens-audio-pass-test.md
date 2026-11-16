# LabLens real PDM capture pass criteria

Written before implementation. Scope: capture/statistics only; no detection or D0 output.

1. Build: west exits 0 for xiao_esp32s3/esp32s3/procpu/sense in a separate
   build/lablens-audio directory. Exactly one driver owns I2S0; stock ESP32
   I2S driver is disabled. No edits to the installed SDK or team firmware.
2. After an approved flash, initialize I2S0 PDM RX, GPIO42 clock and GPIO41
   data, hardware PDM-to-PCM, 16000 samples/s, signed 16-bit mono.
   All errors must be logged; do not print successful sample statistics on errors.
3. After discarding the first 200 ms, capture 60 s with zero capture errors,
   zero malformed blocks, sequential frame IDs, and 320 samples per 20 ms block.
   Total samples / firmware elapsed capture time must be 16000 ± 1% samples/s
   over at least 60 s. Log delivery times do not prove electrical sample timing.
4. Every 1 s summary must include timestamp, frame/sample totals, min, max,
   mean, mean-square, nonzero and clipping counts. No synthetic input.
5. Save 10 s quiet, 10 s speech at 30 cm, and 10 s containing 5 claps at
   1 m. Fix placement/gain/configuration. Quiet must not be a constant/all-zero
   stream. Speech and clap-window AC mean-square must each exceed quiet by
   at least 4x. This is a functional target, not calibrated SPL; report failure
   honestly and investigate wiring, channel selection, gain, or capture mode.
6. Electrical clock test (Saleae pending): GPIO42 clock target 1.024 MHz ± 1%;
   verify continuous activity on GPIO41. D0 behavior is outside this increment.
7. Current/power test pending (no PPK2). No power-saving claims.

Build PASS (2026-11-16, exit 0; captures/lablens-audio-build-3.log).
Compile database: stock ESP32 driver 0 entries, local backend 1 entry.
All runtime/audio, electrical timing, and power tests pending.
No flash authorized. Save logs/captures under captures/ and cite them in BENCH.md.
