LabLens Team 9: Wireless Demo and Signed BLE FOTA
================================================

This Zephyr project targets **XIAO ESP32-S3 Sense**:
``xiao_esp32s3/esp32s3/procpu/sense``. It sends simulated experiment-step
notifications every three seconds and receives signed firmware updates over BLE.
Camera capture, microphone recording, action recognition, and physical experiment
buttons are not implemented by this wireless milestone.

Build and initial installation
------------------------------

Prerequisites: a Zephyr workspace with its Python virtual environment, CMake,
Ninja, and Zephyr SDK 1.0.1 including the Xtensa ESP32-S3 toolchain. The original
team dependency revisions are in ``west-lock.yml``; the installed Windows
dependency snapshot is in ``west-windows-lock.yml``. For a fresh workspace, use
the chosen file as a local west manifest, run ``west update``, install the requirements
from Zephyr and MCUboot, and run ``west blobs fetch hal_espressif``. Do not
reinitialize or replace an existing teammate workspace.

The diagnostic build also requires the public Memfault SDK. Install the pinned
revision once using the commands in "Coredump collection" below before building.

Windows PowerShell, from the repository root::

   . .\wireless-demo\tools\env.ps1 -Port COM20
   west build --pristine -b xiao_esp32s3/esp32s3/procpu/sense wireless-demo
   west flash

Dot-source ``env.ps1`` once in each new terminal. It selects the workspace Python,
SDK, USB port, and enables sysbuild through an ignored local configuration copy.
It does not change other terminals' west defaults. Set ZEPHYR_BASE and
ZEPHYR_SDK_INSTALL_DIR before sourcing if your installation is elsewhere. Replace
COM20 if Windows assigns a different port. Close serial monitors before flashing.
The ordinary build uses the repository-root ``build`` directory, generates a
private signing key if missing, and builds MCUboot plus the signed application. Set the default release by editing the single line in
``wireless-demo/firmware-version.txt`` (for example, ``1.0.1``) and rebuilding.
MCUboot and Memfault both report ``1.0.1+0``, where 0 is the build number.
``west flash`` installs both images. No eFuses are changed.

To prepare separate baseline and update artifacts, optional helpers are provided::

   .\wireless-demo\tools\demo.ps1 build -Version 1.0.0
   .\wireless-demo\tools\demo.ps1 verify -Version 1.0.0
   .\wireless-demo\tools\demo.ps1 build -Version 2.0.0
   .\wireless-demo\tools\demo.ps1 verify -Version 2.0.0
   .\wireless-demo\tools\demo.ps1 ports

Close serial monitors and replace COM20 with the detected XIAO USB port::

   .\wireless-demo\tools\demo.ps1 flash -Version 1.0.0 -Port COM20
   .\wireless-demo\tools\demo.ps1 monitor -Port COM20

Exit the monitor with Ctrl+]. The helper's flash action uses the selected version's
explicit sysbuild directory. Add
``-Pristine`` to a build only to deliberately regenerate that version's directory.

On macOS/Linux, activate the workspace's .venv, set ZEPHYR_BASE, and use
``python wireless-demo/tools/demo.py ACTION --version 1.0.1``. For flash or monitor,
add ``--port /dev/cu.usbmodem...``. The Python helper selects .venv/Scripts on
Windows and .venv/bin elsewhere. It uses the selected workspace's Python for west.

Signing and output files
------------------------

``keygen`` creates a unique ECDSA-P256 key in ``.keys/lablens-signing.pem`` and
never overwrites an existing key. Keep a private backup. The installed bootloader
and all later updates must trust the same key. Teammates using separate keys must
install their matching bootloader first. Do not commit keys or send them to the
phone. POSIX chmod alone does not establish a private Windows ACL.

Helper builds are in ``build-fota-v1.0.0`` and ``build-fota-v2.0.0``. Verification checks the
signature and writes measured binary lengths and source revisions to ignored
``artifacts/build-vN.json``. Verification also prepares version-specific files, for example:

* ``artifacts/lablens-v2.0.0-signed.bin``: phone update file.
* ``artifacts/lablens-v2.0.0-INVALID-SIGNATURE.bin``: negative test fixture; only the
  signature is altered, leaving the payload and stored hash unchanged.

Builds, artifacts and keys are Git-ignored. Do not use an old notification-only
build or publicly known MCUboot example keys.

Wireless demonstration
-----------------------

1. Open the serial monitor. Scan for **T9-ILA-Demo Device 1** in nRF Connect for
   Mobile, connect, and enter the six-digit passkey printed by the board.
2. Read firmware version as UTF-8 and subscribe to the event characteristic.
   Confirm that new events arrive; connecting alone does not subscribe.
