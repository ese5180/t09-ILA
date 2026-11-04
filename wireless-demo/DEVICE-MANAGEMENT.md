# Device-management platform choice

For XIAO ESP32-S3 Sense running Zephyr, **Memfault is the recommended first
integration** for the course's device-reliability requirement. Memfault explicitly
supports ESP32-series Zephyr targets and offers firmware diagnostics, metrics,
and an HTTP upload integration. This is independent of the OV3660 and microphone.

AWS IoT Core plus AWS IoT Device Management is also suitable. It is a useful choice
when device shadows, MQTT application telemetry, or remote jobs are central to an
AWS-based backend. Connecting MQTT alone does not implement application-specific
remote jobs, firmware installation, or rollback.

| Option | Suggested course demonstration | Project integration work |
| --- | --- | --- |
| Memfault | Stable board identity/version, heartbeat metrics, a reported reset/fault, matching symbols | Firmware SDK, diagnostics storage, Wi-Fi HTTP upload and dashboard verification |
| AWS IoT | Registered Thing/certificate, online status/shadow, metrics and a device-management operation | Per-device credentials/policy, MQTT/TLS client, shadow/jobs handlers and backend behavior |

The existing signed MCUboot/MCUmgr BLE update is a separate capability; neither
platform automatically manages that update flow without an integration. A
transcription service is also separate from device reliability management.

The installed workspace reports Zephyr **4.4.99**, a development revision. The
current Memfault guide lists tested support through **4.4.0**. ESP32 family support
does not prove compatibility with this exact workspace: validate a suitable SDK
revision before adding it, or evaluate a supported stable Zephyr revision in a
separate workspace. Do not replace the current manifest or working toolchain.

Suggested Memfault acceptance steps:

1. Create/select the team organization and project, then supply its integration
   settings privately; no account has been created by this code implementation.
2. Pin a compatible SDK revision in the workspace manifest, configure stable board
   identity and software/hardware versions, and enable metrics/reset tracking.
3. Initially validate serial chunk export/manual upload; then add periodic Wi-Fi
   upload with the intended production authentication and server trust settings.
4. Upload the exact ELF symbols for the running firmware, verify a heartbeat and
   a controlled reset/fault event in the dashboard, and capture evidence for class.
5. Recheck flash/RAM use and signed BLE FOTA with the additional SDK enabled.

References:

- [Memfault Zephyr integration](https://docs.memfault.com/docs/mcu/zephyr-guide)
- [Memfault ESP32/Zephyr example](https://github.com/memfault/zephyr-esp32-example)
- [AWS IoT Device Management](https://aws.amazon.com/iot-device-management/faqs/)

nRF Cloud remains deferred as requested. Memfault and AWS are recommendations,
not provisioned integrations in this repository.
