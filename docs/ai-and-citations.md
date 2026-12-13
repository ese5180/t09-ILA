# AI Usage & Citations

## How did you use AI on this project?

We used Claude (via Claude Code) to understand, test, and validate our SEC, SRS, and HRS requirements — including reading our firmware source code directly to check features like event logging and BLE session handling against the written requirements, and to help debug issues found during testing (build/flash setup, a camera buffer failure, a networking permission issue).

All firmware and code decisions were reviewed and run by our team; AI was used for requirement comprehension, code verification, and test debugging, not as a replacement for building or validating the system ourselves.

## External libraries and assets

| Component | Source | License / notes |
|---|---|---|
| Zephyr RTOS | [zephyrproject-rtos/zephyr](https://github.com/zephyrproject-rtos/zephyr) | Apache-2.0. Full pinned module list (69 dependencies) in [`lablens/west-lock.yml`](https://github.com/ese5180/t09-ILA/blob/main/lablens/west-lock.yml). |
| MCUboot | [zephyrproject-rtos/mcuboot](https://github.com/zephyrproject-rtos/mcuboot) | Apache-2.0. Used for signed, rollback-safe firmware updates. |
| Memfault Firmware SDK | [memfault/memfault-firmware-sdk](https://github.com/memfault/memfault-firmware-sdk) | Used for crash reporting, reboot-reason tracking, and device heartbeats. |
| OV3660 camera driver | [espressif/esp32-camera](https://github.com/espressif/esp32-camera) (rev. `f525707`) | Apache-2.0 / MIT dual-licensed. Ported to Zephyr's I2C/LCD_CAM interfaces; register tables unchanged. |
| Oido speech-to-text engine | [lokutor-ai/oido](https://github.com/lokutor-ai/oido) (rev. `c8d6032`) | GPLv3. Used unmodified; Zephyr adapter is project-authored. |
| Oido v2B model weights | [Hugging Face: lokutor-ai/oido-v2-realtime-int4](https://huggingface.co/lokutor-ai/oido-v2-realtime-int4) | Model card states CC-BY-SA-4.0; **note:** the upstream GitHub repo lists newer non-commercial terms for the weights — kept for reference, not for redistribution beyond this project. |

Per-dependency details and exact pinned revisions are kept in the repository (`lablens/west-lock.yml`, `lablens/vendor/*/README.rst`) alongside the original license files.