3. Disconnect the scanner app. Transfer the signed v2 binary to phone Files and
   connect using **nRF Connect Device Manager** (MCUmgr, not legacy Nordic DFU).
4. Read image state and confirm the working v1 baseline. Upload v2 using Test Only,
   mark the candidate Test if needed, then reset once. Upload alone is not activation.
5. Reconnect, read active v2, and check event notifications. To keep v2, confirm the
   active image, read back confirmed state, reset, and verify v2 persists.

USB can remain attached for power and logs; v2 must arrive over BLE for the FOTA
checkoff. Do not USB-flash v2 to demonstrate wireless delivery. App labels vary;
the operations are upload, read, test, reset and confirm.

Custom GATT interfaces:

* Service: ``83177c5a-4806-4f5a-aabc-9089812d0001``.
* Event notification: ``83177c5a-4806-4f5a-aabc-9089812d0002``.
* Version read: ``83177c5a-4806-4f5a-aabc-9089812d0003``.

Events contain 16 bytes: sequence LE32 (0-3), uptime-ms LE64 (4-11), type=1
(12), simulated timer source=1 (13), step LE16 (14-15, cycles 1-10). Uptime resets
on reboot; events are not persisted or replayed. A successful notification API
return means queued, not proof of phone receipt. The advertised UUID is MCUmgr;
the custom LabLens service is discovered after connection.

Boot process and requirement answers (3.5.1)
--------------------------------------------

::

   ESP32-S3 ROM -> MCUboot -> verify primary signature/hash -> LabLens
                                  ^
   phone -> authenticated BLE -> running LabLens MCUmgr -> secondary flash slot
                                  |
                         mark TEST and reboot
                                  v
                 MCUboot validates candidate -> swap using move
                                  |
                       run new image provisionally
                         /                       \
             operator checks + CONFIRM      reset without confirmation
                     |                              |
               retain new image                 revert to old image

**Who downloads?** The running application's MCUmgr service receives the image
and writes it to flash. MCUboot validates and activates it after reboot.

**Which wireless protocol, and why?** BLE is already used for product event
notifications and works with a nearby phone without Wi-Fi provisioning. FOTA and
experiment events use separate GATT services. This is not BLE Mesh.

**Where is the image stored?** In the secondary partition of the board's external
SPI NOR flash, not microSD or PSRAM. The XIAO's fitted 8 MiB flash is external to
the SoC; an additional flash breakout is not needed. The board's current layout
uses the first 4 MiB, including these regions:

* MCUboot: offset 0x000000, reserved 64 KiB.
* System: offset 0x010000, reserved 64 KiB.
* Primary application: offset 0x020000, reserved 1,344 KiB.
* Secondary update: offset 0x170000, reserved 1,344 KiB.
* Settings: offset 0x3B0000, reserved 192 KiB.

Other core slots and gaps remain reserved. Headers, signatures, trailers and
swap working space reduce usable image capacity below the nominal slot size.

**How large are the bootloader and application?** Use the measured Windows build
results below and artifacts/build-vN.json. File lengths differ from partition
reservations and RAM usage; ECDSA signature lengths may vary slightly on rebuild.

* MCUboot binary: 53,824 bytes (64 KiB partition).
* Signed diagnostic v1 application: 443,930 bytes (1,344 KiB primary partition).
* Signed diagnostic v2 application: 443,930 bytes (1,344 KiB secondary partition).

**What handles failures?** ECDSA-P256 signatures and image hashes protect integrity
and authenticity. CONFIG_BOOT_VALIDATE_SLOT0 validates the primary at boot.
Swap-using-move and deliberate manual confirmation allow unconfirmed updates to
revert on a later reset. A valid signature does not prove correct application
behavior. No automatic watchdog recovery or version anti-rollback policy is claimed.
Progressive erasure reduces long upload stalls; the application requests a
4-second BLE supervision timeout, subject to negotiation with the phone.

Failure demonstration procedure
-------------------------------

* Rollback: start from confirmed v1, upload v2 as Test Only, boot once and verify
  v2/events, do not confirm, reset again and verify v1 returns.
* Invalid signature: from a stable baseline upload the INVALID-SIGNATURE fixture,
  request test boot and capture MCUboot rejection plus continued valid operation.
  Phone-side rejection alone does not prove bootloader-side rejection.
* Interrupted upload: interrupt BLE before completion, reconnect and verify the
  baseline still runs; retry the full upload. This does not test power loss during
  swapping. Do not claim universal power-loss recovery from a transfer test.
* Confirmed persistence: confirm a healthy active v2, read back state, reset and
  verify the same version and event service remain available.

