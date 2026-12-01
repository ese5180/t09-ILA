LabLens signed BLE firmware
==========================

Build the current LabLens source with the installed Zephyr workspace and Memfault SDK.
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

For the current Mac workflow, follow `DEMO.md <../DEMO.md>`_. Firmware builds,
trained CV weights, recordings and private keys are local artifacts; a Git
checkout alone does not contain all of them.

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

Busy indicator, upload pause button and recording duration
--------------------------------------------------------
With power disconnected, wire D3 / GPIO4 through a 330 ohm resistor to a second
LED's anode; connect its cathode to GND. Add a normally-open momentary button
between D4 / GPIO5 and GND (internal pull-up, no external resistor required).
D2 / GPIO3 is deliberately left unused because it is a strapping pin. Header
I2C0 is disabled to free D4; the camera still uses I2C1.

* Both LEDs off: idle and ready to record.
* D1 on: recording. Press D0 again to stop.
* D3 on: starting, finalizing SD files, transcribing, or uploading. Wait until
  it goes off before starting another recording. It also indicates startup faults
  that prevent recording; use ``oido_status`` to identify the state.
* Press D4 once to pause automatic file uploads. If an upload is active, it
  cancels at a safe checkpoint, closes the files/sockets and returns to idle.
  Wait for D3 to turn off before pressing D0. Pausing does not abort capture
  or transcription; those must finish first.
* While paused, new sessions still save to SD and transcribe in edge mode, but
  skip automatic file uploads. Press D4 again to enable uploads and retry the
  backlog when idle. Uploads start enabled after reboot.

Serial equivalents are ``upload_pause`` and ``upload_resume``.
``sd_upload_pending`` also enables uploads and schedules a retry on the session
worker without blocking the UART shell. ``oido_status`` shows the upload mode.
An interrupted file retains its SD original and is retried from the beginning;
only successful acknowledged uploads receive a receipt. Live UDP preview is
separate from file uploads and can still operate during recording. UART prints
``Upload: START`` and ``Upload: END`` with the result code; zero means success.

GPIO self-test while idle::

    oido_status
    wiring_test

The serial console prints each GPIO's initialization result, debounced press and
release, LED commands and Oido state transitions. The wiring test lights D1 and
D3 individually for 1.5 seconds each, then waits up to 20 seconds for a full
press/release of both buttons. Button actions are suppressed during the test;
it returns to idle without changing the upload mode. Observe the LEDs yourself
because GPIO output commands do not prove that the physical LEDs are lighting.
The upload log also shows file size, acknowledged AVI bytes/percentage (at most
about every two seconds, plus completion), pause/cleanup and receipt-scan results.
Oido reports a transcription heartbeat every three seconds, including model
loading/initialization, audio scanned versus total, decoded segment count, and
whether speech inference is active. This is scanned-audio progress rather than
an ETA or completion percentage; final decoding can continue after 100 percent.
``oido_status`` also reports the current transcription progress.
See DEMO.md for the full end-to-end test sequence.

The live dashboard receives best-effort device-state heartbeats every two
seconds and on state/pause changes, independent of JPEG preview. It uses the
existing UDP 8081 receiver and upload token, and the same preview worker stack;
it never waits for a status acknowledgement or attempts to reconnect Wi-Fi.
The dashboard marks status stale after eight seconds without an update.
Restart the laptop live demo after flashing the updated firmware.

There is no 20-second session timer. Camera progress prints every ten seconds;
increasing frame/byte counts mean SD capture continues even if preview freezes.
Preview send failures now print their error and back off for two seconds to
reduce Wi-Fi pressure. A stalled camera reports how long it has waited for a
frame. Capture errors and button STOP messages identify other stop causes.
Live preview uses a separate worker and one 115,200-byte PSRAM frame slot;
busy previews are skipped rather than holding camera DMA buffers during Wi-Fi
sends. Packets are paced five milliseconds apart. The slot is freed before
offline transcription, leaving that memory available to Oido.
The worker uses a 3 KiB internal-RAM stack. Oido's optional fast allocation pool
is 44 KiB; allocations that do not fit there fall back to PSRAM.

