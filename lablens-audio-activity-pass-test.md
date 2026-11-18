# LabLens sound activity acceptance tests — iteration 1

Written before detector firmware changes. All new hardware tests PENDING.
Baseline evidence: captures/lablens-audio-{quiet,speech,claps}.json.
Quiet pooled DC-removed RMS 83.264 counts, max 1 s window 115.927;
speech pooled RMS 214.925 counts (6.663x quiet energy), clap max window 280.112.
These are 1 s statistics, not short-frame calibration or latency measurements.

## Event and initial configuration

- Real s16 mono PCM, 16000 Hz; 320 samples / 20 ms frame.
- RMS = sqrt(mean(x^2) - mean(x)^2), calculated without integer-rounded means.
- Initial activate threshold 160 counts; lower release threshold 110 counts.
  Both are configurable. Thresholds are proposed from baseline separation;
  physical tuning may be necessary. Equality activates/refreshes activity.
- Ignore first 1000 ms after starting capture; D0 stays LOW during settling.
- One activity event is an inactive-to-active transition on a frame RMS >=160.
  Increment event ID once on that transition; keep ID until the next event.
- While active, any frame >=110 refreshes the hold. Release only after 400 ms
  of consecutive frames below110. Values [110,160) cannot activate inactivity.
  Consecutive qualifying frames are one event, not repeated events.

## Numerical acceptance

1. Build exit 0, standalone target, one I2S0 owner; existing PDM backend unchanged.
2. Continuous capture: >=60 s at 16000 ±1% samples/s by firmware counters;
   zero read/malformed-block errors, missing frames, or reported overruns.
   Failures must log ERROR, attempt D0 LOW, stop capture; failed LOW must log too.
3. Algorithm activation: state HIGH on the first processed qualifying frame;
   decision no later than one frame (20 ms audio time) after its end.
   This is a software processing requirement, not measured acoustic latency.
4. Release: state LOW after 400 ms below release threshold; logged audio-frame
   interval 400 ±20 ms since last qualifying frame. No low transition earlier.
5. Hysteresis: inactive stays inactive for RMS [110,160); active stays active
   for >=110; subthreshold gaps <400 ms cause zero falling edges/new IDs.
6. Physical D0: LOW inactive, HIGH active; 3.3 V GPIO1, active-high. After
   settling, 10 s quiet must show zero rising edges. Each isolated HIGH episode
   must be >=380 ms; no LOW glitches inside a held event (at 1 MS/s resolution).
7. Five speech trials at 30 cm: speak for 2 s, silent >=2 s between trials.
   Target 5/5 produce a HIGH episode and 5/5 return LOW during their following
   silence; no extra episodes within a continuous phrase (provided measured
   gaps below110 remain <400 ms). Report actual counts, including failures.
8. Five isolated claps at 1 m, >=2 s apart: target 5/5 HIGH episodes with return
   LOW before next clap, exactly five IDs, no extra chatter. Summary-only prior
   clap data did not prove five distinct events; do not infer this pass.
9. Speech-to-silence: five releases meet item4 in serial evidence. Saleae HIGH
   durations and edge counts are independent electrical evidence. Saleae alone
   does not locate the last above-threshold audio frame or acoustic onset.

## Procedure and evidence

Before any capture ask operator to verify D0/GPIO1 -> Saleae CH0, GND -> GND,
no power rail connection. Confirm a real analyzer is listed. Initial digital
rate 1 MS/s, CH0 only; do not assume configured MCP means connected hardware.
Known-answer instrumentation check: after approved flash, verify stable LOW
during quiet and correlate a deliberate activity HIGH with serial state.
Coordinate each trial only after readiness; arm capture before announced trial.
Save .sal plus raw digital CSV and serial logs under descriptive captures/ paths.
Record host times and firmware times; record onset-reference limitation.
No physical sound-to-GPIO latency claim without an independent sound reference.
If failure: preserve capture, explain cause, change one parameter/behavior,
rebuild and request explicit reflash approval; retain old results.

Build, serial, and Saleae passes are distinct. PPK2 measurements are separate:
reserve baseline current measurements under fixed supply, mic/sampling/logging,
USB/debugger conditions before any later low-power change. No current claim now.
No completed closed-loop commit until required hardware tests pass. A build-only
milestone may be prepared but must be labeled unvalidated; no merge/push to main.