The firmware intentionally does not auto-confirm. Faulty signed firmware requires
a reset before an unconfirmed rollback; a confirmed bad image cannot use this
pending-test revert. Authenticated BLE management and firmware signing solve
separate problems. Hardware Secure Boot/eFuse provisioning is not part of this
demo; physical bootloader replacement is not prevented by application signing.

Validation and submission
-------------------------

Local Windows validation:

* Both versioned sysbuilds completed, and both signatures verified with the local key.
* The exact default-directory ``west build --pristine -b
  xiao_esp32s3/esp32s3/procpu/sense wireless-demo`` followed by plain ``west flash``
  completed successfully on COM20 after sourcing ``tools/env.ps1``.
* The deliberately altered ECDSA signature failed local imgtool verification.
* USB installation of MCUboot and signed v1 completed with flash hash verification.
  Serial output reports ``Firmware 1.0.0+0 confirmed=1`` and recurring simulated events.
* With the antenna connected, the Windows client paired to the COM21 XIAO,
  received consecutive BLE events, uploaded the signed v2 over the existing
  MCUmgr service, and observed active v2 followed by an unconfirmed rollback.

The handoff reports a successful phone-based v1-to-v2 update on another setup.
That is separate from validation on this Windows machine. Hardware confirmation,
rollback, signature rejection, and interruption results must be recorded as tested,
not inferred from successful compilation. Teaching-team demonstration (3.5.2) and
each teammate's pull/build/flash remain human checkoff steps.

This implementation follows the supplied ``LabLens-Wireless-FOTA-Handoff.md``:
ESP32-S3 Sense hardware, simulated event format, authenticated BLE MCUmgr,
ECDSA-P256 signing, external flash slots, and manual test/confirm behavior.
The private handoff is not copied into the repository. ``prj.conf`` implements
the BLE/image-management side; ``sysbuild.conf`` selects MCUboot and swap using
move; ``sysbuild/mcuboot.conf`` enables primary validation; and
``sysbuild/CMakeLists.txt`` supplies the local key and default firmware version.

References: `MCUboot design <https://docs.mcuboot.com/design.html>`_,
`XIAO schematic <https://files.seeedstudio.com/wiki/SeeedStudio-XIAO-ESP32S3/res/XIAO_ESP32S3_SCH_v1.2.pdf>`_,
and the pinned Zephyr/MCUboot sources in ``west-lock.yml``.

Memfault OTA and device version
-------------------------------

From the repository root in PowerShell, build the signed v2 image and install
the host client. Set MEMFAULT_ORG, MEMFAULT_PROJECT, MEMFAULT_ORG_TOKEN and
MEMFAULT_PROJECT_KEY in the terminal or in .keys/memfault-local.json (ignored).
Use the project upenn-i6aa/nrf-project, hardware mp and software type zephyr-fw::

   . .\wireless-demo\tools\env.ps1
   .\wireless-demo\tools\demo.ps1 build -Version 2.0.0
   .\wireless-demo\tools\demo.ps1 verify -Version 2.0.0
   python -m venv wireless-demo/artifacts/memfault-env
   $mf = ".\wireless-demo\artifacts\memfault-env\Scripts\python.exe"
   & $mf -m pip install memfault-cli==1.12.1
   & $mf wireless-demo/tools/releases.py upload wireless-demo/artifacts/lablens-v2.0.0-signed.bin

In Fleet > Cohorts, assign the demonstration XIAO to a test cohort and target
the uploaded release there. Use its reported serial and running version::

   & $mf wireless-demo/tools/releases.py fetch DEVICE_SERIAL 1.0.0+0

Expect a verified memfault-2.0.0+0.signed.bin. Use this file in the phone BLE
procedure above. Read back 2.0.0+0, confirm it, then repeat the lookup with
2.0.0+0 and expect HTTP 204. The computer performs the HTTPS lookup on behalf
of the BLE device. The signed image header supplies the upload version.

Coredump collection
-------------------

On a new workstation clone the official SDK into the Zephyr workspace and pin
the tested revision (from the repository root after sourcing env.ps1)::

   git clone https://github.com/memfault/memfault-firmware-sdk "$env:ZEPHYR_BASE/../modules/lib/memfault-firmware-sdk"
   git -C "$env:ZEPHYR_BASE/../modules/lib/memfault-firmware-sdk" checkout 65f578b3bc767ffd6cbcb0cc6828992780761b84
   west build --pristine -b xiao_esp32s3/esp32s3/procpu/sense wireless-demo
   west flash
   .\wireless-demo\tools\demo.ps1 monitor -Port COM21

