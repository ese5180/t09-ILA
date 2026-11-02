LabLens Team 9: Wireless Demo and Signed BLE FOTA
================================================

Hardware: Seeed Studio XIAO ESP32-S3 Sense (Espressif, not Nordic).
Framework: Zephyr RTOS; adapted from samples/bluetooth/peripheral.
The original main.c is retained in a disabled #if 0 block with its license.
Active firmware sends SIMULATED experiment markers every 3 seconds. BOOT is
not used as an application button. Camera, audio and action recognition are not
implemented by this demo.

Minimum demonstration
---------------------

1. Connect and receive timestamped LabLens step events in nRF Connect for Mobile.
2. Install signed version 1 plus MCUboot once over USB.
3. Upload signed version 2 over BLE using nRF Connect Device Manager.
4. Read version 2 and verify experiment notifications still work, then confirm.
5. Demonstrate invalid-signature rejection and unconfirmed-update reversion.

Both versions build and verify locally. A version 1 to version 2 update over BLE
was observed on hardware. Confirmation persistence, hardware signature rejection,
and unconfirmed-update reversion still need recorded verification.

Build (from repository root)
----------------------------

Use your existing Zephyr workspace and installed ESP32-S3 toolchain::

   source ~/zephyrproject/.venv/bin/activate
   export ZEPHYR_BASE="$HOME/zephyrproject/zephyr"
   python wireless-demo/tools/demo.py keygen
   python wireless-demo/tools/demo.py build --version 1
   python wireless-demo/tools/demo.py verify --version 1
   python wireless-demo/tools/demo.py build --version 2
   python wireless-demo/tools/demo.py verify --version 2

Fetch missing radio blobs with `west blobs fetch hal_espressif` from the Zephyr
workspace. The helper uses that workspace's .venv/bin/python and .venv/bin/west.
An alternative workspace can be selected through ZEPHYR_BASE, with its .venv
in the parent directory. Keep paths free of spaces.

keygen preserves an existing key. The unique ECDSA-P256 private key is stored in
.keys/lablens-signing.pem (Git-ignored; directory mode 700, key mode 600).
Back it up privately. Never commit it or send it to the phone. Each teammate
can create their own key and install their matching bootloader on their own
board. Updates to an existing board must use its original trusted key.
Do not substitute MCUboot's publicly available example signing keys.

Build directories are separate: build-fota-v1 and build-fota-v2. The old build/
contains the earlier notification-only firmware; do not use it for FOTA flashing.
The helper never flashes or changes chip eFuses. sysbuild.conf intentionally
has no default signing key; use the helper to pass your local key explicitly.

One-time USB installation of version 1
--------------------------------------

Close serial monitors. Verify the current port, then flash BOTH sysbuild domains::

   python -m serial.tools.list_ports -v
   west flash -d wireless-demo/build-fota-v1 --esp-device /dev/cu.usbmodem1101 --reset-type watchdog-reset

Use your actual port if different. This replaces the current simple-boot image
with MCUboot at 0x0 and the signed application at 0x20000. Both components must
be installed for this transition; flashing only the application is insufficient.
No hardware Secure Boot eFuses are programmed by this workflow.

Serial monitor (Control+] exits)::

   python -m serial.tools.miniterm /dev/cu.usbmodem1101 115200

The firmware prints its version and confirmation status every three seconds.
A reset may briefly disconnect USB; reopen the monitor after the port returns.

Phone connection and event verification
---------------------------------------

Attach the external antenna and keep it clear of metal. In nRF Connect for
Mobile, scan for T9-ILA-Demo Device 1. Disconnect other apps before connecting
from a different app. Pair using the six-digit passkey shown in the terminal.
After changing firmware, refresh service discovery; if necessary forget the old
bond on the phone and pair again. Do not erase settings unnecessarily.

The advertised UUID is now the MCUmgr management service so update clients can
find it. The LabLens service remains discoverable once connected:

* LabLens service: 83177c5a-4806-4f5a-aabc-9089812d0001.
* Event notifications: 83177c5a-4806-4f5a-aabc-9089812d0002.
* Readable firmware version: 83177c5a-4806-4f5a-aabc-9089812d0003.