Duration depends on free SD space and the measured MJPEG bitrate, not storing
the whole session in PSRAM. The receiver currently accepts AVI files up to
1 GiB. Divide that size by AVI bytes per second to estimate the transferable
duration; leave room for WAV audio (32,000 bytes/second at 16 kHz mono).
FAT32 and the current RIFF format also require individual files below 4 GiB.
These are size ceilings, not verified continuous-recording endurance limits.
Automatic file splitting is not implemented. Smaller frames or a lower camera
FPS reduce storage and upload time. Completed-file uploads happen after capture
and transcription; speeding those uploads reduces turnaround time, not capture
memory use. Current 4 KiB HTTP chunks intentionally bound TCP buffering on the
MCU; raising them needs on-device testing under network pressure.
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

Microphone power comparison (normal and low-power images)
--------------------------------------------------------

``CONFIG_LABLENS_MIC_LOW_POWER`` in Kconfig selects the microphone capture
rate. Normal (n) captures 16 kHz PCM at a nominal 1.024 MHz PDM clock; low
power (y) captures 8 kHz PCM at a nominal 512 kHz PDM clock. Each still
captures 20 ms per DMA block. The WAV header records its actual sample rate,
and the low-power image expands samples to 16 kHz for Oido after capture.
The camera, Wi-Fi, LED and transcription settings are unchanged. The audio
bandwidth is lower in the low-power image; validate speech recognition.

Amy's two signed comparison builds are exported to these separate directories::

    lablens/output/firmware/mic-normal/2.3.1+0.signed.bin
    lablens/output/firmware/mic-low-power/2.3.1+0.signed.bin

The low-power build uses ``lablens/config/mic-low-power.conf`` as an extra
Kconfig fragment. To reproduce both signed images from a new checkout on Amy's
Mac, activate the Zephyr environment and build into distinct directories::

    source ~/zephyrproject/.venv/bin/activate
    export ZEPHYR_BASE=~/zephyrproject/zephyr
    west build --sysbuild -b xiao_esp32s3/esp32s3/procpu/sense -d build/lablens-mic-normal lablens -- -DLABLENS_SIGNING_KEY="$PWD/lablens/.keys/amy-signing.pem"
    west build --sysbuild -b xiao_esp32s3/esp32s3/procpu/sense -d build/lablens-mic-low-power lablens -- -DLABLENS_SIGNING_KEY="$PWD/lablens/.keys/amy-signing.pem" -Dlablens_EXTRA_CONF_FILE="$PWD/lablens/config/mic-low-power.conf"

Use the existing signing key corresponding to your board's MCUboot, substituting
its private path if different. Do not generate a replacement key for a board
already provisioned with a different one. Each build contains its own
``lablens/zephyr/zephyr.signed.bin`` under the selected build directory; use those
distinct files rather than a shared default export directory that may overwrite
an equal-version image. Both comparison images have the same version
``2.3.1+0``; the separate directory names identify the mode. Both built and
passed signature verification on November 30, 2026. Only the microphone flag
and derived sample rate differ in the resulting application configurations.

Flash the application-only domain from the repository root
with the correct serial device, one image at a time::

    west flash -d build/lablens-mic-normal --domain lablens --no-rebuild --esp-device /dev/cu.usbmodem1101 --reset-type watchdog-reset
    west flash -d build/lablens-mic-low-power --domain lablens --no-rebuild --esp-device /dev/cu.usbmodem1101 --reset-type watchdog-reset

For each image, connect the logic analyzer ground to board GND and probe
PDM CLK (GPIO42) on the Sense expansion board using a suitable accessible
test point. Optionally probe PDM DATA (GPIO41) and the recording LED on D1
(GPIO2). Use a 3.3 V-compatible analyzer with at least 10 MS/s. With the SD
card inserted, run ``oido_status`` to verify the selected clock, then start a
session using ``oido_start`` or the button. Capture the steady recording
portion (not Wi-Fi upload or post-capture transcription); stop with
``oido_stop`` or the button. Compare clock periods, expected approximately
0.977 us and 1.953 us, respectively. Use a power profiler such as the PPK2
to measure mean current over equal recording windows with identical power
supply, camera scene, Wi-Fi state and LED setup. A logic analyzer verifies
frequency, not current or energy. The lower clock is a proposed power-saving
configuration; the actual current difference must be measured on hardware.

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

