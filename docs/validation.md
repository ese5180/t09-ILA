# Requirement Validation

All testing below was performed on physical hardware (XIAO ESP32-S3 Sense, `feature/computer-vision` firmware build, version 2.3.1+0), not simulation. Full SRS/HRS requirement text is in the [repository README](https://github.com/ese5180/t09-ILA/blob/main/README.md).

## Hardware Requirements (HRS)

One continuous recording covers HRS-01, HRS-02, HRS-03, and HRS-05 together: a board reset (boot log), the firmware's `wiring_test` self-check, a real recording session (camera + mic), a pause-button press mid-session, and `sd_ls`/`sd_cat` confirming the saved files.

<video controls width="100%" src="assets/hrs-validation.mp4"></video>

### HRS-01 — ESP32-S3 Sense with 8 MB PSRAM, BLE communication
**Test method:** Read chip identification directly from the board during firmware flashing (`esptool`), captured the firmware's boot log over serial, and independently confirmed BLE advertising using a phone-based BLE scanner (nRF Connect).
**Result — met.** `esptool` identified the chip as ESP32-S3 with 8 MB embedded PSRAM. The boot log shows the BLE controller initializing and advertising. nRF Connect independently found the device advertising as "Lori."

### HRS-02 — Camera captures experiment observations
**Test method:** Triggered a real recording session via the physical button and observed camera initialization and frame capture over serial, with the resulting video file saved to SD.
**Result — met, with a noted limitation.** The camera (OV3660) initialized and recorded video successfully (2,225 frames / ~10.6 MB in one test). During a longer sustained recording, capture stalled partway through with `video_esp32_lcd_cam: Frame dropped. No buffer available`, after which no further frames arrived until the session was manually stopped. Short recordings are reliable; sustained recording has a known buffer-exhaustion failure mode, consistent with a caveat already noted in the firmware's own documentation.

### HRS-03 — PDM microphone for verbal notes
**Test method:** Triggered a recording session via the physical button and confirmed via serial log.
**Result — met.** Log confirms `Microphone: recording started (16000 Hz PCM, 1024000 Hz PDM clock)` on every tested session.

### HRS-05 — Tactile button and status LED
**Test method:** Ran the firmware's dedicated `wiring_test` self-check, which lights the recording and busy LEDs individually and verifies a press/release of each button, independent of camera/mic/SD subsystems. Repeated with real button presses during an actual recording session.
**Result — met.** `wiring_test` reported `D0 press/release PASS; D4 press/release PASS` with both LEDs confirmed visually lighting in sequence. Real button presses during a live session correctly triggered recording start/stop and upload pause/resume, with LED state changing to match.

*(Bonus, not one of our 3 required items: HRS-04 microSD storage was also confirmed — session files were visibly written to and read back from the card during testing.)*

## Software Requirements (SRS)

### SRS-02 — Event records (unique ID, session ID, timestamp, type, source, confidence, protocol-step, media reference)
**Test method:** Captured a real session's saved output file from the SD card (`sd_cat`), photographed directly off the serial terminal, and read the complete firmware source responsible for writing it (`transcript_store.c`) to check for the full field set.
**Result — partially met.** The saved record includes a device-relative timestamp and a reference to its source media file. It does not include a unique event ID, an explicit session ID field, an event type label, a confidence score, or a protocol-step marker — confirmed both by the saved file's contents and by inspecting the source, which does not implement these fields anywhere in the current build.
**Proof:** terminal photo of `sd_cat /SD:/SESSIONS/S0000020.TXT`.
![Serial terminal showing sd_cat output of a saved session file](assets/srs02-session-file.jpg)

### SRS-03 — BLE session commands, status, time sync, and reconnect-safe event delivery
**Test method:** Connected to the device with a BLE client (nRF Connect) and enumerated every exposed service and characteristic, cross-checked against the complete BLE implementation in firmware source (`main.c`).
**Result — partially met.** The device exposes standard BLE housekeeping services, a firmware-update channel (MCUmgr), and one custom characteristic confirmed present with a Read property, which the source confirms returns the firmware version string. No characteristic or mechanism for session commands, status reporting, time synchronization, or event delivery exists in the current firmware; this was confirmed directly in source, not inferred from the absence of a feature in testing alone.
**Proof:** nRF Connect service enumeration screenshots showing the complete exposed service/characteristic list.
![nRF Connect showing the LabLens BLE service and its read characteristic](assets/srs03-ble-services-1.jpg)
![nRF Connect showing the MCUmgr/SMP firmware-update service](assets/srs03-ble-services-2.jpg)

### SRS-04

### SRS-01
