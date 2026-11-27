LabLens signed BLE firmware
==========================

Build on feature/microphone with the installed Zephyr workspace and Memfault SDK.
Run these commands from the repository root in PowerShell::

    $env:ZEPHYR_BASE = "$HOME/zephyrproject/zephyr"
    $env:ZEPHYR_SDK_INSTALL_DIR = "$HOME/zephyr-sdk-1.0.1"
    $env:PATH = "$HOME/zephyrproject/.venv/Scripts;$env:PATH"
    west build --sysbuild -b xiao_esp32s3/esp32s3/procpu/sense -d build/lablens lablens
    west flash -d build/lablens --esp-device COM8

Replace COM8 with the board port. Flash programs MCUboot and the application.
The signing key at .keys/lablens-signing.pem is reused. Back it up privately.
A fresh device can use a newly generated key with the upstream imgtool command::

    python "$env:ZEPHYR_BASE/../bootloader/mcuboot/scripts/imgtool.py" keygen -k lablens/.keys/lablens-signing.pem -t ecdsa-p256

Create .keys first if needed. Preserve the existing key for installed devices.

Configuration
-------------

Edit application settings and CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION in prj.conf.
sysbuild.conf selects MCUboot, ECDSA-P256 signing and swap-with-revert.
sysbuild/mcuboot.conf configures the separately compiled bootloader, including
signature validation and serial recovery. These three configuration scopes
cannot be combined into prj.conf. CMake needs no routine editing.

The board's primary and secondary firmware slots reside in its external SPI NOR
flash. app.overlay reserves a separate 128 KiB coredump region at 0x400000.

BLE updates and recovery
------------------------

Build a higher version, then upload build/lablens/lablens/zephyr/zephyr.signed.bin
using an authenticated MCUmgr BLE client. Pair using the passkey printed on USB.
Mark the uploaded image for test, reset, verify the readable firmware version,
and confirm it through MCUmgr. Resetting an unconfirmed test image reverts it.
Check a wrong-key signed image in the same way and verify that it never boots.
A successful local signature check alone does not establish device rejection.

MCUboot waits five seconds after reset for an SMP serial command on the board's
USB serial console. Start the serial client during this window. Recovery also
remains available when no valid application exists. Close other serial readers
before using recovery. Validate this behavior on the physical board.

Memfault
--------

The firmware records coredumps, reset reasons, default Zephyr metrics and a
60-second heartbeat. UsbHostActive detects USB host frames. BrownoutAtBoot
reports the hardware reset flag. These provide limited power-status information;
battery percentage is not measured. The signed version is also the Memfault
software version. Hardware version is mp and software type is zephyr-fw.

Use the official Memfault CLI with your account environment variables to upload
symbols and forward console exports. Read the device serial using the firmware's
Memfault shell. Substitute its value for DEVICE_SERIAL::

    memfault upload-mcu-symbols --software-type zephyr-fw --software-version 2.0.0+0 build/lablens/lablens/zephyr/zephyr.elf
    memfault console --device-serial DEVICE_SERIAL --port COM8

Use the Memfault shell help to inspect commands, export collected chunks and
trigger a controlled test fault. Confirm the reboot reason, heartbeat and decoded
coredump in the cloud using symbols from the exact running build.

The remaining tools/releases.py implements release publication and version-based
lookup/download, SHA-256 checking and signature verification. It supports the
required OTA management feature. It has no build or flash wrapper::

    python lablens/tools/releases.py upload build/lablens/lablens/zephyr/zephyr.signed.bin
    python lablens/tools/releases.py fetch DEVICE_SERIAL 1.0.0+0

Configure MEMFAULT_PROJECT_KEY and the official CLI's account settings privately.
Existing .keys/memfault-local.json settings are supported. Activate the Memfault
CLI environment containing requests and imgtool dependencies for these commands.
Publish/deploy the release in Memfault before lookup. Transfer the verified
download with the BLE client.

See https://docs.memfault.com/docs/mcu/releases-integration-guide and
https://docs.memfault.com/docs/category/forwarding-data-to-memfault.

Hardware validation
-------------------

Retest signed BLE upload, wrong-signature rejection, rollback, serial recovery,
reset diagnostics and cloud forwarding after flashing this simplified build.
Build results alone cannot establish those physical and cloud outcomes.

Validation on November 27, 2026
-------------------------------
The application and MCUboot sysbuild completed successfully with the installed
Zephyr 4.4.99 workspace. imgtool verified version 2.0.0+0 against the existing
project key. Hardware flashing, recovery, BLE update/rejection and cloud upload
were not performed during this cleanup.

