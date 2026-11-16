# Standalone LabLens GPIO demonstration

Target: `xiao_esp32s3/esp32s3/procpu/sense`. Physical D0 maps to GPIO1,
not GPIO0. Uses the board's native USB Serial/JTAG console. No OTA,
MCUboot, Memfault, signing keys, or team firmware dependencies.

After GPIO initialization D0 is LOW. The first event occurs one second
later. Each event raises D0 for 50 ms, lowers it, then prints its ID
(starting at 1) and rising-event uptime in milliseconds. Absolute kernel
deadlines avoid accumulating the pulse and logging duration into the period.
Scheduler latency still needs measurement. USB logs are not physical timing proof.

Pass criteria: [lablens-gpio-pass-test.md](../lablens-gpio-pass-test.md).
Build and runtime results: [BENCH.md](../BENCH.md).
Flashing requires explicit approval. A standalone flash replaces the existing
boot path; it does not preserve the OTA firmware as the active application.