DMA capacity fix (v2.3.1)
------------------------
The camera's 4095-byte blocks are split again by GDMA at 4092 bytes. Each
115200-byte frame needs 57 descriptors, so the configured limit is now 64.
Oido's internal fast heap is 48 KiB to leave room for the larger descriptor
arrays; remaining model allocations use PSRAM after recording stops.
The current signed image is images/2.3.1+0.signed.bin.

Record first, transcribe afterward (v2.3.0)
-----------------------------------------
With CONFIG_LABLENS_EDGE_PROCESSING=y, the button starts WAV audio and AVI video
recording to SD. Oido is not loaded during capture. STOP turns off the microphone
and recording LED, closes both files, and releases the camera/audio buffers.
The device then loads Oido, reads the WAV in small blocks, and writes a sibling
TXT with the same session number. Timestamps refer to the captured audio; the
session duration excludes transcription and upload time. The first second of
microphone warmup is kept in WAV but skipped for recognition.

All Oido allocations are released after transcription, including on allocation
failure. Wi-Fi uploads the TXT and AVI; WAV stays on SD as a recovery copy.
Incomplete transcripts are not uploaded. Upload failures retry at the next
session end or with sd_upload_pending. A reset during processing preserves the
raw media, but unfinished transcription is not automatically resumed at boot.

While processing, button START is rejected; oido_status shows loading,
transcribing saved audio, or uploading. Wait for "processing finished" before
starting again. No oido_terminal.py is required; keep transcript_receiver.py
running on the Windows computer to receive the files.

Build with the commands below. The current signed image is
images/2.3.0+0.signed.bin. Validate two consecutive sessions: each should save
WAV/AVI, transcribe, report allocated=0, and upload TXT/AVI. Confirm playback,
timestamp accuracy and microphone continuity on the physical board.

OV3660 camera support (v2.2.2)
----------------------------
The fitted sensor is OV3660, not the board definition's legacy OV2640.
app.overlay disables OV2640 and selects OV3660 at I2C address 0x3c with
16 MHz XCLK. The local Zephyr adapter uses Espressif's sensor register driver
(source revision and licenses are in vendor/ov3660/README.rst).

Build and flash from the repository root, with Serial Monitor stopped::

    west build --sysbuild -b xiao_esp32s3/esp32s3/procpu/sense -d build/lablens-camera lablens
    west flash -d build/lablens-camera --domain lablens --no-rebuild --esp-device COM21 --reset-type watchdog-reset

The signed update is exported as images/2.2.2+0.signed.bin. On reset, expect
``OV3660: detected ID 0x3660; initialization result=0``. Start a session with
the button: expect ``Camera ready`` and ``Camera: recording``. Stop it: expect
``Camera saved`` with a nonzero frame count. ``sd_ls /SD:/SESSIONS`` should
show the session's .AVI alongside its transcript/audio. Check that the saved
video plays and that a second recording also succeeds. Build verification
does not replace this physical camera and simultaneous-audio test.

I2C failures report the register-read errors; mismatched sensors report their
chip ID. PSRAM buffer failures are reported separately at session start.

iPhone hotspot uploads to Windows (v2.2.0)
------------------------------------------
On iPhone: Settings -> Personal Hotspot -> Allow Others to Join. Enable Maximize
Compatibility where available (2.4 GHz / WPA2). Connect the Windows computer to
that hotspot. Keep the phone nearby and the receiver computer awake.

Run the receiver from the repository root and leave its terminal open::

    C:/Users/Lori/zephyrproject/.venv/Scripts/python.exe lablens/tools/transcript_receiver.py

It stores a generated token privately in .keys/wifi-upload-token.txt and prints
a wifi_setup command template. Find the computer's Wi-Fi adapter IPv4 with
ipconfig. Use that address, not localhost and not the iPhone gateway address.
If Windows Firewall prompts, permit Python on the hotspot's network profile.
From another device on the hotspot, test http://172.20.10.2:8080/health. If that
fails, resolve firewall/client isolation before testing uploads. This is local
HTTP with a token, intended for your trusted hotspot, not an Internet service.

