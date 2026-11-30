# Run the LabLens demo on Amy’s Mac

The demo starts with the signed LabLens firmware already flashed, a working FAT32 microSD inserted with `oido_v2b.tnm` at its root, and the trained YOLO weights on the Mac. The ESP32 captures audio/video and transcribes on-device after recording. The Mac runs YOLO during recording and aligns detections to speech after the transcript arrives.

## 0. Before the demo (first-time setup)

- The normal firmware uses `CONFIG_LABLENS_EDGE_PROCESSING=y`, `CONFIG_LABLENS_CAMERA=y`, and `CONFIG_LABLENS_MIC_LOW_POWER=n`. Use the normal microphone image for the full demo and the low-power image for the comparison in section 6.
- Format the microSD as FAT32 if setting up a **new or empty card**. Do not reformat a card containing recordings you need. Copy `lablens/models/oido_v2b.tnm` to the root of the mounted FAT32 volume, safely eject it, and insert it in the powered-off board. After boot, `sd_ls /SD:` should show the model.
- If the laptop Python environment does not exist, create it from the repository root:

  ```zsh
  python3 -m venv .cv-venv
  .cv-venv/bin/python -m pip install ultralytics opencv-python
  ```

- The trained `best.pt` checkpoint and output recordings are not tracked by Git. Obtain the checkpoint privately or follow the **Laptop-side CV prototype** training instructions in [lablens/README.rst](lablens/README.rst). To run camera preview and upload without YOLO, omit `--model` and its path. The optional AI key is covered in section 4.

## 1. Start the updated dashboard (Mac Terminal, tab A)

Connect the Mac to the iPhone hotspot. On the phone, enable Allow Others to Join and Maximize Compatibility. If the old receiver is running, finish the recording and wait for all pending upload attempts to finish before pressing **Ctrl+C in its terminal**. Restarting clears the live view and in-memory progress display; completed files remain in history. Run only one receiver. Keep the Mac awake.

```zsh
cd ~/ESE5180/Final-Venture-Project/t09-ILA
ipconfig getifaddr en0
.cv-venv/bin/python lablens/tools/lablens_live_demo.py --model lablens/output/cv/training/chemeq25-yolo11n/weights/best.pt
```

Keep this tab running. Note the Mac IP from the first command and the receiver token printed by the second. Keep the token private. Open http://127.0.0.1:8080/ in Safari or Chrome. **Recording history ↗** in the header identifies the updated UI. You can view history before connecting the board. If starting the receiver reports “Address already in use”, stop the previous receiver in its own tab and rerun the last command.

## 2. Connect the board (Mac Terminal, tab B)

Plug in the board over USB. Open a second terminal tab with **⌘T**. At the Mac `%` prompt run:

```zsh
~/zephyrproject/.venv/bin/python -m serial.tools.miniterm /dev/cu.usbmodem1101 115200
```

Press Return to see `uart:~$`. If the port changed, run `ls /dev/cu.usbmodem*` in the Mac shell and substitute the current name. If busy, close the other serial monitor first.

At **uart:~$**, enter:

```text
oido_status
wifi_test
```

Expect idle and **4/4 OK**. The saved Wi-Fi settings survive reset. If the hotspot, password, token, or laptop IP changed, enter the following **on the board**, substituting your actual values, then retry:

```text
wifi_setup "AmyPhone" "YOUR_HOTSPOT_PASSWORD" MAC_HOTSPOT_IP RECEIVER_TOKEN
wifi_test
```

If the hotspot itself changed, reset the board after saving and reconnect miniterm. Step 2 checks joining and obtaining an IP. Step 3 checks the receiver on TCP 8080. Step 4 checks the token.

`wifi_test` verifies basic connectivity/authentication, not a sustained video transfer. If immediately retrying an upload after `wifi_test` gives a connection error, wait a few seconds for old TCP connections to close, then try again without another health check.

## 3. Perform one recording

