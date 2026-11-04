# Audio, vision, and cloud implementation plan

Status: initial design recorded 2026-11-03. Optional Zephyr code is now provided
in `sensing.conf`, `sensing.overlay`, and `src/sensing.c`; operational instructions
are in `../sensing-server/README.md`. Physical sensor validation is pending.
nRF Cloud setup is deferred. Memfault is recommended for the separate course
device-management requirement; no cloud account has been provisioned.

## Current firmware

`src/main.c` sends simulated BLE protocol-step markers every three seconds and
exposes a firmware-version characteristic. MCUmgr and MCUboot provide signed BLE
updates with manual confirmation. The default BLE build has no microphone capture, camera capture,
Wi-Fi transport, transcription, or learned action recognition in this application.

The Sense expansion board adds a digital microphone and camera; the plain XIAO
ESP32-S3 does not include them. Identify the actual camera before development:
the installed Zephyr Sense devicetree selects OV2640, whereas newer Seeed Sense
boards use OV3660. A successful BLE build does not validate either sensor driver.

## Recommended prototype architecture

Board microphone -> bounded PCM buffers -> Wi-Fi -> laptop/backend -> transcription.
Board camera -> JPEG frames -> Wi-Fi -> laptop detector/tracker -> temporal events.
Board timestamps -> session clock mapping -> shared experiment timeline.
Device diagnostics -> nRF Cloud; recordings and transcripts -> application backend.

Use a fixed bench camera position for initial experiments. A laptop performing
inference beside the bench is also edge computing, although it is off-device.
The user requires Zephyr. The implementation extends the existing BLE/FOTA app
with a native OV3660 driver and a PDM HAL adapter; no framework replacement is
included. Espressif documentation supplies hardware-reference details only.

## Audio

1. Validate microphone capture alone using a short recording and playback.
2. Target 16 kHz, mono, signed 16-bit PCM after PDM conversion. This is 32,000
   bytes/second, or 320,000 bytes for ten seconds, excluding headers.
3. Start with explicit start/stop recording. Add voice activity detection (VAD)
   after measuring clipping, noise, quiet speech, and lab vocabulary accuracy.
4. Use bounded buffers; stream chunks instead of retaining a full session in RAM.
   Include device ID, boot ID, session ID, sequence, capture start uptime, sample
   rate, sample count, and format. Report gaps and queue overflow explicitly.
5. Send audio over authenticated TLS to a backend. The backend can run a local
   speech model or call a selected transcription provider. Keep provider API
   credentials on that backend. No provider has been selected or configured.
6. Preserve original text, segment timestamps, and researcher corrections. VAD
   detects speech activity, not words. Espressif MultiNet recognizes a limited
   command vocabulary; it is not a substitute for free-form lab-note transcription.

On-device candidates: VAD, filtering, level monitoring, and a small command model
for words such as start/stop/mark. Treat full transcription as a backend workload
until a specific on-device model is measured against memory, latency, and accuracy.

## Vision: stream first, then evaluate on-device inference

Start with JPEG frames at 320x240 and a configurable target of 5-10 fps. These are
experiment settings, not measured capabilities. JPEG avoids sending full RGB
buffers over Wi-Fi. At an assumed 20 KB/frame and 10 fps, payload is about
200 KB/s (1.6 Mbit/s), before protocol overhead; measure real scene-dependent sizes.

Detect pipettes, hands, and tubes, track them over time, then classify short
sequences. A single frame cannot reliably establish a pipetting action. Start
with labeled examples of pipetting-like motion, tube handling, idle, and unknown.
Collect multiple operators, backgrounds, lighting conditions, and occlusions.
Split evaluation by recording session/operator, rather than adjacent frames.
Visible motion does not prove liquid transfer or transferred volume.

