# Retrospective

## What went well, and why

- **Problem Validation:** Grounded the design in direct stakeholder interviews, surfacing a concrete pain point — inconsistent technique and impractical real-time note-taking under gloves/contamination constraints.
- **Hardware Integration:** Combined camera, microphone, and storage into a single compact device rather than several separate components.
- **Reliable Operation:** Verified that recording, controls, and status indicators work consistently on the physical device, not just in theory.
- **Safe Updates:** Built in automatic safeguards so a bad firmware update can't permanently disable the device.
- **Cost Efficiency:** Delivered a working prototype at ~$35 in materials, within budget.

These successes came from prioritizing direct stakeholder input and on-device validation over assumptions.

## What didn't go well, and why

1. **Camera reliability during long recordings:** The camera captured video successfully, but stopped partway through longer sessions due to a memory limitation we hadn't fully tested beforehand.
2. **Late access to storage hardware:** Several features couldn't be fully tested until a microSD card was available, pushing much of our validation later than planned.

These issues mostly came down to limited time to test every feature as thoroughly as planned before deadlines.

## How we'd change our development approach, given finite time and money

1. **Buy cheap, critical parts earlier:** A $7 microSD card ended up blocking most of our hardware validation until very late in the project — we'd budget time to secure every "small" dependency in the first week, not assume it'll be easy to get later.
2. **Stress-test memory-heavy features earlier:** The camera worked fine in short clips but failed during longer recordings. Running longer sessions earlier, rather than assuming short successful tests would generalize, would have surfaced this sooner when there was still time to fix it.

With more time, we'd spend less of it re-validating things we assumed were finished, and more of it testing the edge cases that actually broke.

## Would we change the system design?

1. **Wireless protocol:** We'd reconsider leading with BLE alone — once the project needed Wi-Fi for file uploads anyway, running two separate wireless paths (BLE for commands, Wi-Fi for uploads) added complexity we could have avoided by designing around Wi-Fi from the start.
2. **Camera/video pipeline:** We'd scale back video capture closer to our original lightweight target (lower resolution/frame rate) instead of full video recording, since the heavier pipeline is what caused recordings to stall during testing.
3. **Target market:** Stakeholder interviews validated the core need, so we wouldn't change who we're building for — but we'd prioritize the more reliable audio-and-button workflow over the more fragile camera-based classification layer.

The core concept held up; the main redesign would be leaning on our most reliable components rather than our most ambitious ones.