Read the version characteristic as UTF-8. Subscribe to the event characteristic
and verify a new 16-byte event arrives every three seconds. Custom services may
be labeled Unknown by a generic scanner. notify=0 means queued, not proof of
phone receipt. Negative notify values while unsubscribed are expected.

Event wire format, version 1 (unchanged)
----------------------------------------

All multibyte values are unsigned little-endian; no C structure padding or
string terminator is transmitted:

* Bytes 0-3: 32-bit event sequence, starts at 1 after restart.
* Bytes 4-11: 64-bit uptime in milliseconds at event creation.
* Byte 12: 1 = protocol-step marker.
* Byte 13: 1 = SIMULATED timer source.
* Bytes 14-15: 16-bit protocol step, cycles 1 through 10.

Example: event 1, uptime 3000 ms, simulated step 1::

   01 00 00 00 B8 0B 00 00 00 00 00 00 01 01 01 00

Time is relative to device startup, not synchronized calendar time or reception
time. There is no persistence, disconnected replay, or session identifier yet.

Update version 1 to version 2 over BLE
--------------------------------------

Install nRF Connect Device Manager on the phone (an MCUmgr-compatible client).
The Nordic exercise uses this same management protocol; Nordic SDK-only
CONFIG_NCS_SAMPLE_MCUMGR_BT_OTA_DFU is replaced here by explicit upstream Zephyr
settings in prj.conf.

1. Confirm version 1 boots and sends events. In Device Manager, read image state
   and confirm the active version 1 image if it is not already confirmed.
2. After verify --version 2, transfer artifacts/lablens-v2-signed.bin to the
   phone's Files storage, for example by AirDrop. Never transfer .keys/.
3. Disconnect nRF Connect for Mobile, connect Device Manager, and pair if asked.
4. Open Image/Firmware Upgrade, select the signed v2 file and choose Test Only
   (or use Advanced controls: upload, mark test, reset). Avoid automatic
   Test & Confirm when you intend to demonstrate rollback.
5. Wait for upload, then reboot if the client does not do so automatically.
   MCUboot checks the signature and swaps the candidate into the primary slot.
6. Reconnect and read image version 2.0.0+0. Verify LabLens events still arrive.
   To use the scanner app, disconnect Device Manager first, then reconnect it
   afterward to confirm the update.
7. Use the image-management Confirm command for the running v2 image. Read back
   confirmed=true. Do this before another reset if you want to keep v2.

Button names vary by app version; image upload/test/reset/confirm are the
underlying operations. USB may remain connected for power and logs throughout;
version 2 must be transferred over BLE, not west flash. Do not use the older
Nordic legacy DFU application/protocol.

Failure demonstrations
-----------------------

Unconfirmed update: begin with confirmed v1, upload v2 as Test Only, verify v2
runs, do NOT confirm it, then reset. Expect MCUboot to restore v1. Capture logs
and image state. Confirming v2 intentionally removes this automatic rollback.

Invalid signature: from stable v1, upload artifacts/lablens-v2-INVALID-SIGNATURE.bin
and request a test boot. This copy has an altered ECDSA signature but unchanged
payload hash. Expect rejection rather than execution of v2; capture MCUboot
logs and verify v1 still runs. If the phone rejects before transfer, record
that separately: it does not demonstrate bootloader-side rejection.

Upload-timeout fix: the first upload attempt disconnected with reason 0x08
while a large flash erase was logged. The erase was a suspected cause, not
independently proven. CONFIG_IMG_ERASE_PROGRESSIVELY=y now erases as data arrives;
CONFIG_BT_PERIPHERAL_PREF_TIMEOUT=400 requests a 4-second supervision timeout
(the central negotiates the actual value). Both releases were rebuilt with the
same key, v1 reinstalled by USB, and the subsequent v2 update succeeded.

Interrupted/corrupted download: an incomplete or invalid candidate must not
replace the valid primary application. Signature/hash validation and the swap
algorithm provide protection; interrupted transfers and power-loss recovery
still require hardware validation. Resetting is not the same test as cutting
power during a flash operation. No anti-rollback version policy is configured.

