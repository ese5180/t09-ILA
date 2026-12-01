# ESE5180: IoT Venture — LabLens

**Team Number:** 9

**Team Name:** ILA

| Team Member Name | Email Address |
|------------------|---------------|
| Amy Luo | amyluo@engineering.upenn.edu |
| Lori Brown | blor@engineering.upenn.edu |
| Ishani Wadhwa | wadhwai@engineering.upenn.edu |

**GitHub Repository URL:**

https://github.com/ese5180/t09-ILA

## Concept Development

### Description

LabLens helps researchers reconstruct experimental decisions that are easy to lose between bench work and writing up results. Its purpose is to reduce documentation effort and make deviations easier to review when troubleshooting or repeating an experiment.

### Product Function

Researchers performing laboratory experiments need to document what happened, when it happened, and which samples and protocol steps were involved. Our project is an affordable, attachable lab recorder that combines camera observations, spoken notes, and physical step markers into a timestamped experiment record. It uses a Seeed Studio XIAO ESP32-S3 Sense with an ESP32-S3 processor, 8 MB PSRAM, Wi-Fi, BLE 5, and a Sense expansion board containing the camera, digital microphone, and microSD slot.

The proposed system uses local edge processing to identify broad hand and object movements over a few seconds, including hand movement, pipette movement, tube handling, and periods of inactivity. The researcher presses a button to start or stop recording and mark protocol steps; a status LED indicates recording and device status. A nearby computer receives event records over BLE and associates them with experiment, sample, and protocol identifiers. Cloud services transcribe uploaded verbal notes and analyze the timeline against the protocol, with researcher review before observations become confirmed records.

The vision design targets 160 × 160 or 224 × 224 model inputs at a few analyzed frames per second. A lightweight detector would locate relevant objects, while a short history of positions, motion features, and confidence scores would support coarse tracking and action classification over approximately two to three seconds. Recognizing a pipetting-like movement does not establish that liquid was transferred or that a particular volume was dispensed. An unknown state and researcher corrections are part of the intended workflow.


### Target Market & Demographics

#### Who will be using your product?

1. Primary users: Bench researchers, laboratory technicians, and graduate students performing repeated experiments involving pipettes, tubes, and sample handling.
2. Educational users: Students and instructors in teaching laboratories who need to review experimental sequences and improve documentation habits.
3. Administrative users: Lab managers and principal investigators who organize protocols, review experiment records, and manage shared devices and access.

#### Who will be purchasing your product?

1. Primary customers: Academic research laboratories and university departments purchasing equipment for researchers or shared benches.
2. Potential business customers: Biotechnology and other research organizations seeking affordable tools for experiment documentation.
3. Potential secondary customers: Teaching laboratories and shared research facilities.
4. Potential pricing model: One-time hardware purchase with an optional software subscription for transcription, protocol analysis, storage, and device management. Pricing remains subject to BOM and customer validation.

#### Where in the world (or space!) would you deploy your product?

1. Proposed initial deployment: University research and teaching laboratories in the Philadelphia area, followed by other U.S. research settings after pilot validation.
2. The first prototype would attach to a stable bench fixture or stand with a clear view of a small working area. A consistent camera position makes it easier to distinguish object motion from camera motion.
3. A nearby BLE-capable computer collects events and provides the internet connection for cloud processing. The XIAO ESP32-S3 Sense supports Wi-Fi, while this design uses BLE for device-to-computer communication.
4. Wearable mounting is a future option requiring separate testing because researcher movement, occlusion, and changing viewpoints complicate recognition.

#### How large is the market you’re targeting, in US dollars?

These hardware-only estimates use a U.S. market boundary, one device per eligible worker, and an assumed $50 selling price for sizing. Software revenue is excluded.

