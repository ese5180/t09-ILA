LabLens signed BLE firmware
==========================

Build on feature/microphone with the installed Zephyr workspace and Memfault SDK.
Run these commands from the repository root in PowerShell::

    $env:ZEPHYR_BASE = "$HOME/zephyrproject/zephyr"
    $env:ZEPHYR_SDK_INSTALL_DIR = "$HOME/zephyr-sdk-1.0.1"
    $env:PATH = "$HOME/zephyrproject/.venv/Scripts;$env:PATH"
    west build --sysbuild -b xiao_esp32s3/esp32s3/procpu/sense -d build/lablens lablens
    west flash -d build/lablens --esp-device COM21

Flash programs MCUboot and the application.
The signing key at .keys/lablens-signing.pem is reused. Back it up privately.
A fresh device can use a newly generated key with the upstream imgtool command::

    python "$env:ZEPHYR_BASE/../bootloader/mcuboot/scripts/imgtool.py" keygen -k lablens/.keys/lablens-signing.pem -t ecdsa-p256

Create .keys first if needed. Preserve the existing key for installed devices.

Configuration
-------------

Edit application settings and CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION in prj.conf.
sysbuild.conf selects MCUboot, ECDSA-P256 signing and swap-with-revert.
sysbuild/mcuboot.conf configures the separately compiled bootloader, including
signature validation and serial recovery. 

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
Memfault shell.

    memfault upload-mcu-symbols --software-type zephyr-fw --software-version 2.0.0+0 build/lablens/lablens/zephyr/zephyr.elf
    memfault console --device-serial 1cdbd45c60d8 --port COM21

Use the Memfault shell help to inspect commands, export collected chunks and
trigger a controlled test fault. Confirm the reboot reason, heartbeat and decoded
coredump in the cloud using symbols from the exact running build.

The remaining tools/releases.py implements release publication and version-based
lookup/download, SHA-256 checking and signature verification. It supports the
required OTA management feature. It has no build or flash wrapper::

    python lablens/tools/releases.py upload build/lablens/lablens/zephyr/zephyr.signed.bin
    python lablens/tools/releases.py fetch 1cdbd45c60d8 1.0.0+0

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



Continuous edge transcription (2.1.0)
------------------------------------

Requires XIAO ESP32-S3 Sense with 8 MB PSRAM and a FAT32 microSD card.
Insert the card in the board. After flashing, close Serial Monitor and transfer
through USB from the repository root (no card reader required)::

    C:/Users/Lori/zephyrproject/.venv/Scripts/python.exe lablens/tools/upload_model.py --port COM21 lablens/models/oido_v2b.tnm

The uploader verifies the source SHA-256 and the firmware reads back the SD file
and checks its size and CRC before publishing it. Reset after completion.
An interrupted upload can be restarted. The card is never automatically formatted.
The firmware reads the model from the card; transcripts appear on USB.
Audio is sampled during started sessions but is not saved to disk.
No network service is used for inference.

Build and flash from the repo root after the environment setup above::

    west build --sysbuild -b xiao_esp32s3/esp32s3/procpu/sense -d build/lablens-oido lablens
    west flash -d build/lablens-oido --esp-device COM21

Close the serial monitor before flashing. Open it at 115200 baud afterwards.
Run oido_status and wait for idle, then enter oido_start.
Remain quiet for a second, then speak English. Look for 'Partial:' while speaking
and 'Transcript:' after about 0.8 seconds of silence. A continuous utterance is
split at 5 seconds. The microphone remains active between utterances.

The engine uses variant B, greedy CTC decoding, and the ESP32-S3 SIMD kernels.
The optional language model is omitted to fit memory alongside BLE and Memfault.
Hot buffers prefer 64 KiB internal SRAM; remaining buffers use PSRAM.
CRC and size checks reject an incomplete or different model file.
A missing card/model leaves firmware management running and reports an error.
Reset after inserting the correct card. Buffer overflow or capture failure stops
transcription explicitly; sustained real-time throughput requires board testing.

The USB shell uses interrupt-driven input so it handles interrupts left enabled
by MCUboot serial recovery. A signed v2.0.0 build with this change was flashed
and responded to shell and Memfault commands without the previous resets.
The shell stack is increased to 4 KiB for the transcription build.

Engine source and model provenance are recorded in vendor/oido/README.rst and
models/README.rst. The existing MCUboot/FOTA partitions are unchanged.

Oido build validation: application and MCUboot sysbuild passed on November 27,
2026; imgtool verified the signed 2.1.0+0 image. On-board transcription,
real-time throughput and serial-input stability remain unverified.


Controlled transcription sessions
---------------------------------
The microphone stays off after boot. Close other serial monitors and run::

    C:/Users/Lori/zephyrproject/.venv/Scripts/python.exe lablens/tools/oido_terminal.py --port COM21

