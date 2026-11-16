# ESE5180: IoT Venture — Lab Action Recorder

> **Wireless demo hardware update:** The demo uses the **Seeed Studio XIAO ESP32-S3 Sense**, running Zephyr, with timestamped simulated experiment events and signed MCUboot FOTA over BLE to a phone/computer (version 1 to version 2 BLE update demonstrated; failure-path validation remains). See [wireless-demo setup and event format](wireless-demo/README.rst). Earlier nRF52840 planning sections below have not yet been reconciled with this hardware choice.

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

### Product Function

Researchers performing laboratory experiments need to document what happened, when it happened, and which samples and protocol steps were involved. Our project is an affordable, attachable lab recorder that combines camera observations, spoken notes, and physical step markers into a timestamped experiment record. It uses a Seeed Studio XIAO nRF52840 as its BLE-enabled controller, with camera and microphone hardware appropriate to the selected board variant.

The proposed system uses local edge processing to identify broad hand and object movements over a few seconds, including hand movement, pipette movement, tube handling, and periods of inactivity. The researcher presses a button to start or stop recording and mark protocol steps; a NeoPixel indicates recording and device status. A nearby phone or computer receives event records over BLE and associates them with experiment, sample, and protocol identifiers. Cloud services transcribe uploaded verbal notes and analyze the timeline against the protocol, with researcher review before observations become confirmed records.

The vision design targets 160 × 160 or 224 × 224 model inputs at a few analyzed frames per second. A lightweight detector would locate relevant objects, while a short history of positions, motion features, and confidence scores would support coarse tracking and action classification over approximately two to three seconds. Recognizing a pipetting-like movement does not establish that liquid was transferred or that a particular volume was dispensed. An unknown state and researcher corrections are part of the intended workflow.

