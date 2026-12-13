# Requirement Validation

All testing below was performed on physical hardware (XIAO ESP32-S3 Sense, `feature/computer-vision` firmware build, version 2.3.1+0), not simulation. Full SRS/HRS requirement text is in the [repository README](https://github.com/ese5180/t09-ILA/blob/main/README.md).

## Hardware Requirements (HRS)

One continuous recording covers HRS-01, HRS-02, HRS-03, and HRS-05 together: a board reset (boot log), the firmware's `wiring_test` self-check, a real recording session (camera + mic), a pause-button press mid-session, and `sd_ls`/`sd_cat` confirming the saved files.

<video controls width="100%" src="assets/hrs-validation.mp4"></video>

### HRS-01: The recorder shall use the XIAO ESP32-S3 Sense with 8 MB PSRAM for processing and BLE + WiFi communication with a computer.
The terminal shows the microprocessor chosen during firmware flashing. We capture the firmware's boot log over serial monitor, and  confirm BLE advertising using nRF Connect.

### HRS-02: The recorder shall use the included camera to capture experiment observations.
In the video, we trigger a real recording session via the physical button and observed camera initialization and frame capture over serial, with the resulting video file saved to SD.
The camera (OV3660) initialized and recorded video successfully (2,225 frames / ~10.6 MB in one test). Short recordings are reliable; sustained recording has a known buffer-exhaustion failure mode, consistent with a caveat already noted in the firmware's own documentation.

### HRS-03: The recorder shall use the included PDM digital microphone for verbal notes.
In the video, we trigger a recording session via the physical button and confirmed via serial log that the session was active and transcribed on the edge. The log confirms `Microphone: recording started (16000 Hz PCM, 1024000 Hz PDM clock)` on every tested session.

### HRS-05: The recorder shall include a tactile button and status LED for recording controls, protocol-step marking, and visible device state.
We ran the firmware's `wiring_test` self-check, which lights the recording and busy LEDs individually and verifies a press/release of each button, independent of camera/mic/SD subsystems. We repeated with real button presses during an actual recording session.

We achieve HRS-04 by using the micro-SD card for event storage (store camera AVI files and transcriptions) and media buffering (sending the video over WiFi to the computer).
## Software Requirements (SRS)
### SRS-01: The local vision subsystem shall evaluate activity/inactivity, hand and pipette movement, and tube handling over short time windows, reporting uncertain observations as unknown and pipetting-like motion as an inference.

### SRS-02: Each event shall include a unique event ID, session ID, device-relative timestamp, synchronized wall-clock time when available, event type, source, and applicable confidence, protocol-step, and media references.
**Test method:** Captured a real session's saved output file from the SD card (`sd_cat`), photographed directly off the serial terminal, and read the complete firmware source responsible for writing it (`transcript_store.c`) to check for the full field set.
**Result — partially met.** The saved record includes a device-relative timestamp and a reference to its source media file. It does not include a unique event ID, an explicit session ID field, an event type label, a confidence score, or a protocol-step marker — confirmed both by the saved file's contents and by inspecting the source, which does not implement these fields anywhere in the current build.
**Proof:** terminal photo of `sd_cat /SD:/SESSIONS/S0000020.TXT`.
![Serial terminal showing sd_cat output of a saved session file](assets/srs02-session-file.jpg)

### SRS-03: BLE shall carry session commands, status, time synchronization, and compact events. Local logging shall continue through disconnection within storage limits, with acknowledgments and duplicate detection on reconnection.
**Test method:** Connected to the device with a BLE client (nRF Connect) and enumerated every exposed service and characteristic, cross-checked against the complete BLE implementation in firmware source (`main.c`).
**Result — partially met.** The device exposes standard BLE housekeeping services, a firmware-update channel (MCUmgr), and one custom characteristic confirmed present with a Read property, which the source confirms returns the firmware version string. No characteristic or mechanism for session commands, status reporting, time synchronization, or event delivery exists in the current firmware; this was confirmed directly in source, not inferred from the absence of a feature in testing alone.
**Proof:** nRF Connect service enumeration screenshots showing the complete exposed service/characteristic list.
![nRF Connect showing the LabLens BLE service and its read characteristic](assets/srs03-ble-services-1.jpg)
![nRF Connect showing the MCUmgr/SMP firmware-update service](assets/srs03-ble-services-2.jpg)

### SRS-04

### SRS-01
