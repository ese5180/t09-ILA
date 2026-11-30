# Run the LabLens demo on Amy’s Mac

The demo starts with the signed LabLens firmware already flashed, a working FAT32 microSD inserted with `oido_v2b.tnm` at its root, and the trained YOLO weights on the Mac. The ESP32 captures audio/video and transcribes on-device after recording. The Mac runs YOLO during recording and aligns detections to speech after the transcript arrives.

## 1. Start the updated dashboard (Mac Terminal, tab A)

Connect the Mac to the iPhone hotspot. On the phone, enable Allow Others to Join and Maximize Compatibility. If the old receiver is running, finish the recording and wait for the transcript upload before pressing **Ctrl+C in its terminal**. Restarting clears the live view; received files remain in history. Run only one receiver.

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

## 3. Perform one recording

1. Point the ESP32 camera at a well-lit bench. In the dashboard’s optional protocol field, enter “Show the glass rod, move it left, then put it down.”
2. Press the external recording button once. Check that the LED lights, the serial console says **live preview active**, and waving in front of the lens changes the browser image. Preview uses UDP 8081, separate from the HTTP connection checked by wifi_test.
3. Hold the object in view for a few seconds, move it slowly, and narrate for 15–20 seconds. Look for a label, detector score, and timestamp. A label can be wrong; show the image alongside it.
4. Press the button once to stop. Leave the board and receiver running. Watch for **Camera saved**, **transcription complete**, and **Wi-Fi uploaded** for the matching TXT. The transcript panel should show recognized speech and counts of object detections within each time window. Repeated detections can be the same object across frames.
5. Open **Recording history ↗** or http://127.0.0.1:8080/history to read uploaded transcripts and download received media. The page lists laptop copies. In the current edge transcription mode WAV stays on SD. An AVI can also remain on SD if its upload failed.

## 4. Optional GPT summary

The receiver reads OPENAI_API_KEY from the shell where it starts. If needed, run these commands one at a time in tab A **before launching the receiver**, pasting the key at the hidden prompt:

```zsh
read -rs 'OPENAI_API_KEY?Paste API key and press Return: '
export OPENAI_API_KEY
```

After the transcript appears, click **Generate GPT summary**. This sends transcript, CV observations, and optional protocol text to the API. If it reports credit_balance_exhausted, continue demonstrating the local timeline and history. Neither needs API credits.

## 5. Recover evidence and finish

At **uart:~$**, use these commands to inspect SD files and retry pending uploads. Replace the sample session number with the one shown during recording.

```text
sd_ls /SD:/SESSIONS
sd_cat /SD:/SESSIONS/S0000005.TXT
sd_upload_pending
```

A successful TXT upload followed by an AVI error still delivers the transcript. Laptop transcripts and uploaded videos are under `lablens/output/transcripts/wifi/<device-id>/`. Timestamped CV events and merged timelines are under `lablens/output/cv/live/`.

Wait for **processing finished** before unplugging. Quit miniterm with **Ctrl+]** and stop the laptop receiver with **Ctrl+C**. For the separate Memfault heartbeat, reboot reason, and coredump checkoffs, use the **Memfault** section of [README.rst](lablens/README.rst); a successful camera demo alone does not verify those checkoffs.