In the board shell, run the following in order. The assert deliberately resets
the board. Wait for the shell again before running the last command::

   mflt get_device_info
   mflt coredump_size
   mflt test assert
   mflt get_core

Success is a stored coredump with nonzero size after reboot. Flash offset
0x400000 reserves 128 KiB outside both MCUboot slots. Upload symbols from the
matching build/wireless-demo/zephyr/zephyr.elf for cloud symbolication.

Reboot reasons
--------------

In the USB shell on the running XIAO::

   mflt test reboot
   mflt get_reboot_reason

Run the second command after reconnecting. Expect the SDK's user-reset reason
after the intentional reset; repeat after 'mflt test assert' to compare its
stored crash reason. Hardware cause and the retained application reason are
separate values. A power cycle can discard RTC-retained software state.

Metrics and USB forwarding
--------------------------

In the XIAO shell run 'mflt get_device_info' and copy its serial and software version exactly. Use that version in the symbols command below.
Close the monitor (Ctrl+]). From the repository root run::

   $mf = ".\wireless-demo\artifacts\memfault-env\Scripts\python.exe"
   & $mf wireless-demo/tools/telemetry.py symbols 1.0.1+0 build/wireless-demo/zephyr/zephyr.elf
   & $mf wireless-demo/tools/telemetry.py console DEVICE_SERIAL COM21

In that console run::

   mflt metrics_dump heartbeat
   mflt test heartbeat
   mflt export

A USB-connected host should produce 'LabLens power: USB host active=1'.
UsbHostActive measures active USB frames and BrownoutAtBoot records the SoC's
undervoltage reset flag. Battery percentage requires a fuel gauge. The SDK also
collects Zephyr CPU and thread stack metrics. Heartbeats run every 60 seconds.
The relay forwards MC chunks using the project key. In Memfault's processing
log look for the device serial, version, heartbeat and reboot/coredump events;
in its metrics inspect UsbHostActive, BrownoutAtBoot and cpu_usage_pct.
For the crash demo upload the ELF for the exact installed image, export after
the crash and open its trace in Issues. A successful HTTP response confirms
receipt; the processing log shows whether Memfault decoded the data.

Observed XIAO demo results (COM21, serial 1cdbd45c60d8)
------------------------------------------------------

* Release management: the cohort "LabLens XIAO demo" returned 2.0.0+0 when
  queried as 1.0.0+0, and HTTP 204 ("latest") when queried as 2.0.0+0.
  The downloaded SHA-256 matched the signed image transferred via the existing
  BLE updater. That image booted on the XIAO. Resetting the unconfirmed trial
  reverted it. For the diagnostic demonstration v2 was then installed over USB
  and reported confirmed=1.
* Coredump: on confirmed v2, 'mflt test assert' rebooted the XIAO and
  'mflt get_core' reported "Has coredump with size: 20196".
* Reboot: 'mflt test reboot' produced hardware code 0x0008 (software reset)
  and stored code 0x0002 (user reset). The assertion produced stored code
  0x8001. The intentional reset and the crash both returned to v2.
* Metrics: 'mflt test heartbeat' printed "LabLens power: USB host active=1".
  The relay uploaded the board's chunks and Memfault recorded a v2 heartbeat.
  'mflt metrics_dump heartbeat' displays the current collection interval;
  fields can be null before collection or immediately after serialization.
* See the project's processing log filtered by device serial. To interpret
  a crash, use the ELF matching the release on the board. The tested v2
  build ID was ae562a2bbac75c80e388138bb57b25db8212ef48.

Automatic firmware version forwarding
-------------------------------------

Close the serial monitor to release COM21. In PowerShell from the repository
root, start the gateway and leave it running while the XIAO is connected::

   .\wireless-demo\artifacts\memfault-env\Scripts\python.exe wireless-demo/tools/heartbeat_relay.py COM21

Every minute the gateway reads the serial and running version from the XIAO
shell and sends them to Memfault's release lookup endpoint. It also requests
queued SDK chunks and posts them to Memfault. Each 60-second
heartbeat carries the software version that the board read from its signed
image configuration. The first poll may be empty after a reboot. Failed posts
are retained under artifacts/pending-heartbeats and retried in order. Stop
with Ctrl+C. For a bounded demonstration, append --cycles 3.

Open the Memfault project processing log, filter by the printed device serial
and ReceivedDataOtaCheckForUpdateEvent, and show successive entries with distinct
timestamps and the board's software version. This version report is readable
independently of the compressed heartbeat metrics. The gateway needs USB, internet
access, and the same project key used by the existing telemetry console.
If the processing log shows SymbolFileMissing, upload the ELF from the exact
installed build using the symbols command above. Two builds with the same
software version can have different build IDs.