Install lablens/images/2.2.0+0.signed.bin and confirm it. In Serial Monitor::

    wifi_setup "YOUR_HOTSPOT_SSID" "YOUR_HOTSPOT_PASSWORD" PC_HOTSPOT_IP RECEIVER_TOKEN
    wifi_test

These settings persist on the MCU; they are not compiled into source. The shell
command contains your hotspot password; don't share its screenshot or logs.
After changing hotspots, restart the board. Changing only the receiver IP/token
does not require rebuilding. Keep receiver port 8080 (firmware uses that port).

After stop, the MCU finishes transcript text and closes the SD session, then
connects to Wi-Fi and uploads completed pending files. Acknowledged uploads
leave .OK receipt files next to the SD text. The SD copy is kept. Upload failures
stay pending across reboot and retry at the next session end or explicitly::

    sd_upload_pending

Expect Wi-Fi uploaded on the MCU and Saved on the receiver. PC files are under
lablens/output/transcripts/wifi/<device-id>/ with a content-hash suffix, so retries
do not duplicate the same text and reused SD filenames do not overwrite older
sessions. A deleted PC file is not automatically re-uploaded if its SD receipt
still exists. Clearing SD sessions also removes their receipt files.

While the MCU finishes post-session upload attempts it cannot start another
session; oido_status reports uploading. Wi-Fi uploads use bounded buffers and
the audio queue is reduced from eight to four seconds to free PSRAM.
The receiver accepts completed UTF-8 sessions up to 1 MiB; larger files stay on SD.

Build and flash the Wi-Fi variant::

    west build --sysbuild -b xiao_esp32s3/esp32s3/procpu/sense -d build/lablens-wifi lablens
    west flash -d build/lablens-wifi --domain lablens --no-rebuild --esp-device COM21

Use the default RTS reset. ``--reset-type watchdog-reset`` reboots the chip while
esptool still holds the USB serial port, so it reports an error even though the
image was written and verified. If the board stays in download mode, press RESET.

Check the connection without recording (v2.2.0)
------------------------------------------------
Run ``wifi_test`` after ``wifi_setup``. It reports four steps: saved settings,
hotspot join and board IP, receiver ``/health``, and token check (``/auth``).
The first failing step names the likely fix. ``wifi_setup`` echoes the SSID,
receiver IP and the token's length and last four characters for comparison.
The shell thread runs at priority 9 so Oido's model load and inference do not
starve serial input; pasted commands previously lost characters.

Raw audio instead of edge transcription
---------------------------------------
``CONFIG_LABLENS_EDGE_PROCESSING`` in prj.conf selects the session mode
(set to ``y`` in the current prj.conf). With ``y``, WAV audio is retained on SD,
Oido transcribes on the device after recording, and TXT and AVI upload. With
``n``, the model is not loaded; ``oido_start``/``oido_stop`` and the button
record 16-bit mono audio to ``/SD:/SESSIONS/S*.WAV`` and upload the WAV. The
normal microphone rate is 16 kHz (about 1.92 MB per minute); the low-power
configuration records 8 kHz (about 0.96 MB per minute). The WAV header sizes
are written at stop, so only cleanly
closed recordings upload. Both kinds share numbering, receipts, ``sd_upload_pending``
and ``sd_clear_sessions``. The receiver streams WAVs up to 512 MiB to
``output/transcripts/wifi/<device-id>/S*-<hash>.wav``. Rebuild after changing the
flag. Upload time grows with recording length; physical throughput is untested.

Session video (feature/camera)
------------------------------
With ``CONFIG_LABLENS_CAMERA=y`` (default), every session also records the XIAO
Sense OV3660 camera. Video starts and stops with the microphone (button or
``oido_start``/``oido_stop``) and is saved as ``/SD:/SESSIONS/S*.AVI`` (MJPEG,
320x240, ``CONFIG_LABLENS_CAMERA_FPS`` = 10). Expect roughly 4-6 MB per minute;
``CONFIG_LABLENS_CAMERA_JPEG_QS`` trades size for quality (higher = smaller).

The AVI's RIFF size is written when the session stops, so an interrupted video
is never uploaded. After the session, the transcript (or WAV) and the AVI upload
like other sessions; the video's receipt is ``S*.VOK``. The receiver validates the
AVI, appends the ``idx1`` index players use for seeking, and saves
``output/transcripts/wifi/<device-id>/S*-<hash>.avi``.