1. **TAM — $12.20 million.** 243,950 workers (167,760 medical scientists + 76,190 biological technicians) × $50. These May 2024 occupational counts provide a proxy for potential users; actual bench-work eligibility requires validation. [BLS employment data](https://www.bls.gov/news.release/archives/ocwage_04022025.htm)
2. **SAM — $2.44 million.** Assume 20% of that workforce has suitable bench workflows, recording policies, and purchasing access, giving 48,790 users × $50. The 20% eligibility factor is a team planning assumption applied to the same BLS base. [BLS employment data](https://www.bls.gov/news.release/archives/ocwage_04022025.htm)

#### How much of that market do you expect to capture, in US dollars?

**Five-year SOM stretch target — $750,000 in cumulative hardware revenue.** This requires 15,000 devices at the assumed $50 selling price, equivalent to 1,500 laboratory customers purchasing an average of 10 devices. We would begin with Philadelphia pilots and expand nationally through departmental purchases and laboratory-equipment distributors. Customer count, order size, price, and distribution access are planning assumptions.

The U.S. workforce base includes 243,950 medical scientists and biological technicians, so 15,000 devices would represent approximately **6.1% of TAM and 30.7% of our assumed SAM**. Benchling reports having provided free access to more than 200,000 scientists across 7,500+ universities and research institutions since 2012, demonstrating the scale of adoption possible for research-documentation tools. Its international, free-software adoption provides context only; paid hardware conversion still requires pilot purchases and procurement evidence. The $750,000 figure is an ambitious five-year target whose feasibility remains to be validated. [BLS workforce data](https://www.bls.gov/news.release/archives/ocwage_04022025.htm), [Benchling adoption](https://www.benchling.com/academic)


#### What is the proposed materials cost?

**Approximately $35 per USB-powered prototype.** Budget $13.99 for the XIAO ESP32-S3 Sense (camera, microphone, and microSD slot included), $7 for a 32 GB microSDHC card, $1 for the button, $1 for a status LED and resistor, $3 for wiring/connectors, $4 for enclosure material, and $5 for a USB cable/power supply, totaling $34.99. All amounts except the board price are planning allowances. This materials estimate excludes labor, shipping, tax, and software. [Seeed board price](https://www.seeedstudio.com/XIAO-ESP32S3-Sense-p-5639.html)

#### What competitors are already in the space?

Prices are in USD and were checked November 17, 2026.

1. **Benchling Notebook** — Electronic experiment documentation and molecular biology tools. Academic plan costs **$0** for eligible academic users. [Benchling academic plan](https://www.benchling.com/academic)
2. **LabArchives** — Electronic notebooks for organizing and sharing research data. A limited free plan costs **$0**; Professional costs **$330 per academic user/year** or **$575 per corporate user/year**. [LabArchives pricing](https://www.labarchives.com/pricing)
3. **Manual notebooks and standalone recording tools** — Paper records and audio/video recordings provide alternative ways to document experiments. Budget **$10–$25 per paper notebook** as a planning allowance. A **Sony ICD-PX370 voice recorder costs $74.99**; a **GoPro HERO camera launched at $199.99** (historical list price). [Sony price](https://electronics.sony.com/audio/walkman-digital-recorders/audio-digital-voice-recorders/p/icdpx370), [GoPro launch price](https://gopro.com/en/us/news/hero-tiny-4k-gopro-camera-now-shipping)

### Stakeholders

We spoke with teaching assistants and researchers who conduct wet-lab research, including Mihiar Wannousse, Rose Kim, and Makayla Cheng. Our conversations with Makayla Cheng and Rose Kim revealed that small, undocumented technique differences can cause inconsistent results, while gloves, contamination concerns, and long experiments make real-time written notes impractical. Their feedback steered Magic Hands toward hands-free voice recording synchronized with video, with computer vision focused on visible movements and broad technique differences rather than microscopic pipetting details. We prioritized graduate researchers as primary users, identified training value for undergraduates, and recognized the need for flexible device placement across benches and contamination zones.

### System-Level Diagrams

```mermaid
flowchart LR
    subgraph Power["Power"]
        USB["5 V USB power supply"]
    end
    subgraph Input["Input"]
        Button["Tactile push button<br/>Start / stop"]
    end
    XIAO["Seeed Studio XIAO ESP32-S3 Sense<br/>ESP32-S3 · 8 MB PSRAM · Wi-Fi + BLE 5<br/>Included camera, microphone, microSD slot<br/>and 5 V to 3.3 V power regulation"]
    subgraph Output["Output and storage"]
        LED["RGB status LED"]
        Card["32 GB microSDHC card"]
    end
    USB -->|"5 V via USB-C"| XIAO
    Button -->|"GPIO input"| XIAO
    XIAO -->|"GPIO control"| LED
    XIAO <-->|"SPI via included slot"| Card

    classDef hardware fill:#dceaf5,stroke:#426782,color:#172b3a,stroke-width:1.5px
    class USB,Button,XIAO,LED,Card hardware
    style Power fill:#f7fafc,stroke:#9aafbf
    style Input fill:#f7fafc,stroke:#9aafbf
    style Output fill:#f7fafc,stroke:#9aafbf
```

```mermaid
flowchart LR
    Hand1["Magic Hand 1<br/>XIAO ESP32-S3 Sense"] <-->|"BLE commands, status, events"| Computer["Computer<br/>Session management and record review"]
    Hand2["Magic Hand 2<br/>XIAO ESP32-S3 Sense"] <-->|"BLE commands, status, events"| Computer
    Hand3["Magic Hand 3<br/>XIAO ESP32-S3 Sense"] <-->|"BLE commands, status, events"| Computer
    Computer <-->|"Internet / HTTPS"| Cloud["Cloud transcription<br/>and protocol analysis"]
```

### Security Requirements Specification


The security system shall restrict access to experiment recordings and device controls, protect data during transfer and storage, and preserve the provenance of model predictions and researcher corrections. Recording must be deliberate and visibly indicated.

##### Definitions / Abbreviations

**Authorized companion:** A phone or computer permitted to control a recorder and access its experiment records.

**Provenance:** Information identifying the source of a record, such as a button press, model prediction, verbal note, or researcher correction.

##### Functionality

| ID | Description |
|----|-------------|
| SEC-01 | The recorder shall accept only verified firmware updates from an authorized source. |
| SEC-02 | The system shall preserve original predictions and their provenance alongside researcher corrections. |
| SEC-03 | The system shall use authenticated, encrypted cloud connections and detect corrupted or incomplete transferred records. |
| SEC-04 | The recorder shall restrict recording controls and experiment-data access to authorized companion devices using authenticated pairing and encrypted BLE communication. |

### Hardware Requirements Specification

##### Overview

The hardware shall use the Seeed Studio XIAO ESP32-S3 Sense for local processing and BLE communication with a computer. Its Sense expansion board provides the camera, digital microphone, and microSD slot. A 32 GB microSDHC card stores experiment recordings. A push button controls recording start/stop, and an LED indicates device status. 

##### Functionality

| ID | Description |
|----|-------------|
| HRS-01 | The recorder shall use the XIAO ESP32-S3 Sense with 8 MB PSRAM for processing and BLE communication with a computer. |
| HRS-02 | The recorder shall use the included camera to capture experiment observations. |
| HRS-03 | The recorder shall use the included PDM digital microphone for verbal notes. |
| HRS-04 | The recorder shall use the included microSD slot and a 32 GB microSDHC card for event storage and media buffering. |
| HRS-05 | The recorder shall include a tactile button and status LED for recording controls, protocol-step marking, and visible device state. |

### Software Requirements Specification

##### Overview

The software shall manage experiment sessions, capture verbal notes and manual step markers, and evaluate broad hand and object movements over short time windows. It shall synchronize compact records over BLE and support cloud transcription and protocol analysis through a companion computer.

##### Definitions / Abbreviations

**Session_ID:** A unique identifier linking an experiment's events, recordings, researcher, samples, and protocol version.

**Sample_ID:** An identifier entered through the companion interface or confirmed from a verbal note; automatic visual reading of sample labels is outside the initial scope.

**Event:** A timestamped observation or interaction, including an inferred movement, inactivity period, manual protocol-step marker, or researcher correction.

**Temporal classification:** Identifying an action from changes across multiple observations over time.

**Unknown state:** An explicit result used when evidence is insufficient to assign an action confidently.

##### Functionality

| ID | Description |
|----|-------------|
| SRS-01 | The local vision subsystem shall evaluate activity/inactivity, hand and pipette movement, and tube handling over short time windows, reporting uncertain observations as unknown and pipetting-like motion as an inference. |
| SRS-02 | Each event shall include a unique event ID, session ID, device-relative timestamp, synchronized wall-clock time when available, event type, source, and applicable confidence, protocol-step, and media references. |
| SRS-03 | BLE shall carry session commands, status, time synchronization, and compact events. Local logging shall continue through disconnection within storage limits, with acknowledgments and duplicate detection on reconnection. |
| SRS-04 | Cloud processing shall generate transcripts and protocol-related observations for researcher review, preserving corrections and links to source records. |

### [Power Budget](https://docs.google.com/spreadsheets/d/1H4lSXWQobiErw9Uh37TXgyYLKgs5BQJgYerNBNYLFcs/edit?gid=2020998309#gid=2020998309)

### [Hardware BOM](https://docs.google.com/spreadsheets/d/1H4lSXWQobiErw9Uh37TXgyYLKgs5BQJgYerNBNYLFcs/edit?gid=2071228825#gid=2071228825)

### [Software BOM](https://docs.google.com/spreadsheets/d/1H4lSXWQobiErw9Uh37TXgyYLKgs5BQJgYerNBNYLFcs/edit?gid=1647301774#gid=1647301774)

## Wireless Demo
(3.5.1)
Boot Process
1. Power on / Reset
2. ESP32-S3 ROM starts MCUboot.
3. MCUboot checks image integrity and signature.
4. Boot the valid application.

Wireless Firmware Update (OTA)

1. Phone connects via authenticated BLE to the application's MCUmgr service
2. Firmware is uploaded to the secondary external-flash slot
3. Mark the update for TEST.
4. Reset the device.
5. MCUboot validates and swaps images.
6. The new application runs.

If the new application confirms it is healthy, keep the update permanently.
If the device resets without confirmation, MCUboot reverts to the previous application.


Our bootloader is 52.6 KiB. Our existing application code is 419.3 KiB. The application receives the firmware through its MCUmgr service over BLE and writes it into the secondary flash slot. BLE transports the firmware from the phone to the XIAO. BLE was chosen because it works directly with a nearby phone, and it does not require Wi-Fi network provisioning. The downloaded firmware images are stored in the secondary partition of the onboard external SPI NOR flash. \\
If there is an invalid signature, then the MCU boot will reject it because it verifies it with the public key. If there is a corrupted firmware download, then the image hash and signature validation will detect it.

## LabLens dashboard: update the Claude API key

The API key is only needed for **Generate AI summary**. Recording, uploading, and viewing history work without it. See [DEMO.md](DEMO.md) for the full Mac demo setup.

1. Create or copy a new key from [Claude Console API keys](https://platform.claude.com/settings/keys).
2. Wait for any recording or pending upload to finish, then stop the dashboard with `Ctrl+C` in its Mac terminal.
3. In that same terminal, run the following (macOS zsh). Paste the new key at the hidden prompt and press Return:

   ```zsh
   read -rs 'ANTHROPIC_API_KEY?Paste Claude API key and press Return: '
   printf '\n'
   export ANTHROPIC_API_KEY
   ```

4. Restart the dashboard from the repository root:

   ```zsh
   .cv-venv/bin/python lablens/tools/lablens_live_demo.py --provider anthropic --model lablens/output/cv/training/chemeq25-yolo11n/weights/best.pt
   ```

5. Open [the dashboard](http://127.0.0.1:8080/), record a session, and click **Generate AI summary**.

The key is exported only in the current terminal session; repeat the setup in a new terminal. Never commit the key or paste it into the ESP32 shell. There is no firmware rebuild or flash required. Claude API billing is separate from the Claude chat subscription. To use OpenAI instead, export `OPENAI_API_KEY` and launch with `--provider openai`.

## Demo and hardware testing quick reference

- [DEMO.md](DEMO.md): Mac setup, hotspot connection, recording, live CV, AI summaries, upload progress and SD recovery.
- [Firmware README](lablens/README.rst): firmware builds, signed images, microphone power comparison, and Memfault checkoffs.
- Normal microphone: `CONFIG_LABLENS_MIC_LOW_POWER=n` (16 kHz PCM, 1.024 MHz PDM clock). Low-power microphone: `CONFIG_LABLENS_MIC_LOW_POWER=y` (8 kHz PCM, 512 kHz clock). Both comparison images were built and signature-verified; the physical power savings still need measurement.
- Video is recorded to the SD card before uploading. A successful transcript upload does not guarantee a successful AVI upload. Check `sd_ls /SD:/SESSIONS` or the recording history, and retry pending files with `sd_upload_pending` after processing finishes. Large videos may take minutes.
- For back-to-back recording, press the upload pause button (D4/GPIO5 to GND) or run `upload_pause`. The busy LED on D3/GPIO4 stays on until capture finalization, transcription and upload cleanup finish; once it turns off, record again. Use the same button or `upload_resume` to deliver pending files later. See [demo instructions](DEMO.md#record-several-sessions-without-waiting-for-uploads).
- Run `wiring_test` while idle to exercise both LEDs and verify both physical button presses without starting a recording. See [GPIO test instructions](DEMO.md#isolated-wiring-test-before-recording).
- Live YOLO confidence: the validation F1-confidence curve peaks at F1 0.97 at threshold 0.541. The dashboard confirms a detection at 0.55 with 3 of 5 processed frames and mean score ≥0.55, displays the observed score range, and color-codes detections and motions. See [confidence policy and demo testing](DEMO.md#cv-confirmation-and-confidence-range).

### Before pushing changes

Keep local credentials, signing keys, trained weights, generated firmware, and recorded sessions out of Git. On a new checkout, obtain the required model/weights and the correct board signing key separately. In particular, the root `.keys/` folder can contain the private Wi-Fi upload token. Stage tracked modifications with `git add -u` and explicitly add only intended new source/configuration files; review `git status` before committing.

## Firmware build and management

The maintained signed BLE/MCUboot and Memfault application is in [lablens](lablens/README.rst). That README contains direct west build/flash commands, configuration scopes and validation steps.

For Windows build instructions, see the opening section of the firmware README. For Mac builds and flashing the two microphone variants, see the [demo guide](DEMO.md#6-microphone-power-comparison).

## Images Version Control
v2.2.1: `LABLENS_EDGE_PROCESSING=n` records raw audio for laptop processing.

v2.3.1+0: Deferred edge transcription, camera recording and live preview, authenticated chunked AVI uploads, history progress, optional Claude/OpenAI summary, and normal/low-power microphone variants. The microphone variants share the firmware version; use the separately named build directories to avoid mixing them up.