**Hardware feasibility:** The XIAO nRF52840 has a 64 MHz Cortex-M4F processor and 256 KB RAM. The nRF52840 Sense variant adds a PDM microphone and IMU; the standard nRF52840 needs an external microphone. Both require additional camera hardware. These distinctions are documented in [Seeed's XIAO nRF52840 guide](https://wiki.seeedstudio.com/XIAO_BLE/). Earlier ESP32-S3 vision expectations do not establish performance on this board. The camera interface, model size, resolution, and simultaneous audio/BLE/storage workload must be validated; a separate local vision processor may be needed to meet the original vision targets.

The project is at the concept/prototype-planning stage. Action-recognition accuracy, sustained frame rate, power consumption, and battery runtime have not yet been measured.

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
3. A nearby BLE-capable phone or computer would collect events and provide the internet connection for cloud processing. The nRF52840 itself does not provide Wi-Fi.
4. Wearable mounting is a future option requiring separate testing because researcher movement, occlusion, and changing viewpoints complicate recognition.

#### How large is the market you’re targeting, in US dollars?

1. **TAM: To be determined.** Calculate eligible laboratory sites × expected devices per site × validated device price, with optional software revenue reported separately.
2. **SAM: To be determined.** Restrict the calculation to laboratories with observable bench workflows, suitable recording policies, and purchasing channels the team can serve.
3. No verified lab counts, device price, or subscription price have been established. The earlier museum and clothing-scanner market estimates do not apply to this product. Dollar estimates will be added after market research, BOM costing, and interviews.

#### How much of that market do you expect to capture, in US dollars?

1. **SOM: To be determined following pilot recruitment and pricing validation.**
2. Estimate initial revenue as reachable purchasing labs × devices purchased per lab × device price, plus any validated first-year software revenue.
3. The initial focus is a small local pilot to measure documentation value, recognition reliability, and willingness to pay. No lab commitments, sales volumes, or revenue forecasts are claimed yet.

#### What competitors are already in the space?

1. **Benchling Notebook**
   - Provides an electronic workspace for documenting experiments and managing research information. [Product information](https://www.benchling.com/notebook)
   - Proposed differentiation: An attachable capture device that creates timestamped movement observations and spoken-note records at the bench. It could complement existing notebook workflows; no integration is implemented yet.
2. **LabArchives**
   - Provides electronic lab notebooks for organizing and sharing scientific data. [Product information](https://www.labarchives.com/)
   - Proposed differentiation: Physical recording controls and local sensing that help capture an experiment as it happens, with reviewed records available for later documentation.
3. **Manual lab notebooks, voice recorders, and general-purpose video cameras**
   - Alternative ways to document procedures, observations, and recordings.
   - Proposed differentiation: Combine coarse action events, verbal notes, sample context, and protocol-step markers in one synchronized timeline.
4. **Core differentiation**
   - Affordable, attachable hardware with simple physical controls.
   - Local processing of broad movements over time, subject to hardware validation.
   - BLE synchronization of compact experiment events.
   - Cloud transcription and protocol analysis linked to researcher-reviewed records.
   - Explicit distinction between inferred actions and confirmed experimental observations.

### Stakeholders

1. Planned primary stakeholders: Bench researchers, lab technicians, graduate students, and teaching-lab instructors who can evaluate useful event categories and documentation effort.
2. Planned purchasing stakeholders: Principal investigators, lab managers, department administrators, and shared-facility managers who can assess cost and deployment needs.
3. Planned operational stakeholders: Institutional IT and data-governance staff who can advise on access, storage, recording policies, and cloud use.
4. Interviews should validate camera placement, pipette/tube visibility, acceptable recording practices, sample identification, and the value of automated timelines. No completed interviews or commitments specific to this lab-recorder concept have been documented.

### System-Level Diagrams

```mermaid
flowchart LR
    subgraph Device[Attachable lab recorder]
        Camera[External camera] --> Vision[Local vision processing: hardware to validate]
        Vision --> MCU[XIAO nRF52840: session control and event logging]
        Mic[External microphone or Sense onboard PDM microphone] --> MCU
        Button[Start-stop and step-marker button] --> MCU
        MCU --> LED[NeoPixel status]
        MCU --> SD[External microSD module: events and bounded media]
    end
    MCU <-->|BLE: controls, status, events| Companion[Phone or computer]
    SD -->|SD reader: bulk media import| Companion
    Companion <-->|Internet| Cloud[Cloud transcription and protocol analysis]
    Companion --> Record[Researcher review and experiment record]
```

The system consists of three primary components:

1. **Attachable lab recorder**
   - Uses a XIAO nRF52840 controller with BLE; Zephyr is the proposed firmware platform.
   - Requires an external camera or camera/vision module. Direct nRF52840 inference versus an additional local vision processor remains an engineering decision to validate.
   - Captures voice notes using an external microphone, or the onboard PDM microphone if the Sense variant is used.
   - Accepts button input, displays device state, and stores timestamped events and bounded media through an external microSD module.
   - Maintains short feature histories for action classification rather than requiring full-resolution video sequences in RAM.
2. **Companion phone or computer**
   - Configures experiment, researcher, sample, and protocol identifiers and synchronizes session time.
   - Receives BLE event notifications and acknowledges stored records for reliable reconnection.
   - Imports media from the microSD card for the initial bulk-transfer workflow. A USB transfer implementation is a possible later addition; continuous raw media streaming over BLE is outside the initial scope.
   - Uploads selected recordings, displays transcripts and inferred events, and captures researcher corrections.
3. **Cloud processing and experiment records**
   - Transcribes uploaded verbal notes and compares the event timeline with the selected protocol.
   - Retains links among events, media, samples, protocol steps, and researcher corrections.
   - Provides results for review rather than treating inferred movement as proof of protocol compliance.

### Security Requirements Specification

##### Overview

The security system shall restrict access to experiment recordings and device controls, protect data during transfer and storage, and preserve the provenance of model predictions and researcher corrections. Recording must be deliberate and visibly indicated.

##### Definitions / Abbreviations

**BLE:** Bluetooth Low Energy, used for communication between the recorder and its companion device.

**Authorized companion:** A phone or computer permitted to control a recorder and access its experiment records.

**Provenance:** Information identifying the source of a record, such as a button press, model prediction, verbal note, or researcher correction.

##### Functionality

| ID | Description |
|----|-------------|
| SEC-01 | The recorder shall restrict recording controls and experiment-data access to authorized companion devices using authenticated pairing and encrypted BLE communication. |
| SEC-02 | The system shall use authenticated, encrypted cloud connections and detect corrupted or incomplete transferred records. |
| SEC-03 | The system shall define and implement access, retention, deletion, and storage-protection policies for local media and cloud records before deployment. |
| SEC-04 | The recorder shall accept only verified firmware updates from an authorized source. |
| SEC-05 | The recorder shall require deliberate session start/stop input and visibly indicate when recording is active. |
| SEC-06 | The system shall preserve original predictions and their provenance alongside researcher corrections. |

### Hardware Requirements Specification

##### Overview

The hardware shall provide BLE communication, physical controls, status indication, audio capture, camera input, local storage, and power for an affordable, attachable lab recorder. The selected controller is the XIAO nRF52840; external camera and storage hardware are required. The exact standard/Sense variant and vision-processing hardware must be confirmed before finalizing the BOM.

| Planned item | Purpose and selection notes |
|--------------|-----------------------------|
| XIAO nRF52840 development board | BLE controller for session management, event logging, and lightweight processing. Use Sense-specific peripherals only if that variant is installed. |
| External camera or camera/vision module — to be selected | Capture lab movements; confirm interface, driver support, buffering, and whether local inference requires its own processor. 
| PDM digital microphone | External on the standard board; included on the Sense variant. |
| External microSD interface module | Provide compatible card access; the XIAO nRF52840 has no onboard microSD slot. |
| 32 GB microSDHC card, Class 10, with SD adapter | Store events and bounded audio/video recordings; verify filesystem and driver compatibility. |
| Tactile push button | Start/stop recording and mark protocol steps using distinct press gestures. |
| NeoPixel Mini Button PCB — pack of 5 | Use one pixel to indicate ready, recording, synchronization, and error states. |
| 3D-printed enclosure | Provide attachment and camera/microphone openings; adapt mechanical files for the selected nRF52840 board and added modules. |
| Power supply — to be selected | Begin with USB bench power; select a battery after measuring the complete system's power consumption. |

##### Functionality

| ID | Description |
|----|-------------|
| HRS-01 | The recorder shall use the XIAO nRF52840 as its BLE controller, with firmware and pin assignments validated for the selected board variant. |
| HRS-02 | The recorder shall include a compatible external camera or camera/vision module; the capture and inference design shall be selected through memory and latency measurements. |
| HRS-03 | The recorder shall include a microphone for verbal notes, external for the standard board or onboard for the Sense variant. |
| HRS-04 | The recorder shall include an external microSD interface and 32 GB card for event storage and bounded media buffering. |
| HRS-05 | The recorder shall include a tactile button and NeoPixel for recording controls, protocol-step marking, and visible device state. |
| HRS-06 | The enclosure shall support stable attachment with an unobstructed camera view and microphone opening. |
| HRS-07 | The team shall measure power, thermal behavior, and achievable recording runtime with camera, audio, storage, and BLE operating together before specifying a battery-life claim. |

### Software Requirements Specification

##### Overview

The software shall manage experiment sessions, capture verbal notes and manual step markers, and evaluate broad hand and object movements over short time windows. It shall synchronize compact records over BLE and support cloud transcription and protocol analysis through a companion phone or computer.

For this controller, the recommended starting sample is [Zephyr's Bluetooth Peripheral sample](https://github.com/zephyrproject-rtos/zephyr/blob/main/samples/bluetooth/peripheral/README.rst), using the configuration described in the [XIAO BLE board documentation](https://docs.zephyrproject.org/latest/boards/seeed/xiao_ble/doc/index.html). Establish BLE connectivity and button-generated events first, then add storage, audio, and the selected camera subsystem. 

The vision prototype should first distinguish activity from inactivity, then evaluate hand/pipette detection and coarse tracking. A rolling two-to-three-second history of object positions and motion features can feed a state machine or small temporal classifier. Evaluate 160 × 160 inputs before 224 × 224, reducing resolution or using an attached vision processor if necessary. These are experimental targets, not demonstrated nRF52840 capabilities.

##### Users

Bench researchers, laboratory technicians, students, instructors, and lab managers. Researchers review and correct inferred events and transcripts before using them as final experiment documentation.

##### Definitions / Abbreviations

**Session_ID:** A unique identifier linking an experiment's events, recordings, researcher, samples, and protocol version.

**Sample_ID:** An identifier entered through the companion interface or confirmed from a verbal note; automatic visual reading of sample labels is outside the initial scope.

**Event:** A timestamped observation or interaction, including an inferred movement, inactivity period, manual protocol-step marker, or researcher correction.

**Temporal classification:** Identifying an action from changes across multiple observations over time.

**Unknown state:** An explicit result used when evidence is insufficient to assign an action confidently.

##### Functionality

| ID | Description |
|----|-------------|
| SRS-01 | The firmware shall support explicit session start/stop and manual protocol-step markers, with debounced button input and corresponding NeoPixel states. |
| SRS-02 | The system shall associate each session with experiment, researcher, device, sample, and protocol/version identifiers. |
| SRS-03 | The local vision subsystem shall target a few analyzed frames per second at 160 × 160 or 224 × 224 model inputs, with actual resolution, throughput, and peak memory measured on the selected hardware. |
| SRS-04 | The local vision subsystem shall evaluate activity/inactivity, hand and pipette movement, and tube handling over short time windows, reporting uncertain observations as unknown and pipetting-like motion as an inference. |
| SRS-05 | Each event shall include a unique event ID, session ID, device-relative timestamp, synchronized wall-clock time when available, event type, source, and applicable confidence, protocol-step, and media references. |
| SRS-06 | The recorder shall capture voice notes and bounded media files, report capture or storage errors, and avoid silently overwriting unsynchronized experiment records. |
| SRS-07 | BLE shall carry session commands, status, time synchronization, and compact events. Local logging shall continue through disconnection within storage limits, with acknowledgments and duplicate detection on reconnection. |
| SRS-08 | The companion shall support media import from microSD and authorized cloud upload; BLE event synchronization shall not be treated as a completed audio/video upload. |
| SRS-09 | Cloud processing shall generate transcripts and protocol-related observations for researcher review, preserving corrections and links to source records. |
| SRS-10 | Validation shall measure missed actions, false positives, tracking failures, end-to-end latency, audio continuity, and concurrent SD/BLE performance using labeled lab sessions with varied lighting, gloves, and occlusion. |

## Wireless demo and signed firmware updates (section 3.5)

See [build, boot process, flash layout, and phone update instructions](wireless-demo/README.rst)
for measured sizes, configuration, and update procedures.
The application uses the ESP32-S3 Sense, not the nRF52840 described in earlier planning sections.
Firmware v1 and v2 build and verify locally; a phone-based update to v2 has been observed.
Hardware signature rejection and unconfirmed-update rollback remain to be demonstrated. Private signing keys are excluded from Git.


## Fleet Management Demo
OTA MANAGEMENT:
build command: 
cd C:\Users\Lori\zephyrproject                             
.venv\Scripts\Activate.ps1 
west build --pristine -b xiao_esp32s3/esp32s3/procpu/sense wireless-demo

Query for OTA 
curl.exe -i --get "https://device.memfault.com/api/v0/releases/latest/url" `                                              
>>   --data-urlencode "device_serial=YOUR_DEVICE_SERIAL" `
>>   --data-urlencode "hardware_version=mp" `    
>>   --data-urlencode "software_type=zephyr-fw" `
>>   --data-urlencode "current_version=1.0.0+0" `                     
>>   --header "Memfault-Project-Key: b4ZZ9BI6aE1VvN63zS9bGukl76ItpKV8"

Memfault release upload and lookup instructions are in [the wireless demo guide](wireless-demo/README.rst).

### OTA version info

After building and signing v2, the host client uploads the release and the device's
reported serial/version are used to look it up in Fleet > Cohorts:

```
. .\wireless-demo\tools\env.ps1
.\wireless-demo\tools\demo.ps1 build -Version 2
.\wireless-demo\tools\demo.ps1 verify -Version 2
python -m venv wireless-demo/artifacts/memfault-env
$mf = ".\wireless-demo\artifacts\memfault-env\Scripts\python.exe"
& $mf -m pip install memfault-cli==1.12.1
& $mf wireless-demo/tools/releases.py upload wireless-demo/artifacts/lablens-v2-signed.bin
& $mf wireless-demo/tools/releases.py fetch DEVICE_SERIAL 1.0.0+0
```

Querying as `1.0.0+0` returns a verified `memfault-2.0.0+0.signed.bin`; after flashing and
confirming that image, repeating the lookup as `2.0.0+0` returns HTTP 204 ("latest").

### Coredump collection

```
git clone https://github.com/memfault/memfault-firmware-sdk "$env:ZEPHYR_BASE/../modules/lib/memfault-firmware-sdk"
git -C "$env:ZEPHYR_BASE/../modules/lib/memfault-firmware-sdk" checkout 65f578b3bc767ffd6cbcb0cc6828992780761b84
west build --pristine -b xiao_esp32s3/esp32s3/procpu/sense wireless-demo
west flash
.\wireless-demo\tools\demo.ps1 monitor -Port COM21
```

In the board shell: `mflt get_device_info`, `mflt coredump_size`, `mflt test assert`
(deliberately crashes the board), then `mflt get_core` after it reboots. The coredump is
stored outside both MCUboot slots at flash offset `0x400000` (128 KiB reserved); symbols
are uploaded from the matching `build/wireless-demo/zephyr/zephyr.elf` for cloud
symbolication.

**Observed:** on confirmed v2, `mflt test assert` rebooted the XIAO and `mflt get_core`
reported "Has coredump with size: 20196".

### MCU reboot reasons

In the USB shell on the running XIAO:

```
mflt test reboot
mflt get_reboot_reason
```

The hardware reset cause and the SDK's retained software reset reason are reported
separately; a power cycle can discard the RTC-retained software state.

**Observed:** `mflt test reboot` produced hardware code `0x0008` (software reset) and
stored code `0x0002` (user reset). The `mflt test assert` crash produced stored code
`0x8001`. Both returned to the running v2 image.

### Metrics and Memfault forwarding

```
$mf = ".\wireless-demo\artifacts\memfault-env\Scripts\python.exe"
& $mf wireless-demo/tools/telemetry.py symbols 1.0.0+0 build/wireless-demo/zephyr/zephyr.elf
& $mf wireless-demo/tools/telemetry.py console DEVICE_SERIAL COM21
```

Then in that console: `mflt metrics_dump heartbeat`, `mflt test heartbeat`, `mflt export`.
Heartbeats run every 60 seconds. `UsbHostActive` measures active USB frames and
`BrownoutAtBoot` records the SoC's undervoltage reset flag — our power-status proxy, since
the board has no fuel gauge for true battery SoC. The Memfault SDK also collects Zephyr's
default CPU-usage and thread-stack metrics. A relay (`heartbeat_relay.py`) forwards MC
chunks to Memfault's cloud using the project key, carrying device serial, firmware
version, heartbeat, reboot, and coredump events.

**Observed:** `mflt test heartbeat` printed "LabLens power: USB host active=1"; the relay
uploaded the board's chunks and Memfault recorded a v2 heartbeat. In Memfault's
processing log (filtered by device serial `1cdbd45c60d8`), metrics `UsbHostActive`,
`BrownoutAtBoot`, and `cpu_usage_pct` are visible.

Full command reference, flags, and additional context are in
[the wireless demo guide](wireless-demo/README.rst).