Video upload reliability and test observations (November 30, 2026)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

AVI uploads now use 4 KiB HTTP Content-Range requests and acknowledge each
chunk separately. The firmware sends each body in 512-byte pieces and limits
the video socket's queued TCP payload to 512 bytes. The TX pool has 24
128-byte fragments and 10 packet slots; the firmware retains four network
contexts. The receiver stages incomplete chunks in ``S*.avi.part`` and only
publishes a playable AVI after header/frame validation and indexing. The
dashboard's Recording history shows progress in received/total bytes. It
adds a download link after completion, and shows waiting after 15 seconds of
no new chunks. Progress is in memory and disappears when the receiver restarts.

The Nov. 30 physical test confirmed nine nonzero-size AVI files on SD that
persisted after reconnection. Three videos were uploaded successfully after
the networking changes. Observed transfer rate was around 7 KiB/s; a 1.4 MiB
recording can take several minutes. A later transfer failed at 507904 of
1443684 bytes with -2 during connection establishment. Exhaustion of the
four Zephyr network contexts is a possible cause; it has not been confirmed.
These observations establish partial success, not reliable fleet throughput.

TXT uploads run before video uploads. A successful TXT upload is acknowledged
by ``.OK`` and a successful AVI upload by ``.VOK``. Both SD originals remain.
The firmware skips acknowledged files and retries pending completed sessions
at the next session end, or on ``sd_upload_pending`` when idle. A retry of an
interrupted AVI starts from the beginning: automatic reconnect/resume has not
yet been implemented. Use the troubleshooting table in `DEMO.md <../DEMO.md>`_
for the observed error codes and recovery steps. Do not delete SD originals
to resolve an upload problem.

Laptop-side CV prototype
------------------------
The firmware records video and can stream a low-rate live preview; it does not
run a trained CV model. Ultralytics YOLO runs on the laptop, so no CV model file
is needed on the ESP32 or microSD card. Completed AVI analysis remains available
for later review.

Dataset source and scope
~~~~~~~~~~~~~~~~~~~~~~~~
ChemEq25 is a research dataset published on Figshare, not data collected by the
LabLens team. Its 4,599 annotated images were collected at three locations in
Bangladesh: Bangladesh Atomic Energy Chemical Lab, the Biochemical Laboratory
of United International University, and the Chemistry Laboratory of Dhaka
Imperial College. The images cover 25 chemistry-apparatus classes and include
bounding-box annotations. The copy used here is the YOLO-format
``ChemistryLabApparatus-25`` dataset, version 9, exported through Roboflow; the
downloader fetches its archive from the Figshare article. It is distributed
under the Creative Commons Attribution 4.0 (CC BY 4.0) license, so external
reuse should credit the dataset authors and source.

Sources and attribution:

* Dataset: https://doi.org/10.6084/m9.figshare.29110433.v3
* Dataset paper: https://doi.org/10.1038/s41597-025-05952-3
* YOLO export/version 9: https://universe.roboflow.com/dip-project-cktfe/chemistrylabapparatus-25

The 25 labels are Beaker, Buchner_Funnel, Burette_Stands, Calorimeter,
Conical_Flask, Funnel, Glass_Rod, Measuring_Cylinder,
Mechanical_Balance_Scale, Nessler_Reagent_Bottle, Pipette,
Porcelain_Mortar Pestle, Precision_Weight_Scale, Reagent_Bottle,
Round_Bottom_Flask_Borosilicate_Glass_1_Neck,
Round_Bottom_Flask_Borosilicate_Glass_2_Neck,
Round_Bottom_Flask_Borosilicate_Glass_3_Neck, Separating_Funnel,
Spirit_Lamp, TestTube_Holder, Test_Tube, Volumetric_Flask, Volumetric_Pipet,
Wash_Bottle, and Weighing_Bottle.

This dataset gives us an initial equipment detector, not a LabLens action
recognizer. It has no LabLens-specific hand, pickup, pipetting, or protocol-step
labels, and its images may not match our bench, lighting, objects, or XIAO camera
view. Treat test results on our setup as a domain-transfer check; collecting and
annotating images from the actual setup will likely be needed to improve it.

