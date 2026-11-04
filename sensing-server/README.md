# LabLens local sensing receiver

This receiver pairs with the **Zephyr** sensing build in `../wireless-demo`.
It stores microphone audio and OV3660 camera frames, transcribes speech locally
with faster-whisper, and calculates temporal motion features. nRF Cloud is deferred.
Memfault is the recommended separate device-reliability integration; no cloud
account or device has been provisioned by this implementation.

## What runs where

| Board (Zephyr on XIAO ESP32-S3 Sense) | Laptop receiver |
| --- | --- |
| PDM microphone -> mono PCM16LE at 16 kHz | Save original PCM and assemble WAVs |
| OV3660 -> 320x240 RGB565, target 2 uploaded fps | Convert frames to JPEG; show latest frame |
| Wi-Fi TCP/TLS and bearer authentication | Local faster-whisper transcription |
| Session IDs, per-boot sequence/timestamps, bounded queues | Motion/idle features and optional trained classifier |
| Existing BLE events and signed MCUboot FOTA | Dashboard recording controls and JSONL event timeline |

The board does not run a transcription model or a trained pipetting detector.
The receiver's default motion label means visual change. Training on reviewed
recordings is required before an action label such as `pipetting_like` is useful.
Visible motion cannot establish liquid transfer or transferred volume.

## Install and start

From the repository root in PowerShell (Python 3.12 recommended):

```powershell
python -m venv sensing-server/.venv
./sensing-server/.venv/Scripts/python.exe -m pip install -r sensing-server/requirements.txt
```

Generate a private token, store it in your password manager, and use the same
token for the receiver and firmware configuration. This command sets it only for
the current terminal:

```powershell
$env:LABLENS_TOKEN = python -c "import secrets; print(secrets.token_hex(32))"
```

Use your laptop's LAN IPv4 address in the certificate and firmware URL. The
following `192.168.1.100` is a placeholder, not a discovered address:

```powershell
./sensing-server/.venv/Scripts/python.exe sensing-server/make_cert.py --host 192.168.1.100 --host localhost --host 127.0.0.1
./sensing-server/.venv/Scripts/python.exe sensing-server/server.py --host 0.0.0.0 --cert sensing-server/certs/server-cert.pem --key sensing-server/certs/server-key.pem
```

The speech model downloads on first start; later runs can operate locally with
the cached model. To choose a local model directory, use `--speech-model PATH`.
`tiny.en` is a lightweight English baseline. Evaluate lab vocabulary; a larger
model can be selected after measuring latency and memory. No audio is submitted
to an external transcription API by this receiver.

Open `https://localhost:8443/`. The generated CA is local and is not automatically
trusted by your browser; use a browser-trusted deployment certificate or explicitly
trust the generated local CA for development. `make_cert.py` does not modify OS
trust settings. Enter the receiver token and select Connect. Allow the Python
receiver on the private LAN if Windows Firewall requests it. The board and laptop
must share a reachable network; guest/campus Wi-Fi may isolate clients.

For an isolated LAN development test, both server and firmware must explicitly
select unencrypted HTTP:

```powershell
./sensing-server/.venv/Scripts/python.exe sensing-server/server.py --host 0.0.0.0 --allow-insecure-http
```

Use `http://localhost:8443/` for that mode and pass `--allow-insecure-http` to the
firmware configuration helper. Media and bearer tokens travel in cleartext in
this mode. TLS is the default; it verifies the configured CA, hostname and time.

## Configure, build, and flash Zephyr

The firmware helper uses `LABLENS_TOKEN` from its terminal or prompts privately
for the same receiver token when the variable is absent. Wi-Fi
credentials are provisioned separately through the board's USB shell:

```powershell
python wireless-demo/tools/configure_sensing.py --url https://192.168.1.100:8443 --ca sensing-server/certs/ca.pem
./wireless-demo/tools/build_sensing.ps1
```

`sensing.local.conf` and `src/receiver_ca.local.h` are Git-ignored. Never commit
them or share compiled firmware containing real credentials. The configuration
helper defaults to sensing firmware version `3.0.0+0` (override with `--version`).
The build retains
the project's MCUboot partition layout and signing key. Use its explicit build
directory; do not upload an Arduino/ESP-IDF image:

```powershell
. ./wireless-demo/tools/env.ps1 -Port COM21
west flash -d wireless-demo/build-sensing
```

Replace COM21 with the actual board port. Flashing is a separate manual step;
the implementation work did not flash the device. Close serial monitors first.
Only flash a successfully built, configured image. The optional `-Check` build
uses dummy credentials/CA to exercise the full build and must not be deployed.

Open the USB serial terminal and run these **Zephyr shell commands**, replacing
the network details. Use a 2.4 GHz WPA2-Personal network for the first test:

```text
wifi cred add -s "YOUR_SSID" -p "YOUR_PASSWORD" -k 1 -b 2
wifi cred auto_connect
wifi status
net iface
```