1. Point the ESP32 camera at a well-lit bench. In the dashboard’s optional protocol field, enter “Show the glass rod, move it left, then put it down.”
2. Press the external recording button once. Check that the LED lights, the serial console says **live preview active**, and waving in front of the lens changes the browser image. Preview uses UDP 8081, separate from the HTTP connection checked by wifi_test.
3. Hold the object in view for a few seconds, move it slowly, and narrate for 15–20 seconds. Look for a label, detector score, and timestamp. A label can be wrong; show the image alongside it.
4. Press the button once to stop. Leave the board and receiver running. Watch for **Camera saved** with a nonzero frame count, **transcription complete**, and **Wi-Fi uploaded** for the matching TXT. The transcript panel should show recognized speech and counts of object detections within each time window. Repeated detections can be the same object across frames. Video uploads happen after transcripts and can include older pending sessions.
5. Open **Recording history ↗** or http://127.0.0.1:8080/history to read uploaded transcripts and download received media. The **Video upload progress** panel updates automatically while chunks arrive, shows received bytes and the total, and adds a download link when validation finishes. If data stops arriving and the board reports an error, retry with `sd_upload_pending` after processing finishes. The page lists laptop copies. In the current edge transcription mode WAV stays on SD. An AVI can also remain on SD if its upload failed.

## 4. Optional Claude AI summary

To set or replace the API key, first copy a new key from [Claude Console API keys](https://platform.claude.com/settings/keys). If the dashboard is already running, wait until any recording and uploads finish, then stop it with **Ctrl+C** in tab A. Run these commands in tab A **before relaunching the receiver**, pasting the key at the hidden prompt:

```zsh
read -rs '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'
printf '\n'
export ANTHROPIC_API_KEY
```

$secret = Read-Host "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" -AsSecureString
$env:ANTHROPIC_API_KEY = [System.Net.NetworkCredential]::new("", $secret).Password
Remove-Variable secret
Rerun the dashboard command in step 1 (Claude is automatically selected when `ANTHROPIC_API_KEY` is set, or explicitly add `--provider anthropic`). The exported key lasts for this terminal session only; it is not stored in firmware or the repository. Replacing it does not require rebuilding or flashing the ESP32. For OpenAI, use `OPENAI_API_KEY` and `--provider openai` instead.

After the transcript appears, click **Generate AI summary**. This sends transcript, CV observations, and optional protocol text to the selected API. If the API reports insufficient credits, continue demonstrating the local timeline and history. Neither needs API credits.

## 5. Recover evidence and finish

At **uart:~$**, use these commands to inspect SD files and retry pending uploads. Replace the sample session number with the one shown during recording.

```text
sd_ls /SD:/SESSIONS
sd_cat /SD:/SESSIONS/S0000005.TXT
sd_upload_pending
```

A successful TXT upload followed by an AVI error still delivers the transcript. Laptop transcripts and uploaded videos are under `lablens/output/transcripts/wifi/<device-id>/`. Timestamped CV events and merged timelines are under `lablens/output/cv/live/`.

### Verify video uploads and troubleshoot

The SD directory should have a nonzero-size `S000000N.AVI`, matching `.WAV` and `.TXT` files, and a zero-byte `.OK` transcript receipt after successful text transfer. A separate zero-byte `.VOK` receipt appears after the AVI is acknowledged. The source WAV and AVI are retained on the card even after upload.

The current firmware transfers AVIs sequentially in 4 KiB HTTP chunks with acknowledgments. The dashboard only offers a finished video download once validation succeeds; `.avi.part` files on the Mac are incomplete and should not be played. During the Nov. 30 test, sessions 1–3 uploaded successfully, and the observed transfer rate was roughly 7 KiB/s. At that rate a 0.5 MiB video takes around 1–2 minutes and a 1.4 MiB video around 3–4 minutes, excluding interruptions. These are observations, not a guaranteed rate. A waiting progress bar means no new chunks have arrived for 15 seconds, not necessarily that the board has failed.

| Serial error or symptom | What to check |
| --- | --- |
| `wifi_test` fails at step 2 (`-116`) | Hotspot association or DHCP timed out. Turn on Maximize Compatibility, keep the hotspot settings screen open, check SSID/password and reset the board if needed. |
| Step 3 fails with `-111` | TCP connection refused. Confirm tab A is still running, port 8080 is reachable, and the Mac hotspot IP matches `wifi_setup`. |
| Step 4 fails | Check the receiver's current token; reconfigure if necessary. |
| AVI fails with `-128` or `-116` after `4/4 OK` | Socket disconnected or timed out. Check the receiver log and hotspot, then retry when idle. |
| AVI `connect at offset/total failed (-2)` | Observed during a long upload. Zephyr has only four network contexts; connection exhaustion is a possible cause, not a proven diagnosis. Wait briefly and retry. |
| History shows no AVI but SD has one | The recording was saved locally; upload or validation has not finished. Check the progress bar and serial log. |

If a transfer fails, wait until the board reports **processing finished** (or the shell command returns), then run `sd_upload_pending`. Already acknowledged sessions are skipped. A failed chunked video **restarts from byte zero** on the next attempt; automatic reconnect/resume is not implemented. Do not format the SD card or delete receipts just to retry. If a long upload repeatedly fails, recover the finished AVIs directly from the card: power down after processing finishes, use a card reader, and copy the contents of its `SESSIONS` folder. On the Mac check `ls /Volumes` for the actual mounted volume name; `/SD:/` is the ESP32's filesystem, not a Mac path. A manually copied file is not automatically registered in dashboard history.

Wait for **processing finished** before unplugging. Quit miniterm with **Ctrl+]** and stop the laptop receiver with **Ctrl+C**. For the separate Memfault heartbeat, reboot reason, and coredump checkoffs, use the **Memfault** section of [README.rst](lablens/README.rst); a successful camera demo alone does not verify those checkoffs.