Install the optional computer-side packages and download/unpack the dataset::

    python -m pip install ultralytics opencv-python
    python lablens/tools/download_chemeq25.py

The Figshare download is a RAR archive; on macOS the downloader uses the built-in
``bsdtar`` utility to extract it. It prints the location of ``data.yaml``. Then
fine-tune the nano checkpoint. CPU is the safe default; Apple Silicon users can
try ``--device mps`` if their PyTorch install supports it::

    python lablens/tools/train_cv_model.py --data path/to/chemeq25/data.yaml

The best weights are written under ``lablens/output/cv/training/chemeq25-yolo11n/weights/best.pt``.
To preview detections and track IDs from the laptop's default webcam in real time::

    yolo track model=lablens/output/cv/training/chemeq25-yolo11n/weights/best.pt source=0 show=True

To stop the live preview, press ``q`` while the preview window is focused, or
press ``Ctrl+C`` in the terminal running the command. On macOS, allow camera
access for the terminal app in System Settings > Privacy & Security > Camera.
This live CLI preview displays detections and tracks but does not write the
timestamped event file. For events aligned to Oido, analyze the LabLens AVI and
its matching TXT transcript. Updated firmware records the first saved video
frame's offset from the session start in the transcript header. The analyzer
uses that offset so each CV event's ``timestamp_ms`` shares the transcript's
session-relative clock; ``video_timestamp_ms`` preserves the time relative to
the first video frame for traceability::

    python lablens/tools/cv_analyze_video.py path/to/S0000001-<video-hash>.avi --transcript path/to/S0000001-<transcript-hash>.txt --model lablens/output/cv/training/chemeq25-yolo11n/weights/best.pt

To combine timestamped transcript segments and CV observations into one
chronological JSONL file for later protocol/LLM processing::

    python lablens/tools/cv_merge_timeline.py path/to/S0000001-<transcript-hash>.txt path/to/S0000001-<video-hash>.events.jsonl

The analyzer writes a sibling ``.events.jsonl`` file. Detection and movement
records include a session ID, session-relative and video-relative timestamps,
label, detector confidence, normalized image coordinates, and track ID. The
merge tool checks that the TXT and AVI event files share a session ID and video
offset, then writes a combined timeline. A detector score is not an action
confidence: movement records only say that a tracked object's center moved.
They do not claim that the object was picked up or that pipetting occurred.

For a later action-recognition experiment, add LabLens-specific labeled clips.
Hugging Face's VideoMAE Kinetics model is a video classifier with generic action
labels, not an object detector. For a later on-device experiment, Edge Impulse
is a stronger workflow candidate: it has a
public XIAO ESP32-S3 Sense object-detection deployment and can export a Zephyr
module. Its FOMO detector reports object centroids rather than full-size boxes,
which may suit a fixed bench camera but needs evaluation on the team's footage.
Neither route supplies LabLens-specific labels without training data. The
current firmware's JPEG frames, available RAM, and Zephyr build must be validated
before moving inference back onto the device. Dataset source and attribution are
recorded by the download script; downloaded data and trained weights live under
``lablens/output/cv`` and should not be committed to Git.

Live ESP32 camera and laptop demo
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
For the Mac demo walkthrough, see `Run the LabLens demo <../DEMO.md>`_.

The live path sends authenticated JPEG fragments over UDP port 8081 while the
camera continues saving the normal AVI to the microSD card. The laptop runs YOLO
and serves a local browser UI on port 8080. The displayed detections and
centroid-motion observations use the ESP32 session clock in milliseconds; they
are geometric observations, not confirmed actions. The uploaded transcript is
shown when the session ends and the existing upload completes. AI insights are
generated only after clicking the UI button; the selected transcript, CV events,
and optional protocol text are sent from the laptop to the selected Claude or
OpenAI API.
CV event JSONL and the merged timeline are saved under
``lablens/output/cv/live/``.