Enter oido_status and wait for idle, then oido_start. Speak after one second.
Enter oido_stop to stop capture and finish queued speech. Wait for the Saved
message before starting another session or entering quit. Final transcripts are
saved to lablens/output/transcripts with timestamped filenames. Partial text
is displayed but not duplicated in the saved transcript. Interrupted sessions
are marked incomplete. No raw audio is saved. Commands also work in Serial
Monitor, but PC files are saved only when this terminal program is running.

Session button and recording LED (v2.1.2)
----------------------------------------
Disconnect power before wiring the XIAO ESP32-S3 Sense:

* Momentary normally-open button: D0 / GPIO1 to GND. The internal pull-up
  is enabled; no external pull resistor is required. On a four-leg tactile
  switch use contacts that are disconnected until pressed, not an internally
  joined pair. Check continuity if unsure.
* External LED: D1 / GPIO2 -> 330 ohm resistor -> LED anode (long leg).
  Connect the cathode (short leg / flat side) to GND. GPIO uses 3.3 V logic;
  do not connect these pins to 5 V.

Wait for oido_status to report idle. Each press toggles a session; holding
is ignored and contacts are debounced for 40 ms. The LED is on only while
microphone capture is running, including its one-second warmup. It switches
off when capture stops, although queued transcription may still be finishing.
Presses during loading or transcript finalization are ignored. Terminal start
and stop commands remain available. Keep oido_terminal.py running to save
button-triggered sessions into output/transcripts on the PC.

D0 and D1 avoid the camera, microphone, and SD pins in this board configuration.
Use the external LED, not the onboard GPIO21 LED shared with SD chip select.
Upload build/lablens-oido/lablens/zephyr/zephyr.signed.bin over BLE FOTA and
confirm version 2.1.2+0 before the next reset. Physical switch/LED operation
requires testing with the components connected.

Versioned FOTA images
---------------------
Every normal west build exports the signed application to
lablens/images/<CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION>.signed.bin, for example
lablens/images/2.1.2+0.signed.bin. Change the version in prj.conf before building
a new release. Rebuilding the same version replaces that version's image;
other versions remain. Use these files for BLE FOTA. Zephyr retains its normal
build-directory image for west flash and other tooling. No manual copy is needed.

Standalone button control (v2.1.3)
---------------------------------
The MCU initializes the button and recording worker at boot, independently of
Bluetooth and the PC terminal. Once the model is ready, D0 toggles capture.
USB prints Button: START requested / Button: STOP requested, followed by
Microphone: recording started / Microphone: recording stopped. A press while
loading or finalizing reports Button: not ready with the current state.
Closing oido_terminal.py no longer stops recording. Use the physical button or
explicit oido_stop command. A connected serial monitor only displays messages;
the Python terminal is needed only for an additional PC copy. Firmware v2.1.4
also saves every session on the SD card without a connected logger.

Automatic SD transcripts (v2.1.4)
---------------------------------
Each button- or shell-started session creates /SD:/SESSIONS/S0000001.TXT,
then the next unused numbered filename. Existing sessions are never truncated.
Names use FAT 8.3 format so no long-filename support is needed. Files contain
the firmware version, start uptime (not wall-clock time), final transcript
segments, and END: ok or END: capture_error. Missing END means incomplete.
Each final segment is synced to the card. Sudden power loss may still lose
pending speech or damage the filesystem; wait for SD saved before removing power.

The microphone will not start if the session file cannot be created. A later
write/sync failure stops capture and reports storage_error. The SD remains
unformatted and no existing files are deleted. Only text, not raw audio, is saved.

After installing and confirming the new FOTA image, use any USB serial monitor::

    sd_ls
    sd_ls /SD:/SESSIONS
    sd_cat /SD:/SESSIONS/S0000001.TXT

sd_ls lists names and byte sizes (default: card root). sd_cat displays a session
text file. Finish the session before browsing; reads are rejected while saving.
This does not expose the card as a Windows drive. You can copy displayed text,
or power down and use an SD reader if available. The existing oido_terminal.py
still saves a second copy under lablens/output/transcripts when it is running.

FOTA payload: lablens/images/2.1.4+0.signed.bin. This change is built separately
in build/lablens-sd-sessions to avoid the earlier incomplete build directory.

Session timing and clearing saved text (v2.1.5)
---------------------------------------------
Each final transcript line has [start_seconds.milliseconds - end_seconds.milliseconds s]
relative to the start of the saved session. Timing uses the captured audio sample
position, including the one-second microphone warmup, rather than when slow
inference finishes. Ranges describe segments and may include pre-roll and trailing
silence; they are not word-level forced alignment or wall-clock dates.
The SD footer contains Session elapsed in milliseconds through finalization,
and the serial OIDO_SESSION_END marker includes elapsed_ms. PC copies retain
these timestamped transcript lines and the completion marker.

To permanently clear generated session transcripts after stopping recording::

    sd_clear_sessions CONFIRM

This only removes S0000001.TXT-style files directly in /SD:/SESSIONS. It does
not remove subdirectories, unrelated filenames, or oido_v2b.tnm. Active sessions
block clearing. After a successful clear, numbering restarts at 1. The command
reports the count deleted and any error; deletion is irreversible.
