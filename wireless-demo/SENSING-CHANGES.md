# Implemented sensing changes

The implementation stays on **Zephyr** and targets the user's **OV3660** Sense
camera. nRF Cloud was deferred. Device-management platform selection is explained
in `DEVICE-MANAGEMENT.md`; no Memfault/AWS account has been provisioned.

## Firmware

| File | Change and purpose |
| --- | --- |
| `src/main.c` | Starts optional Wi-Fi after settings load and optional sensing after BLE advertising. Original simulated BLE events, version read, and manual MCUboot confirmation remain. |
| `CMakeLists.txt`, `Kconfig` | Select optional source files and expose receiver/transport/capture settings. |
| `wifi.conf`, `src/wifi_support.c` | Add Wi-Fi, DHCP, USB shell provisioning, saved credentials, reconnect attempts, and Wi-Fi/BLE coexistence. |
| `sensing.conf` | Enable camera, I2S, PSRAM, HTTP/TLS, DNS/SNTP, bounded transport contexts, and required crypto support. |
| `sensing.overlay` | Replace the Sense DTS's OV2640 with OV3660 at I2C address 0x3c. Route microphone clock/data on GPIO42/41 and reserve separate I2S/camera DMA channels. Disable the SD device while using the status LED. |
| `dts/bindings/video/ovti,ov3660.yaml`, `src/ov3660.c` | Add a fixed 320x240 RGB565 Zephyr video sensor driver, sensor-ID check, initialization, and stream start/stop. |
| `src/vendor/` | Retain Espressif's Apache-licensed OV3660 defaults/register definitions and license attribution. |
| `src/pdm_esp32s3.c`, `.h` | Adapt Zephyr I2S DMA/slabs to ESP32-S3 PDM RX using the installed Espressif HAL. Output is 16 kHz mono PCM16LE. |
| `src/sensing.c` | Poll authenticated recording controls, enforce a four-second control lease, capture audio/video, use bounded queues, upload media, validate TLS CA/hostname/time, and expose local pause/resume shell commands. |
| `tools/configure_sensing.py` | Generate ignored local receiver/token/CA settings without placing the token in command history. |
| `tools/build_sensing.ps1` | Build the native Zephyr sensing app or a dummy-settings build check. Does not flash. |
| `sensing.test.conf` | Dummy settings used only to compile the full transport/capture graph. Never deploy this image. |
| `.gitignore` | Exclude local settings, CA headers, and build logs in addition to existing artifacts/keys. |

The TLS wrapper's heap is placed in PSRAM to leave internal SRAM for DMA,
Bluetooth, networking, and thread stacks. Microphone DMA buffers stay in internal
SRAM; camera buffers and upload copies use PSRAM.

Raw RGB565 frames are deliberate: the installed Zephyr ESP32 DVP driver uses
fixed-length DMA buffers. The receiver converts them to JPEG. Default target
upload rate is two QVGA frames per second, configurable from one to five. These
are targets; simultaneous hardware performance has not been measured.

## Local receiver

`../sensing-server/server.py` provides bearer-authenticated start/stop controls,
media validation, per-boot/session sequence handling, media storage, WAV assembly,
and bounded processing workers. Its dashboard shows the latest image, recording
state, processing events, and transcripts. No recording starts automatically.

`processing.py` runs faster-whisper locally for speech and calculates two-second
temporal motion features. `transcribe_file.py` supports an existing recording.
`make_cert.py` generates local TLS certificates without modifying OS trust.

`label_windows.py` exports manually reviewed motion windows. `train_motion.py`
trains a baseline classifier and holds out complete recording groups. It exports
plain JSON weights rather than executable serialized Python objects. Default
vision output is motion/idle; a pipetting-like label requires reviewed training
data and measured evaluation. No pretrained pipetting recognition is claimed.

The receiver stores original `.pcm`/`.rgb565be` uploads, derived WAV/JPEG files,
and a JSONL timeline with boot/session IDs and capture/arrival timestamps. Queued
uploads from a stopped or replaced session are rejected. Queue overflow and
processing errors are recorded instead of silently claiming success.

## Validation and limits

The Wi-Fi/BLE sysbuild completed and produced a signed application of 931,195
bytes in the existing 1,344 KiB application slot. The full Zephyr sensing sysbuild
also completed and signed successfully: its signed application is **1,079,995
bytes**, with **324,808 bytes** linked into the 380,672-byte internal DRAM region.
The TLS heap is linked into external PSRAM; the linked external allocation is
5,277,344 bytes, within the Sense module's 8 MiB PSRAM capacity. These are build
figures, not runtime peak-memory measurements.

The sensing check uses dummy receiver settings and version `0.0.0+0`; its MCUboot
signature verified successfully with the local key. The deployment configuration
helper explicitly sets version `3.0.0+0` by default, so supplying extra Wi-Fi/sensing
fragments does not accidentally fall back to Zephyr's default version. Rebuild
with real local configuration before deployment.

All **20 receiver tests passed**. They cover controls,
authentication, WAV assembly, duplicate/gap/reboot handling, transcript offsets,
raw-frame conversion, motion-model behavior, and TLS hostname verification.

A synthetic spoken recording was transcribed locally as:
`Lab Lens test. Add 10 microliters to tube 1.` This verifies the actual speech
model/decoder integration, not microphone quality or lab-note accuracy. The smoke
test found that newer PyAV removed an API used by faster-whisper, so requirements
cap PyAV below version 16.

The physical board has not been flashed by this implementation. Microphone signal
quality/rate, OV3660 image timing/colors, simultaneous Wi-Fi/BLE performance,
power use, recognition accuracy, and signed FOTA with sensing enabled still need
hardware validation. See `../sensing-server/README.md` for the exact procedure.