Live CV confidence policy
-------------------------
The trained ChemEq25 YOLO11n validation F1-confidence curve peaks at F1 0.97
at confidence 0.541. F1 balances precision and recall, so the live dashboard
uses 0.55 as its confirmation threshold. The training plot is saved under
``lablens/output/cv/training/chemeq25-yolo11n/BoxF1_curve.png``. On the preview
and timestamped event list, green means a qualifying current score, at least
three qualifying observations for the same track and label in the last five
processed frames, and an observed mean of at least 0.55. Yellow means tentative;
red means a score below 0.55 (candidates below 0.25 are filtered by the detector).
Motion uses the weaker of the two endpoint confirmation levels. The displayed
minimum/maximum and mean are summaries of observed detector scores, not a
statistical confidence interval. Only green detection observations count in
transcript windows, and only green CV events are sent to the AI summary; all
events are retained in the local JSONL log. Validate the policy on actual
camera footage before interpreting the validation F1 as deployed performance.

This live preview still requires a working SD card because the current session
start path opens the AVI on SD before it starts camera capture. It also requires
the firmware changes in this branch to be built and flashed. Join the ESP32 and
laptop to the same 2.4 GHz hotspot, run ``wifi_test`` on the board, then start
the host app from the repository root using the Python environment where
``ultralytics`` and ``opencv-python`` are installed. Set ``ANTHROPIC_API_KEY``
before launching to enable summary generation. On macOS (zsh), use a hidden
prompt to enter the key without storing it in shell history::

    read -rs 'ANTHROPIC_API_KEY?Paste Claude API key and press Return: '
    printf '\n'
    export ANTHROPIC_API_KEY

To replace the key, wait for recordings and uploads to finish, stop the
dashboard with Ctrl+C, repeat these commands, and relaunch it in the same
terminal. No firmware rebuild or flash is needed. See the Mac demo walkthrough
for the exact launch command.

Then run the app with the trained weights::

    python lablens/tools/lablens_live_demo.py --provider anthropic --model lablens/output/cv/training/chemeq25-yolo11n/weights/best.pt

Open ``http://127.0.0.1:8080`` on the laptop. The app selects Claude if
``ANTHROPIC_API_KEY`` is set and uses ``claude-sonnet-5-5`` by default. Use
``--model-name`` or ``ANTHROPIC_MODEL`` to choose another Claude model. For
OpenAI, set ``OPENAI_API_KEY`` and use ``--provider openai``; choose its model
with ``--model-name`` or ``OPENAI_MODEL``. The API key stays on the laptop and is never sent to the
ESP32 or browser. To run camera preview without CV while the model is unavailable,
omit ``--model``. Stop the app with ``Ctrl+C``. Keep this terminal open
through recording and post-session transcript upload.

Run ``wifi_setup`` with the laptop's hotspot IPv4 address and the receiver token
as described above, then run ``wifi_test``. The live stream uses the same saved
token and requires its default 32-character generated form. The browser UI only
accepts local-loopback clients; the device's upload endpoint remains
token-authenticated. Allow inbound Python traffic on TCP 8080 and UDP 8081 in
the laptop firewall if prompted. A stopped recording sends a best-effort UDP
stop marker; missed preview packets do not affect the AVI or transcript upload.

Memory: three 115 KB frame buffers (about 0.35 MB) are allocated from PSRAM at the
first session, before deferred Oido transcription. If they don't fit, the board prints
``Camera: insufficient PSRAM ...`` and sessions continue without video; the same
happens if the camera does not respond. Upstream's ESP32 camera interface sizes
buffers from its own format, so the firmware gives it a 240x240 RGB565 size and
sets only the sensor to JPEG; each frame ends at VSYNC and is trimmed at its JPEG
end marker. Camera frame rate, capture-time SD write load, sustained upload
throughput and low-power audio quality require further on-board testing.

Receiver authentication and port ownership
------------------------------------------
Run either tools/lablens_live_demo.py or tools/transcript_receiver.py, not both:
the live demo already includes the HTTP upload receiver on port 8080. Both now
load lablens/.keys/wifi-upload-token.txt through the same helper. The older
repository-root .keys/wifi-upload-token.txt is not used by these programs.
Windows uses exclusive port binding, so a second receiver fails immediately.
Startup and authentication errors report non-secret token fingerprints to help
identify stale processes or mismatched configuration. Restart the selected
server after changing its token file, then run wifi_test on the ESP32.
