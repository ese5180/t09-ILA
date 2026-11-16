# LabLens GPIO event pass test

Written before implementation. Target: xiao_esp32s3/esp32s3/procpu/sense.

1. Build: standalone application and separate build directory; west exits 0.
2. USB serial: capture 101 events after an approved flash. IDs start at 1
   and increment by exactly 1, with no missing or duplicate IDs. Firmware
   timestamps for all 100 adjacent intervals must be 1000 ± 10 ms.
3. Physical D0 (GPIO1): capture at least 101 rising edges against GND.
   All 100 periods must be 1000 ± 10 ms; every complete HIGH pulse must be
   50 ± 5 ms, and LOW gap 950 ± 15 ms. No extra edges. Output is configured
   LOW before the first event and remains LOW between pulses. Boot/reset
   time before GPIO initialization is outside firmware control.
4. Save raw serial and external timing captures under captures/ and cite them.
   Firmware timestamps do not prove electrical timing.
5. Power measurement: pending; no PPK2 or other current instrument available.
   No quantitative power requirement or power-saving claim is made.

2026-11-16 status: build PASS (west exit 0; ELF and binary generated;
`captures/lablens-gpio-build.log`); USB runtime pending; physical timing pending
(no Saleae); power pending (no PPK2). Do not flash without user approval.
No hardware pass or closed-loop commit until the applicable measurements pass.
