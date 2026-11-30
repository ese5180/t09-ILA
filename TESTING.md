# LabLens demo/testing command guide

Maps the hands-on-hardware demos in *IoT Venture Manual (F26)* to the actual
commands this project uses, pulled from `lablens/README.rst`'s version
history and the Nov 28-29, 2026 handoff doc. Paperwork-only assignments
(Concept Development, Pitch #1/#2, BOM, Stakeholder Meeting, Final Report)
aren't included here — this is just the parts where you run something and
check the output.

**Read "Known gaps" at the end before your first real run-through** — some
of what's documented below hasn't actually been confirmed working on real
hardware yet per the handoff doc, and this guide flags those spots inline
too.

**A note on branches, since this matters for actually running these
commands:** this repo's history has forked in a way that no single checkout
has everything. `main`/`feature/computer-vision` have `lablens/` but no
`wireless-demo/`. `ota-mgmt` (an older branch that split off before
`lablens/` existed) has `wireless-demo/` but no `lablens/` at all. Each
section below says which branch to be on.

**`feature/computer-vision` is the source of truth for the CV/camera work
(per Amy) — use that name specifically, not `feature/camera`.** As of this
writing both names point to the same commit (`cad4811`, "handoff pdf"), so
nothing below is wrong either way, but `feature/camera` may drift or get
deleted; always check out `feature/computer-vision` going forward.

---

## Hardware you need

Every command in this guide assumes the physical setup below exists.
Nothing here substitutes for it — there's no "run it on a laptop instead"
path for the demos in §1, §2, and §4.

* **2x Seeed Studio XIAO ESP32-S3 Sense boards** — the *Sense* variant
  specifically (it's the one with the camera, mic, and microSD slot on the
  expansion board). The MVP demo (§4) requires **at least two** devices
  running at once.
* **2x microSD cards, FAT32-formatted**, one per board (32GB per the
  project's BOM, though any FAT32 card the firmware accepts works). Each
  needs the Oido model loaded once (§0.2) before it's usable.
* **Button + LED wired per §0.3** on each board (already assumed built,
  per the hardware checkoff — confirm the LED resistor value discrepancy
  noted there before a real demo).
* **A USB-C cable per board**, for flashing, serial console, and power.
* **An iPhone with Personal Hotspot enabled** (Settings → Personal Hotspot
  → Allow Others to Join, Maximize Compatibility on, and a name with no
  apostrophe) — both boards and the receiving computer all join this same
  hotspot.
* **A computer** on that hotspot, with: the Zephyr build toolchain set up
  (§0.1), Python for `transcript_receiver.py`/`upload_model.py`, and the
  Memfault CLI configured with your project's account credentials (§0.5).
* **A phone with nRF Connect for Mobile installed** (scanner + Device
  Manager), for the FOTA upload in §1.2 — that's the specific app named in
  the `wireless-demo` README; confirm it's still what your team actually
  uses before assuming it.
* **A third XIAO ESP32-S3 Sense board flashed with `wireless-demo/`** (or
  one of the two product boards, temporarily reflashed) — §1 and §2's
  *recorded* evidence is on this separate, simpler diagnostic firmware, not
  the full `lablens/` build.
* **A Saleae Logic Analyzer and a Nordic PPK2** — §3's own planning docs
  call for both (GPIO/clock timing on the Saleae, before/after current
  draw on the PPK2). Status of whether this was actually run is still
  open with your team — bring the hardware regardless so you're not
  blocked if the answer is "not yet."

---

## 0. One-time setup

*(Requires `lablens/` — check out `main` or `feature/computer-vision`.)*

### 0.1 Build and flash

Several build directories exist in the repo's history, one per feature
milestone. For any demo past Nov 2026, build the full-featured version
(audio + camera + Wi-Fi), currently on `feature/computer-vision`:

```powershell
$env:ZEPHYR_BASE = "$HOME/zephyrproject/zephyr"
$env:ZEPHYR_SDK_INSTALL_DIR = "$HOME/zephyr-sdk-1.0.1"
$env:PATH = "$HOME/zephyrproject/.venv/Scripts;$env:PATH"
west build --sysbuild -b xiao_esp32s3/esp32s3/procpu/sense -d build/lablens-camera lablens
west flash -d build/lablens-camera --domain lablens --no-rebuild --esp-device COM21 --reset-type watchdog-reset
```

On macOS (this machine), the equivalent is to activate the workspace venv,
export `ZEPHYR_BASE=$HOME/zephyrproject/zephyr`, and use the same `west`
commands with `--esp-device /dev/cu.usbmodemXXXX` instead of a COM port.

**Confirmed on hardware, and this matters:** the `--domain lablens --no-rebuild`
flash command above only reflashes the *application* partition, not MCUboot.
That's correct for routine re-flashing of a board that **already has a
matching `lablens` bootloader installed**. The first time you flash a board
with `lablens` at all — or any time you've switched to a different/new
signing key — the board's bootloader won't trust the new signature, and
you'll see it stuck in a silent boot loop
(`E: Image in the primary slot is not valid!` / `E: Unable to find bootable
image`, visible if you catch the serial console right as it resets). The fix
is to flash the **full sysbuild** once, with no `--domain`/`--no-rebuild`
restriction:
```bash
west flash -d build/lablens-camera --esp-device /dev/cu.usbmodemXXXX --reset-type watchdog-reset
```
After that first full flash installs a matching bootloader, the faster
`--domain lablens --no-rebuild` form is fine for subsequent app-only reflashes.

Close Serial Monitor before flashing; reopen at 115200 baud after.
If `watchdog-reset` reports an error at the end, that's expected/cosmetic —
the image still wrote and verified (README: "the old error appeared even
though flashing had worked").

**Confirmed boot output** (no SD card, fresh flash) — note there is
**no camera/OV3660 detection line at boot** in this firmware version; per
the "record first, transcribe afterward" architecture, camera init appears
to be lazy (deferred until a session actually starts), not something that
happens at boot like the README's older v2.2.2 description suggests:
```
I (esp_psram): Found 8MB PSRAM device
[inf] mflt: Reset Cause: Unknown
[inf] mflt: GNU Build ID: ...
I (BLE_INIT): ...
LabLens firmware 2.3.1+0 advertising: Lori
Image confirmed: yes
```

### 0.2 SD card

Format FAT32. Load the Oido model once per card (no card reader needed —
goes over the same USB connection, close Serial Monitor first):

```
python lablens/tools/upload_model.py --port COM21 lablens/models/oido_v2b.tnm
```

Insert the card before powering the board.

### 0.3 Wiring (confirm before demoing — see discrepancy note)

* Button: D0/GPIO1 to GND. Internal pull-up is enabled; **no external
  resistor needed.** Use a four-leg switch's normally-open contacts, not an
  internally-joined pair.
* LED: D1/GPIO2 → resistor → LED anode (long leg); cathode (short leg) to GND.
  **README.rst says 330Ω; the handoff note says 220Ω was actually used —
  confirm which one is physically wired before the demo**, since this is a
  real conflict between two sources I found, not something I'm resolving by guessing.
* D0/D1 avoid camera, mic, and SD pins — don't need to route around anything.

### 0.4 Wi-Fi / cloud-upload path

1. On the iPhone: Personal Hotspot on, **Maximize Compatibility** on, rename
   the phone with no apostrophe in the name (curly apostrophes don't match).
2. Connect the computer to that hotspot.
3. From the repo root, start the receiver and leave its terminal open:
   ```
   python lablens/tools/transcript_receiver.py
   ```
   It prints a `wifi_setup` command template and stores a token privately in
   `.keys/wifi-upload-token.txt`.
4. Find the computer's Wi-Fi adapter IPv4 via `ipconfig` (Windows) or
   `ifconfig`/`ipconfig getifaddr en0` (macOS) — not localhost, not the
   phone's gateway address.
5. On the board's serial console, run the `wifi_setup` line the receiver
   printed, then:
   ```
   wifi_test
   ```
   **Expect all four steps to say OK** (saved settings → hotspot join/IP →
   receiver `/health` → token `/auth`). The first failing step tells you what
   to check (wrong SSID/password, firewall blocking Python, wrong receiver IP,
   stale token).
6. If you change hotspots, restart the board — it only reconnects to a new
   one after reset.

### 0.5 Memfault

```
memfault upload-mcu-symbols --software-type zephyr-fw --software-version <version> build/lablens-camera/lablens/zephyr/zephyr.elf
memfault console --device-serial 1cdbd45c60d8 --port COM21
```
(Swap in your board's actual device-serial and the version in `prj.conf`'s
`CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION`.) Requires `MEMFAULT_PROJECT_KEY` and
the Memfault CLI account env vars set up once beforehand.

---

## 1. Wireless Demo & Secure Firmware Updates — Manual §3.5

*(Requires `wireless-demo/` — check out `ota-mgmt`. This machine's clone is
already on `ota-mgmt`.)*

**Required:** demonstrate wireless communication representing the product's
application; confirm every team member can build + flash the same repo;
implement and demonstrate FOTA with signed images, explain the implementation.

**The actual checkoff artifact for this lives in a separate app, `wireless-demo/`,
on the `ota-mgmt` branch — not in `lablens/`.** It's a standalone diagnostic
build (simulated experiment-step BLE events, not real audio/camera) built
specifically for this milestone, with real recorded results already in its
README (coredump size, reboot codes, a working release-cohort test). `ota-mgmt`
was never merged into `main`.

### 1.1 Build, flash, run

Windows PowerShell (from the repo root):
```powershell
. .\wireless-demo\tools\env.ps1 -Port COM20
west build --pristine -b xiao_esp32s3/esp32s3/procpu/sense wireless-demo
west flash
```

macOS/Linux (this machine):
```bash
source ~/zephyrproject/.venv/bin/activate
export ZEPHYR_BASE="$HOME/zephyrproject/zephyr"
python wireless-demo/tools/demo.py build --version 1.0.0
python wireless-demo/tools/demo.py verify --version 1.0.0
python wireless-demo/tools/demo.py flash --version 1.0.0 --port /dev/cu.usbmodemXXXX
python wireless-demo/tools/demo.py monitor --port /dev/cu.usbmodemXXXX
```
(Find the actual port first with `ls /dev/cu.usbmodem*`.)

Set the release version once in `wireless-demo/firmware-version.txt`. Build
both versions you'll need for the FOTA demo (`1.0.0` as the installed
baseline, `2.0.0` as the OTA update) before starting the demonstration.

Exit the monitor with Ctrl+]. Expect, after flashing v1 over USB:
```
Firmware 1.0.0+0 confirmed=1
```
plus recurring simulated BLE events on the console.

### 1.2 Wireless demonstration (BLE + MCUmgr FOTA)

Uses **nRF Connect for Mobile** on a phone — this is the specific app the
`wireless-demo` README names; confirm this is still the app your team
actually uses before assuming it for the demo.

1. Scan for **Lori** — not "T9-ILA-Demo Device 1"; that name is stale
   README text and doesn't match the actual firmware (checked directly
   against `CONFIG_BT_DEVICE_NAME` in `wireless-demo/prj.conf`). Connect,
   enter the 6-digit passkey printed on USB.
   *(Note for anyone reading `wireless-demo/src/main.c`: there are two
   GATT services in that file. The first ~430 lines are wrapped in
   `#if 0 ... #endif` — dead sample/reference code, not what's running.
   The real service is the `BT_GATT_SERVICE_DEFINE(lablens_svc, ...)` block
   further down, UUIDs `83177c5a-4806-4f5a-aabc-9089812d0001` (service),
   `...0002` (event/notify characteristic), `...0003` (version/read
   characteristic). Don't debug the `#if 0` block — it never runs.)*
2. Read the firmware-version characteristic, subscribe to the event
   characteristic, confirm events keep arriving (subscribing isn't automatic
   on connect). **Confirmed on hardware:** the event characteristic's CCC
   descriptor requires `BT_GATT_PERM_WRITE_ENCRYPT` — if the subscribe
   toggle shows "disabled" in nRF Connect, that means the link isn't paired
   yet, not a firmware bug. Pair first (passkey step above), *then*
   subscribe; an encrypted/bonded link is a precondition for notifications
   on this characteristic, not an optional extra.
3. Disconnect the scanner. Transfer `artifacts/lablens-v2.0.0-signed.bin` to
   the phone, reconnect using **nRF Connect Device Manager** (MCUmgr, not
   legacy Nordic DFU). *(Verified on this machine: the filename is derived
   directly from whatever `--version` string you pass to `build`/`verify` —
   `--version 2.0.0` produces `lablens-v2.0.0-signed.bin`. An older build on
   this machine from before this naming was `lablens-v2-signed.bin` [no
   decimal version] — always double check with `ls wireless-demo/artifacts/`
   rather than assuming either form.)*
4. Read image state, confirm v1 is the active baseline. Upload v2 as **Test
   Only**, mark Test if needed, reset once.
5. Reconnect, confirm v2 is active and events still arrive. To make it
   permanent: confirm the active image, read back confirmed state, reset,
   verify v2 persists.

**Failure cases to actually demonstrate, not just claim work:**
- **Rollback:** from confirmed v1, upload v2 Test Only, boot once, verify v2,
  **do not confirm**, reset again, verify v1 comes back.
- **Invalid signature:** upload `artifacts/lablens-v2.0.0-INVALID-SIGNATURE.bin`
  (only the signature byte is altered) as Test, and watch MCUboot actually
  reject it on the board — a passing local signature check alone doesn't
  prove the device-side rejection. (Confirmed on this machine: `demo.py verify`
  itself already reports `"No signature found for the given key"` and
  `PASS: valid 1.0.0 accepted; altered signature rejected locally` for this
  file — that's the *local* check the README warns isn't sufficient on its
  own; the board test is the part that actually matters.)
- **Interrupted upload:** disconnect BLE mid-transfer, reconnect, verify the
  baseline still runs, retry the full upload.
- **Confirmed persistence:** confirm a healthy v2, reset, verify the same
  version and event service survive.

USB can stay attached for power/logs, but **v2 must arrive over BLE** — don't
substitute a USB flash for the wireless delivery part of this checkoff.

**Bug found and fixed on this machine, flashed but not yet committed
anywhere:** `disconnected()` in `wireless-demo/src/main.c` never called
`bt_le_adv_start()` again. Connectable advertising stops the moment a
central connects and Zephyr does not resume it automatically — so after
the very first connect/disconnect cycle, the board goes permanently
unadvertised (invisible to a new scan) until power-cycled. This silently
breaks every failure-case test above that needs more than one
pairing attempt (rollback, invalid-signature, interrupted-upload). Fix is
one call added to the end of `disconnected()`:
```c
int err = bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, ad, ARRAY_SIZE(ad), sd, ARRAY_SIZE(sd));
if (err) {
	printk("Re-advertising after disconnect failed: %d\n", err);
}
```
This has been built and flashed onto the live board (`demo.py build
--version 1.0.0` / `demo.py flash ...`), so the device re-advertises
correctly right now — but the source change itself is **not committed**
yet. It belongs on `ota-mgmt` (same branch as the earlier heartbeat-hook
fix), not on this doc branch — don't let it get swept into a TESTING.md
commit.

### 1.3 Separately, lablens/ also demonstrates wireless comms

*(Requires `lablens/` on `main`/`feature/computer-vision` — different branch than
§1.1/§1.2 above.)* Not the same artifact as the checkoff above, but worth
showing too since it's the actual product behavior: `wifi_test` on the full
`lablens/` build (§0.4) — all four steps OK — plus a real
`oido_start`/`oido_stop` session actually uploading over Wi-Fi (§4 below).

---

## 2. Fleet Management — Manual §3.6 (Memfault)

*(Requires `wireless-demo/` — stay on `ota-mgmt`.)*

**Required, all of these must be demonstrated:** OTA management with version
info, coredump collection, MCU reboot reasons, metrics (battery/power status,
Zephyr default metrics, and forwarding at least one custom piece of device
info to Memfault's cloud).

**Same correction as §1 — this was actually built and validated in
`wireless-demo/` on the `ota-mgmt` branch, with real recorded results already
in that README**, not the Memfault config in `lablens/` (which has the right
Kconfig flags set but no recorded hardware results of its own — see the table
further down for how to demonstrate it there too, if you want to show both).

### 2.1 One-time Memfault SDK setup

```bash
export ZEPHYR_BASE="$HOME/zephyrproject/zephyr"
git clone https://github.com/memfault/memfault-firmware-sdk "$ZEPHYR_BASE/../modules/lib/memfault-firmware-sdk"
git -C "$ZEPHYR_BASE/../modules/lib/memfault-firmware-sdk" checkout 65f578b3bc767ffd6cbcb0cc6828992780761b84
west build --pristine -b xiao_esp32s3/esp32s3/procpu/sense wireless-demo
west flash
```
Set `MEMFAULT_ORG`, `MEMFAULT_PROJECT`, `MEMFAULT_ORG_TOKEN`, `MEMFAULT_PROJECT_KEY`
(or `.keys/memfault-local.json`) once. Project: `upenn-i6aa/nrf-project`,
hardware `mp`, software type `zephyr-fw`.

**Confirmed on hardware — these two credentials are not interchangeable,
and only one of them is actually required for this section:**
- `MEMFAULT_PROJECT_KEY` (found under the Memfault dashboard's project
  settings) is what the *device* uses to authenticate chunk/heartbeat
  uploads — this alone is sufficient for §2.3-2.5 below (coredump, reboot
  reason, heartbeat, `heartbeat_relay.py`). If "last seen" in the
  dashboard looks stale, check this key first.
- A **User API Key** (generated from your Memfault *profile* page, not org
  settings) is only needed for org-level CLI calls like `upload-mcu-symbols`.
  It does **not** block heartbeat/chunk relay, so don't chase it if all
  you're trying to confirm is "did the heartbeat make it to the cloud."
- If you see **"SymbolFileMissing"** on the processing log page, that's
  cosmetic for the heartbeat/coredump/reboot checkoff itself — it only
  affects whether a crash dump decodes with human-readable symbol names.
  Don't mistake it for the heartbeat having failed.

**Confirmed on hardware — the actual fix for the symbols-upload 401
(found and resolved this session):** a User API Key is *not* the same
credential as an "Organization Auth Token," even though the CLI's
`--org-token` flag sounds like it should accept either. `memfault-cli`
1.12.1's `authenticator.py` sends `--org-token` straight through as
`Authorization: Bearer <token>`, which only works for an actual Org Auth
Token (from org-level settings). A User API Key from your *profile* page
has to go through `--email`/`--password` (HTTP Basic auth) instead — the
CLI's own `--password` help text says "Account password **or user API
key**." Concretely:
```bash
memfault --org upenn-i6aa --project nrf-project \
  --email <your-memfault-account-email> --password <user-api-key> \
  upload-mcu-symbols --software-type zephyr-fw --software-version 1.0.0+0 \
  wireless-demo/build-fota-v1.0.0/wireless-demo/zephyr/zephyr.elf
```
*Recorded result:* with the right auth shape, this returned `"was already
uploaded"` — confirmed via the dashboard at
`https://app.memfault.com/organizations/upenn-i6aa/projects/nrf-project/software/zephyr-fw/versions/1.0.0%2B0`.
If you hit 401 again, check the auth *shape* (email+password vs.
org-token) before assuming the credential value itself is wrong — also
double check which email address the Memfault account actually uses, not
just whichever one feels obvious.

### 2.2 OTA management with version info

```bash
python wireless-demo/tools/demo.py build --version 2.0.0
python wireless-demo/tools/demo.py verify --version 2.0.0
python -m venv wireless-demo/artifacts/memfault-env
source wireless-demo/artifacts/memfault-env/bin/activate
pip install memfault-cli==1.12.1
python wireless-demo/tools/releases.py upload wireless-demo/artifacts/lablens-v2.0.0-signed.bin
```
In Memfault's Fleet → Cohorts, assign the demo XIAO to a test cohort and
target the uploaded release there, then:
```bash
python wireless-demo/tools/releases.py fetch DEVICE_SERIAL 1.0.0+0
```
**Expect** a verified signed binary download. Install it via the §1.2 BLE
flow, confirm it, then repeat the `fetch` call with `2.0.0+0` and **expect
HTTP 204** ("already latest").

*Recorded result (this branch's README):* cohort returned `2.0.0+0` when
queried as `1.0.0+0`, and `204` when queried as `2.0.0+0`; the downloaded
image's SHA-256 matched what was transferred over BLE, and it booted.

### 2.3 Coredump collection

```bash
python wireless-demo/tools/demo.py monitor --port /dev/cu.usbmodemXXXX
```
In the board shell, in order (the assert deliberately resets the board — wait
for the shell to come back before the last command):
```
mflt get_device_info
mflt coredump_size
mflt test assert
mflt get_core
```
**Expect** `mflt get_core` to report a stored coredump with nonzero size.
Upload symbols from the matching `build/wireless-demo/zephyr/zephyr.elf` for
cloud symbolication.

*Recorded result:* `mflt get_core` reported `"Has coredump with size: 20196"`.

### 2.4 MCU reboot reasons

```
mflt test reboot
mflt get_reboot_reason
```
Run the second command after reconnecting. Expect the SDK's user-reset reason
after the intentional reset, and a distinct stored reason after `mflt test
assert` (hardware reset cause and the retained software reason are separate
values).

*Recorded result:* `mflt test reboot` → hardware code `0x0008` (software
reset), stored code `0x0002` (user reset); the earlier assert produced stored
code `0x8001`.

### 2.5 Metrics and forwarding ≥1 custom value to the cloud

```bash
# in the XIAO shell: mflt get_device_info — copy serial + software version
python wireless-demo/tools/telemetry.py symbols 1.0.1+0 build/wireless-demo/zephyr/zephyr.elf
python wireless-demo/tools/telemetry.py console DEVICE_SERIAL /dev/cu.usbmodemXXXX
```
In that console:
```
mflt metrics_dump heartbeat
mflt test heartbeat
mflt export
```
**Expect** the console to print `LabLens power: USB host active=1`.
`UsbHostActive` measures active USB frames; `BrownoutAtBoot` records the
SoC's undervoltage reset flag — neither is a fuel-gauge battery percentage,
and the manual's requirement is "battery SoC **or power status**," so this
satisfies it as power status. The SDK's own Zephyr CPU/stack metrics come
along for free. In Memfault's processing log, confirm the device serial,
version, heartbeat, and reboot/coredump events all show up; in metrics,
confirm `UsbHostActive`, `BrownoutAtBoot`, and `cpu_usage_pct`.

For continuous, automatic version reporting (rather than one manual poll):
```bash
wireless-demo/artifacts/memfault-env/bin/python wireless-demo/tools/heartbeat_relay.py /dev/cu.usbmodemXXXX
```
Runs every minute while the XIAO stays connected; stop with Ctrl+C, or bound
it for a demo with `--cycles 3`. Confirm in the processing log, filtered by
device serial, that `ReceivedDataOtaCheckForUpdateEvent` entries show
successive timestamps and the board's reported version.

*Recorded result (this machine, this session):* `heartbeat_relay.py
/dev/cu.usbmodem1101 --cycles 1` → `Found 84 Chunks ... ✓ Chunks uploaded
successfully`, with a direct dashboard link printed to confirm. This is
the actual, confirmed "forward to the cloud automatically" evidence for
this checkoff — don't re-derive it from scratch next time, just re-run
the same command with the project key set correctly (see the credential
note above) and check the same processing log.

### 2.6 Also demonstrable in `lablens/` itself (not the recorded checkoff evidence, but real)

*(Requires `lablens/` on `main`/`feature/computer-vision`.)*

| Manual requirement | How the full `lablens/` build also provides it |
|---|---|
| OTA management with version info | `CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION` reported as the Memfault software version; same FOTA path as §1.2 but on the `lablens/` image |
| Coredump collection | `CONFIG_MEMFAULT_COREDUMP_STORAGE_ESP32_FLASH=y` |
| MCU reboot reasons | `CONFIG_MEMFAULT_REBOOT_REASON_GET_HWINFO=y` + `CONFIG_MEMFAULT_RECORD_REBOOT_ON_SYSTEM_INIT=y`; custom `BrownoutAtBoot` |
| Metrics / power status | Same `UsbHostActive` custom metric |
| Zephyr default metrics | `CONFIG_MEMFAULT_METRICS_DEFAULT_SET_ENABLE=y`, 60 s heartbeat |

```
memfault upload-mcu-symbols --software-type zephyr-fw --software-version <version> build/lablens-camera/lablens/zephyr/zephyr.elf
memfault console --device-serial <device-id> --port COM21
```
**(UNVERIFIED):** this exists as Kconfig, but — unlike `wireless-demo/` above
— I don't see a recorded hardware pass for it specifically; and separately,
confirm transcription still keeps up in real time now that part of the fast
internal memory budget was given to the camera (per the Nov 28-29 handoff,
this wasn't checked either).

---

## 3. Closing the Loop: HIL Testing + AI — Manual §3.7

**Required:** build ≥1 peripheral driver via an AI-assisted, test-driven,
hardware-in-the-loop workflow (Saleae-verified), and a low-power mode
feature with before/after PPK2 power measurements.

**Status: in progress** — Lori is restoring the GPIO/audio-activity work in
the closed-loop sandbox as of this writing. What follows is the *procedure
your team already planned*; treat every expected value below as the
**target**, not a confirmed result, until you've actually run it yourself.

The sandbox for this is a separate repo entirely — `~/closed-loop-starter`
on this machine (cloned from the course's starter kit), not a branch of
this repo. Related pass-test docs also exist on the `lablens-audio-checkoff`
branch of this repo:
```
git fetch origin lablens-audio-checkoff
git checkout lablens-audio-checkoff
```
The chosen peripheral is a GPIO output (D0) driven by an audio-activity
detector (not an IMU — that's just the manual's own example), plus a
duty-cycled-microphone low-power comparison.

### 3.1 Build

Standalone target, separate build directory, `xiao_esp32s3/esp32s3/procpu/sense`:
```
west build --pristine -b xiao_esp32s3/esp32s3/procpu/sense <app-dir>
```
(`<app-dir>` — confirm the exact directory name with Lori once the restore
is done; the baseline binary referenced in the planning docs is
`build/lablens-audio-activity-v1/zephyr/zephyr.bin`.)

### 3.2 GPIO peripheral — Saleae-verified timing

The firmware emits a simulated event on D0 (GPIO1) every ~1 second: LOW at
rest, a HIGH pulse, then back LOW.

1. Flash and let it run.
2. Probe D0 against GND with the Saleae (passive probes, no amplification).
3. Capture ≥101 rising edges. **Targets:** each of the 100 periods
   1000 ± 10 ms; each HIGH pulse 50 ± 5 ms; each LOW gap 950 ± 15 ms; output
   is LOW before the first event.

### 3.3 Audio-activity driver — Saleae-verified clock + logic

I2S0 PDM RX: GPIO42 clock, GPIO41 data, hardware PDM→PCM, 16000 samples/s,
signed 16-bit mono. An RMS-based detector drives D0: activate at RMS ≥ 160
counts, release after 400 ms below 110 counts (hysteresis so values in
[110, 160) can't re-activate).

1. **Electrical clock check (Saleae on GPIO42 vs. GND):** target
   1.024 MHz ± 1%; confirm continuous activity on GPIO41 (the data line).
2. **Logic check (Saleae on D0 vs. GND):** quiet room → zero rising edges
   for 10 s. Speak for 2 s, five separate trials, 2+ s of silence between —
   **target 5/5 trials produce a HIGH episode** that returns LOW afterward;
   each held HIGH episode ≥ 380 ms with no LOW glitches inside it.

### 3.4 Low-power mode — before/after PPK2 measurement

**Planned change:** fix the CPU clock at 160 MHz instead of 240 MHz via a
local devicetree overlay (all other config — I2S/PDM clock, 16 kHz mono,
frame size, thresholds, hold time — held constant between the two images
being compared), and compare continuous microphone RX against duty-cycled RX
on the same board.

**PPK2 wiring (confirm polarity against your board's actual pad labels
before connecting power):**
- PPK2 `VOUT` → board `BAT+`; PPK2 `GND` → board `BAT-`; `VIN` unused.
- Disconnect the real battery and USB power before connecting/enabling the
  PPK2 — don't feed two supplies into the board at once.
- Keep the Saleae's passive D0/GND probes in exactly the same place for both
  the baseline and optimized runs, so the two captures are comparable.
- PPK2 USB (data+power) → the measuring computer; note the Power Profiler
  GUI and a Python script can't both own the PPK2's serial port at once.
- **Get a TA to approve the actual power path and pins before the first
  PPK2 measurement.** Don't power the board from both PPK2 and USB at once.

**Procedure:** record **three separate 60-second PPK2 traces** per image
(baseline continuous-RX, then optimized duty-cycled-RX), same supply voltage
and sound sequence each time. **Pass condition:** every optimized trace has
lower mean current than its paired baseline trace, AND the optimized image
still reliably resumes delivering changing PCM statistics (no capture errors)
after each off interval.

**Report:** mean current (mA) per trace, energy (mJ = mean mA × supply V ×
duration s), and percent reduction = `100 × (baseline mean − optimized mean)
/ baseline mean`. Brief sounds occurring during an off interval can be missed
— that's an expected, disclosed limitation of duty-cycling, not a bug to
hide.

---

## 4. MVP Demo & Demo Day — Manual §3.11 / §3.12

*(Requires `lablens/` on `main`/`feature/computer-vision`.)*

**Required (§3.11, "a compilation of all the work you've done so far"):**
≥2 devices showing full functionality; transmitting key data to a cloud
server; FOTA with signed images; Closed Loop AI development; Memfault/AWS
IoT device management; functioning/integrated peripherals.

This is the full, real walkthrough — run it start to finish on **two**
boards before the actual demo, not just one, since "≥2 devices" is a
listed requirement.

**Per board:**

1. **Insert the SD card first.** Confirmed on hardware: without a card,
   `oido_status` reports `SD card unavailable` (not `idle`), and in that
   state `oido_start` is correctly refused with
   `Oido is not idle; use oido_status` — the button/session flow never
   starts at all, so there's nothing further to test on a board without a
   card inserted.
2. Confirm idle: `oido_status` → `Oido: idle; ... mode=record then transcribe`
3. Confirm Wi-Fi: `wifi_test` → `1/4 OK`, `2/4 OK`, `3/4 OK`, `4/4 OK` (§0.4)
4. **Start a session** — press the button (or `oido_start`). **Camera/OV3660
   detection happens here, not at boot** (confirmed: no `OV3660:` line
   appears anywhere in the boot log on this firmware version — camera init
   looks to be deferred until a session actually starts, unlike the older
   v2.2.2 description). Expect:
   - Recording LED turns on
   - USB prints `Button: START requested`
   - Expect a line starting `Camera ready: 320x240 MJPEG, 10 fps, ...`
   - Expect a line starting `Camera: recording /SD:/SESSIONS/...`
   - `Microphone: recording started` after about a second of warmup
5. **Act out something** in front of the camera while speaking — this is
   your "functioning peripherals" evidence (mic + camera + button + LED all
   operating together).
6. **Stop the session** — press the button again (or `oido_stop`):
   - LED turns off
   - `Microphone: recording stopped`
   - Expect a line starting `Camera saved: ..., N frames, 0 bad frames (0)`
     with a nonzero frame count and 0 bad frames
   - `oido_status` shows `loading` → `transcribing saved audio` → `uploading`
     in sequence; a new session is rejected with "not idle" until this
     finishes
7. **Transcript appears:** look for `Partial:` lines while it's working, then
   a final `Transcript: [start - end s] ...` line
8. **Upload happens automatically:** expect `Wi-Fi uploaded: ...` on the MCU
   and `Saved ...` in the receiver's terminal. If an upload fails, the SD
   copy stays and retries at the next session end, or manually via:
   ```
   sd_upload_pending
   ```
9. **Confirm on the SD card itself:**
   ```
   sd_ls /SD:/SESSIONS
   ```
   A session with a matching `.OK` (text/audio) or `.VOK` (video) receipt
   file has been successfully uploaded.
10. **Confirm on the receiving computer:** check
    `lablens/output/transcripts/wifi/<device-id>/` for the session's `.txt`
    and `.avi` (or `.wav`, in raw-audio mode) files, named with a content-hash
    suffix. Play the `.avi` back in a normal video player.
11. **FOTA:** §1's recorded FOTA evidence is on a *different* board/firmware
    (`wireless-demo/`, not the two boards you're running here) — don't claim
    it's the same artifact. Two honest options: (a) show §1.2's FOTA flow
    live on the `wireless-demo` board as a separate station, explicitly
    narrated as "this validates the signed-update infrastructure our product
    firmware reuses," or (b) actually repeat §1.2's build-a-higher-version →
    upload over BLE → confirm flow on one of these two `lablens/` boards —
    but that path is **unverified on this firmware** (the FOTA Kconfig is
    there, but I found no recorded hardware pass for it on `lablens/`
    itself), so rehearse it beforehand rather than trying it live for the
    first time at the demo.
12. **Memfault:** same honesty call as above — §2.1-2.5's recorded results
    are from `wireless-demo/`. `lablens/` has the same Kconfig (§2.6) but,
    per the handoff doc's own "memory is nearly full" note, hasn't been
    confirmed to behave the same under load. Bring the `wireless-demo`
    dashboard view as your proven Fleet Management evidence; treat live
    `lablens/`-board Memfault output as a bonus if it works, not the
    load-bearing proof.
13. **Closed Loop AI:** per §3, in progress as of this writing — confirm
    it's finished before counting on having this piece ready. It's a
    separate artifact from the `lablens` boards and `wireless-demo` board —
    bring whatever repo/capture evidence exists for it too.

**Demo Day (§3.12) is the same demonstrable functionality**, just live and
timed (7-minute pitch, then a parallel "poster session" where VCs visit your
table) — nothing new to test here beyond what §4 above already covers;
rehearse hitting every point above inside your table's visit window.

---

## 5. HRS/SRS validation checklist

Per the IoT Venture Manual, "HRS and SRS should be implemented and validated
at this point." The list below is pulled from `README.md` on
`feature/computer-vision` (source of truth per Amy, not the older/shorter
copy that used to live on `feature/camera`). For each line: a pointer to
where you've already demonstrated it in this guide, or a blank if nobody's
actually confirmed it yet — don't fill a blank in from memory, go run it.

### Hardware Requirements Specification

| ID | Requirement | Status | Proof pointer | How to run it yourself / what's blocking you |
|---|---|---|---|---|
| HRS-01 | XIAO ESP32-S3 Sense, 8 MB PSRAM, for processing and BLE communication with a computer | Confirmed | §0.1 boot log `Found 8MB PSRAM device`; §1.2 BLE connect/pair | **Runnable right now, no SD card or session needed.** Flash either board, open the serial monitor, check for the PSRAM line at boot; scan for it over BLE to confirm comms. |
| HRS-02 | Included camera captures experiment observations | Confirmed | §4 step 4 `Camera ready: 320x240 MJPEG...`; step 6 `Camera saved: ..., N frames, 0 bad frames` | **Blocked without an SD card.** Camera only inits once a session starts (§4 step 4), and `oido_start` is refused with no card inserted. Insert a FAT32 card, then run §4 steps 1/4/6. |
| HRS-03 | Included PDM digital microphone for verbal notes | Confirmed | §4 step 4 `Microphone: recording started`; step 6 `Microphone: recording stopped` | **Blocked without an SD card** — same session-start gate as HRS-02. |
| HRS-04 | microSD slot + 32 GB microSDHC card for event storage and media buffering | Confirmed | §4 step 9 `sd_ls /SD:/SESSIONS` showing saved session files *(note: FAT32 storage/retrieval is confirmed; the card's actual 32 GB capacity specifically has never been checked — don't claim that number without looking)* | **Can't validate at all without a physical SD card** — this is the one requirement with no workaround. |
| HRS-05 | Tactile button + status LED for recording controls and visible device state | Confirmed | §4 step 4 `Button: START requested` / LED on; step 6 LED off | **Partially runnable without SD:** pressing the button with no card confirms the refusal path works (correct error handling), but the actual recording-state behavior (LED on/off, button starting/stopping a real session) needs a card — same gate as HRS-02/03. |

### Software Requirements Specification

| ID | Requirement | Status | Proof pointer | How to run it yourself / what's blocking you |
|---|---|---|---|---|
| SRS-01 | Local vision subsystem evaluates activity/inactivity, hand/pipette movement, tube handling; reports uncertain observations as unknown | **Unconfirmed** | | **Not runnable by you regardless of hardware.** This is Amy's CV work on `feature/computer-vision`; blocked until that lands, not an SD-card or board issue. |
| SRS-02 | Each event includes event ID, session ID, device-relative timestamp, synchronized wall-clock time (when available), event type, source, and applicable confidence/protocol-step/media references | **Unconfirmed** | | **Blocked without an SD card.** Events are only generated during a live session (same gate as HRS-02/03) — once you have a card, check the actual BLE event payload against this field list. |
| SRS-03 | BLE carries session commands, status, time sync, compact events; local logging continues through disconnection within storage limits; acknowledgments + duplicate detection on reconnection | Partially confirmed | §1.2 notify-after-pair + the BLE re-advertise-on-disconnect fix (this session) cover the connection/reconnection mechanics. **Unconfirmed:** logging continuing through a disconnection, and ack/duplicate-detection behavior specifically — nobody has forced a disconnect mid-logging and checked | **The connection-mechanics half is runnable right now** on a `lablens/` board, no SD needed (pair, disconnect, reconnect, confirm it re-advertises). **The logging-continuity half is blocked without an SD card** — you need an active session to disconnect out of. |
| SRS-04 | Cloud processing generates transcripts and protocol-related observations for researcher review, preserving corrections and links to source records | Partially confirmed | §4 steps 7-8 (`Transcript: [start - end s] ...` + `Wi-Fi uploaded: ...`) cover transcript generation and upload. **Unconfirmed:** the "protocol-related observations" half depends on SRS-01's vision output, and no correction-preservation flow has been tested | **Transcript-generation half: blocked without an SD card** (needs a full §4 session). **Protocol-observations half: blocked on SRS-01/Amy regardless of hardware.** |

**Bottom line:** the hardware side (HRS) is in good shape — every line has a
real, already-demonstrated pointer. The software side (SRS) is where the
actual risk is: SRS-01 (vision inference) is the one Amy's still building,
and SRS-02/03/04 either depend on it or just haven't been specifically
tested yet. Don't claim SRS-01/02 as "done" without checking with Amy first.

---

## Appendix A: board shell command reference

| Command | Does |
|---|---|
| `oido_status` | Current state (idle / listening / loading / transcribing saved audio / uploading / SD card unavailable / ...), audio frame count, mode |
| `oido_start` | Begin a session (same as pressing the button) |
| `oido_stop` | End a session, finish transcript/video (same as pressing the button again) |
| `wifi_setup "SSID" "password" PC_IP hex_token` | Save Wi-Fi + receiver credentials (printed by `transcript_receiver.py`) |
| `wifi_test` | Four-step connection check with no recording involved |
| `wifi_status` | Current Wi-Fi state/IP without secrets |
| `sd_ls [/SD:/SESSIONS]` | List SD card contents and file sizes |
| `sd_cat /SD:/SESSIONS/S0000001.TXT` | Print a saved session's text to the console |
| `sd_upload_pending` | Retry completed sessions (text, audio, video) not yet acknowledged |
| `sd_clear_sessions CONFIRM` | Permanently delete all `S*`-style session files (irreversible; resets numbering to 1) |
| `model begin` / `model chunk <offset> <hex>` / `model finish` | Low-level protocol `upload_model.py` drives — you shouldn't need to type these by hand |

**On `wireless-demo/` (§1, §2), additional shell commands:**

| Command | Does |
|---|---|
| `mflt get_device_info` | Print the board's Memfault device serial + running software version |
| `mflt coredump_size` | Check how much coredump storage is in use |
| `mflt test assert` | Deliberately crash the board to generate a coredump (resets it) |
| `mflt get_core` | Report whether a stored coredump exists and its size |
| `mflt test reboot` | Deliberately reset the board to generate a reboot-reason record |
| `mflt get_reboot_reason` | Report the stored reboot reason (run after reconnecting) |
| `mflt metrics_dump heartbeat` | Print the current heartbeat metrics collection state |
| `mflt test heartbeat` | Force an immediate heartbeat (prints `LabLens power: USB host active=1`) |
| `mflt export` | Push queued Memfault data out now, instead of waiting for the next interval |

## Appendix B: PC-side tool reference

| Script | Purpose |
|---|---|
| `lablens/tools/transcript_receiver.py` | Wi-Fi upload receiver; must be running and the PC must be on the hotspot during any session you want uploaded |
| `lablens/tools/upload_model.py --port COMxx lablens/models/oido_v2b.tnm` | One-time Oido model upload to the SD card over USB |
| `lablens/tools/oido_terminal.py --port COMxx` | Optional second PC-side copy of transcripts via USB (not required — the board now saves everything to SD/Wi-Fi on its own) |
| `lablens/tools/releases.py upload/fetch ...` | Memfault-integrated release publication, SHA-256 + signature verified download, for the OTA management requirement |

**On the `ota-mgmt` branch, `wireless-demo/tools/`:**

| Script | Purpose |
|---|---|
| `env.ps1 -Port COMxx` (Windows) | Dot-source once per terminal: sets workspace Python/SDK/port/sysbuild |
| `demo.py build\|verify\|flash\|monitor\|ports --version X.Y.Z [--port ...]` | Versioned build/flash helper (macOS/Linux); `demo.ps1` is the Windows equivalent |
| `releases.py upload <signed.bin>` / `fetch <serial> <version>` | Same Memfault release publish/lookup tool as Appendix B above, used here for the OTA-with-version-info checkoff |
| `telemetry.py symbols <version> <elf>` / `console <serial> <port>` | Upload symbols, then open a live Memfault console against the board |
| `heartbeat_relay.py <port> [--cycles N]` | Continuously forwards the board's version + queued Memfault chunks every 60s, for the "forward to the cloud automatically" requirement |

---

## Known gaps (confirm before you rely on them in a demo)

Pulled from the Nov 28-29, 2026 handoff doc — don't assume these are fixed
just because code exists:

- **Video upload over Wi-Fi: fix written, not yet tested on the board.**
  Rebuild, flash, then run `sd_upload_pending` to retry sending a video
  that's already sitting on the SD card from an earlier failed attempt.
- **Raw-audio mode (`CONFIG_LABLENS_EDGE_PROCESSING=n`): built, computer
  side tested, board side not yet tried.**
- **Transcription speed with the camera running: unconfirmed.** Part of the
  transcriber's fast internal memory was given to the camera.
- **LED resistor value: README says 330Ω, a teammate's note says 220Ω was
  actually used.** Confirm which is physically on the board before a demo.
- **Internal memory is nearly full** after adding the camera — a new
  feature may require trimming something else first; budget time to check
  this if you add anything new before a demo.
- **Hotspot password currently lives in the README and the receiver's own
  printed output.** Rotate the hotspot password and upload token before the
  repository (or anything containing it) is shared or made public.
- **§1/§2's recorded evidence is on `wireless-demo/` (branch `ota-mgmt`),
  a separate diagnostic app from the actual `lablens/` product firmware.**
  `lablens/` has the matching Kconfig flags but no recorded hardware pass
  of its own for FOTA/Memfault — don't conflate the two when explaining
  this to the teaching team.
- **§3 (Closing the Loop) was being restored as of this writing**  — confirm it's
  actually finished, with real Saleae/PPK2 captures, before the MVP demo.