## 6. Microphone power comparison

The two firmware builds differ only in `CONFIG_LABLENS_MIC_LOW_POWER` and the derived PCM sample rate. The normal image uses 16 kHz PCM (1.024 MHz PDM clock); the low-power image uses 8 kHz PCM (512 kHz clock), saves 8 kHz WAV data, and expands samples to 16 kHz for Oido after capture. All other application configuration settings are identical.

Both signed 2.3.1+0 images were built and signature-verified on Nov. 30. They are available locally in `build/lablens-mic-normal/lablens/zephyr/zephyr.signed.bin` and `build/lablens-mic-low-power/lablens/zephyr/zephyr.signed.bin`. Build outputs are not in Git; see the firmware README for rebuild instructions. Do not choose images by version alone: both use the same version number.

Quit miniterm with **Ctrl+]** before flashing. In a Mac terminal with the Zephyr environment activated, flash the normal image first:

```zsh
west flash -d build/lablens-mic-normal --domain lablens --no-rebuild --esp-device /dev/cu.usbmodem1101 --reset-type watchdog-reset
```

Reconnect miniterm, run `oido_status`, and verify `16000 Hz PCM` and `1024000 Hz PDM clock`. Start a recording with `oido_start` (or the button). Probe the microphone clock GPIO42 and board GND using an accessible test point and a 3.3 V-compatible logic analyzer. Set at least 10 MS/s, capture the steady recording portion, and stop with `oido_stop`. Wait until processing finishes.

Repeat with the low-power image:

```zsh
west flash -d build/lablens-mic-low-power --domain lablens --no-rebuild --esp-device /dev/cu.usbmodem1101 --reset-type watchdog-reset
```

Expect `8000 Hz PCM` and `512000 Hz PDM clock`. Compare clock periods of approximately 0.977 µs versus 1.953 µs. For actual power measurements use the PPK2 over equal steady capture intervals with the same supply, camera scene, LED, Wi-Fi state and recording length. Report mean current (and energy if measured); the logic analyzer alone cannot measure current. The clock difference is expected from the configuration; physical frequency, audio quality, and power savings still need on-board verification. Check the resulting WAV sample rate and playback, successful Oido transcription, and video upload in both variants.

Return to the normal image after testing if you want maximum microphone bandwidth for the demo.