Boot process and storage (section 3.5.5)
----------------------------------------

Normal boot::

   ESP32-S3 immutable ROM -> MCUboot -> verify primary image -> LabLens

Update path::

   phone -> authenticated BLE MCUmgr service in running LabLens
         -> write candidate to secondary external-SPI-flash slot
         -> mark TEST -> reset -> MCUboot verifies signature and hash
         -> swap using move -> run candidate -> operator tests -> CONFIRM
                                                       |
                                   reset without confirmation -> revert

The application handles downloading, not MCUboot. BLE was chosen because the
product already uses a nearby phone/computer for compact event transport; it
avoids adding Wi-Fi provisioning solely for this demo. FOTA uses a separate
GATT service and does not replace the event service.

The XIAO has 8 MiB external SPI NOR flash. Seeed's schematic explicitly labels
External Flash; no additional module or SD card is used for the update slot:
https://files.seeedstudio.com/wiki/SeeedStudio-XIAO-ESP32S3/res/XIAO_ESP32S3_SCH_v1.2.pdf

The board currently includes the default 4-MiB partition layout:

* MCUboot: 0x000000, 64 KiB.
* System region: 0x010000, 64 KiB.
* Primary image: 0x020000, 1344 KiB.
* Secondary image: 0x170000, 1344 KiB (download destination).
* Additional APPCPU and low-power-core image slots remain reserved, unused by
  this application. Storage/settings: 0x3B0000, 192 KiB.
* Core dump: 0x3FF000, 4 KiB. The layout has gaps and does not allocate all 8 MiB.

Image headers, signatures, trailers and the move algorithm reduce usable image
capacity below nominal slot size. The current signed images fit comfortably.
Measured local binary sizes after the progressive-erase fix: MCUboot 53,888
bytes; signed v1 429,548 bytes; signed v2 429,547 bytes. Signature lengths may
vary slightly on rebuild. These are file lengths, not reserved partition sizes.

Security boundary: MCUboot verifies signed applications, but hardware Secure
Boot v2 is not provisioned here. Without a protected bootloader/key, an attacker
with physical reprogramming access could replace the verifier. Passkey pairing
protects management access; it is separate from image signing. Private signing
keys stay on the developer machine. Signed images are not encrypted images.

Reproducing the toolchain
-------------------------

Baseline: Zephyr commit 8445f9958c756bc91931882c07e174e9650e55c9,
MCUboot aa32eaaa (full revision in west-lock.yml), West 1.5.0, Zephyr SDK 1.0.1.
west-lock.yml pins the actual cloned dependency repositories used for this build.
It does not require Nordic's nRF Connect SDK (this is an Espressif board).

For a fresh teammate workspace, install host prerequisites/SDK per Zephyr's
getting-started guide and use the pinned manifest in a NEW directory. Do not
reinitialize an existing workspace::

   mkdir -p ~/lablens-zephyr/manifest
   cp wireless-demo/west-lock.yml ~/lablens-zephyr/manifest/west.yml
   python3 -m venv ~/lablens-zephyr/.venv
   source ~/lablens-zephyr/.venv/bin/activate
   pip install west==1.5.0
   west init -l ~/lablens-zephyr/manifest
   cd ~/lablens-zephyr
   west update
   pip install -r zephyr/scripts/requirements.txt
   pip install -r bootloader/mcuboot/scripts/requirements.txt
   west blobs fetch hal_espressif
   export ZEPHYR_BASE="$HOME/lablens-zephyr/zephyr"

Return to your cloned t09-ILA repo and run the helper. Ensure the SDK includes
the xtensa-espressif_esp32s3 toolchain. Each teammate must actually pull/build/
flash; instructions and a local build alone do not satisfy that requirement.

References
----------

* Exercise: https://academy.nordicsemi.com/courses/nrf-connect-sdk-intermediate/lessons/lesson-9-bootloaders-and-dfu-fota/topic/exercise-5-fota-over-bluetooth-low-energy/
* MCUboot: https://docs.mcuboot.com/readme-zephyr.html
* Upstream Zephyr SMP sample: samples/subsys/mgmt/mcumgr/smp_svr in your pinned checkout.