| Approach | Benefits | Costs / validation needs |
| --- | --- | --- |
| Board inference | Less network use; potentially offline; fewer images leave device | Small models; RAM and compute limits; temporal accuracy must be measured |
| Wi-Fi to laptop | Faster model iteration; richer tracking; easier labeled data collection | Network dependence; power; buffering and frame loss |
| Hybrid | Board motion gate/crop, laptop recognition | Gate can miss actions; validate recall before discarding frames |

Use bounded frame queues and discard stale frames for live inference, recording
the dropped-frame count. For training, explicitly record gaps or reduce capture
rate rather than silently treating missing frames as continuous video.
Later benchmark a quantized small detector at 160x160 or 224x224 plus temporal
features on the MCU. Measure peak RAM, inference latency, sustained capture rate,
temperature/power, and accuracy with audio, Wi-Fi, and BLE enabled together.
Do not infer simultaneous performance from isolated component demos.

Map monotonic board uptime to backend UTC per boot/session and periodically
estimate clock drift. Timestamp capture, not upload arrival. Record researcher
consent, capture indicators, retention limits, and deletion controls for recordings.

## nRF Cloud setup path

Current nRF Cloud includes Memfault-based observability. Its Zephyr integration
explicitly lists ESP32-series targets. This differs from Nordic cellular identity
onboarding: do not use nRF91 attestation/device-claim steps for an ESP32.

Account setup and actual connectivity are pending, not completed:

1. Sign in through the current nRF Cloud documentation's signup/login route;
   identify the organization and project intended for this board.
2. Obtain the project's integration settings privately. Do not commit credentials.
3. Check the workspace Zephyr revision against the integration compatibility list.
   Add a pinned Memfault firmware SDK module to the workspace manifest only after
   selecting the version compatible with this workspace; do not replace its manifest.
4. Integrate CONFIG_MEMFAULT and device identity/version information according to
   that SDK version's Zephyr guide. Give each physical board a stable unique ID.
5. Initially validate chunk export using the documented serial/manual upload path;
   this separates SDK validation from implementing Wi-Fi/TLS transport.
6. Upload the matching application ELF symbols privately, send a test heartbeat,
   and verify that the correct device, software version, and metrics appear.
7. Add periodic authenticated chunk upload over Wi-Fi or an explicitly implemented
   companion bridge. A phone connected in nRF Connect does not automatically
   forward custom BLE events to nRF Cloud.
8. Keep existing BLE MCUboot updates until a separate cloud OTA integration is
   built and tested, including signatures, image sizing, test/confirm, and rollback.

Use cloud metrics for uptime, reset reason, memory pressure, disconnects, dropped
audio/frames, upload failures, and firmware version. Do not assume it provides
raw-media storage, speech transcription, or pipetting recognition.

## Implementation and acceptance order

1. Identify Sense board/camera and confirm microphone recording and camera capture
   independently with the installed firmware framework.
2. Establish timestamped Wi-Fi media transfer to a local receiver.
3. Demonstrate an understandable transcript from a known spoken lab note.
4. Collect and label video; measure event precision/recall and temporal error on
   held-out sessions, including an unknown class.
5. Run audio and camera together; report actual memory, rates, gaps, power, and
   network recovery behavior. Recheck BLE connectivity and signed FOTA.
6. Integrate and verify nRF Cloud diagnostics, then consider on-board inference.

## Sources

- Hardware: https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/
- Microphone: https://wiki.seeedstudio.com/xiao_esp32s3_sense_mic/
- Camera driver and PSRAM/Wi-Fi caveats: https://github.com/espressif/esp32-camera
- Speech commands: https://docs.espressif.com/projects/esp-sr/en/latest/esp32/speech_command_recognition/README.html
- Cloud scope: https://docs.nrfcloud.com/docs/platform/introduction
- ESP32/Zephyr integration: https://docs.nrfcloud.com/docs/mcu/zephyr-guide
- Nordic cellular onboarding distinction: https://docs.nrfcloud.com/docs/category/onboarding