Credentials persist through settings and are retried at startup. The upstream
`wifi cred list` command prints stored passwords, so do not share that output.
HTTPS also needs SNTP access to `time.google.com` before capture control connects.
The board logs a stable `xiao-...` device ID and a fresh boot ID. It appears in
the dashboard once it polls the receiver. Select microphone/camera and Start.

The Sense user LED indicates requested capture while the control lease is valid.
If receiver connectivity is lost, that lease expires after four seconds and
capture stops. A sensor operation already in progress can take up to its bounded
read timeout to finish. `capture pause` in the USB shell stops capture locally;
`capture resume` allows dashboard control again. These do not confirm an MCUboot
test image. Existing BLE/FOTA behavior still requires separate hardware checks.

## Storage, timing, and limits

Recordings live under ignored `recordings/DEVICE/SESSION/`:

- `.pcm`: original one-second PCM16LE microphone uploads.
- `.wav`: contiguous groups of approximately five seconds for transcription,
  with a partial group flushed on Stop or detected audio gap.
- `.rgb565be`: original 320x240 OV3660 frames, high byte first.
- `.jpg`: receiver-generated previews of those frames.
- `events.jsonl`: uploads, gaps, transcripts, vision features, processing errors.

Every packet has a device ID, boot ID, session ID, sequence number and board
uptime timestamp. Speech segments retain offsets in this board clock. Camera
timestamps are DMA completion times, not exact exposure start times. Receiver UTC
arrival times are recorded separately; they do not establish exact synchronized
audio/video wall time. Boot IDs prevent comparing uptime across resets.

The current Zephyr DVP path uses fixed-length RGB565 buffers rather than
variable-length JPEG DMA. At 320x240 and 2 fps this is 307,200 bytes/s before
network overhead, plus 32,000 bytes/s audio. Target fps is configurable from 1 to
5, but actual simultaneous rates/power are unmeasured. Queue pressure drops stale
frames and records sequence gaps; the board logs capture/upload drop counters.

Use a fixed bench mounting and adequate lighting. Check image orientation, byte
order/colors with a colored target, microphone level/playback, and timestamp
continuity on your actual board before collecting training data. The OV3660
register configuration and PDM HAL adapter are newly added hardware code and
must be verified on the physical board. A successful compile does not validate
signal timing or recognition quality. The adapter is tied to the installed
Zephyr/Espressif HAL revision; revalidate when updating dependencies.

Dashboard previews refresh every 1.5 seconds, separately from capture. The receiver
keeps bounded processing queues, reports overflow events, and preserves media for
later processing. Choose a recording retention/deletion policy before long runs.
Five-second non-overlapping speech groups can split words at boundaries; review
transcripts and consider longer groups/model tuning after initial measurements.

## Train a motion classifier

Install the optional training dependencies:

```powershell
./sensing-server/.venv/Scripts/python.exe -m pip install -r sensing-server/requirements-train.txt
```

Review saved frames and create an annotations JSON list, for example:

```json
[{"boot_id":"BOOT_FROM_EVENTS","start_us":10000000,"end_us":20000000,"label":"pipetting_like"}]
```

Export only temporal windows fully inside reviewed spans. Include idle, tube
handling, and unknown examples as well as pipetting-like motions:

```powershell
./sensing-server/.venv/Scripts/python.exe sensing-server/label_windows.py PATH/events.jsonl annotations.json labels-session1.jsonl --group operator1-session1
```

Collect at least three independent recording groups, each covering the classes.
Combine the exported JSONL files into a training file, then:

```powershell
./sensing-server/.venv/Scripts/python.exe sensing-server/train_motion.py labels.jsonl sensing-server/models/motion.json
```

The tool holds out complete groups, reports classification quality, and exports a
JSON model with scaler/weights. It does not invent training examples. Pass
`--motion-model sensing-server/models/motion.json` when starting the receiver.
Low-confidence model output becomes `unknown`. The handcrafted global-motion
features are a baseline; they do not detect pipette objects or reliably generalize
to new camera positions. Use measured held-out results to decide whether to move
to an object detector/tracker or an on-device model.

## Verification

```powershell
./sensing-server/.venv/Scripts/python.exe -m unittest discover -s sensing-server -p 'test_*.py' -v
./wireless-demo/tools/build_sensing.ps1 -Check
```

Tests cover authenticated controls/uploads, WAV assembly, retry/gap/reboot handling,
transcript timestamp mapping, raw camera conversion, temporal motion/classifier
behavior, and TLS hostname verification. Live ASR accuracy, physical sensor capture,
Wi-Fi/BLE coexistence, power, and signed FOTA remain physical acceptance checks.
The full Zephyr sensing sysbuild has completed and generated a 1,079,995-byte
signed image in the existing application slot; it was built with dummy receiver
settings and version `0.0.0+0` to validate compilation and must be rebuilt with
your local settings/version before deployment. Its MCUboot signature was verified
locally with the project's signing key.

The implementation has also been smoke-tested with a synthetic spoken WAV through
the real `tiny.en` model and with a synthetic training dataset through classifier
export. Those checks verify software integration; their results are not physical
microphone or pipetting-recognition accuracy measurements.
