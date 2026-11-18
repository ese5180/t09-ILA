# LabLens low-power plan — proposed before firmware changes

Status: requirements/plan only. No baseline current acquired, no optimized
firmware implemented, no PPK2 output enabled. Wiring must be confirmed first.

## Freeze baseline

Existing activity-v1 image: build/lablens-audio-activity-v1/zephyr/zephyr.bin,
137972 bytes, SHA256 efed6dcbc69d6cf2bf3484661dcce32407154f4aba3cfd653eeb79cb61bddc4e.
Starter HEAD db209d3 does NOT include the current uncommitted detector changes.
Do not label that commit as the baseline source. Before baseline measurements,
archive this BIN/ELF, .config, zephyr.dts, compile commands, SDK/Zephyr revisions,
source and build logs, then create an explicitly labeled baseline snapshot
commit on a dedicated checkoff branch (build/partial functionality evidence,
not a claim of completed peripheral acceptance). Do not switch/reset a dirty
checkout or commit unrelated changes. Team branch is lablens-audio-checkoff;
wireless-demo/keys remain untouched. Record actual resulting commit/hash.

## Selected change and alternatives

Test fixed CPU frequency240 ->160MHz using an application-local devicetree
overlay; installed clock driver derives frequency from cpu0 clock-frequency.
Preserve I2S PDM clock, 16kHz mono, frame320, RMS160/110, hold400ms, settling1s,
GPIO, all peripherals, console/logging configuration and cadence.
No runtime DFS/light sleep or duty cycling in this first comparison.
System/device PM currently disabled; GDMA driver locks all PM states during
active transfers when PM is enabled. Merely enabling PM is not evidence of
sleep or savings. Duty cycling changes capture availability; logging-only
optimization would violate this comparison's fixed-logging condition.

## Proposed wiring (NOT yet approved or performed)

Preferred Source Meter3700mV into verified BAT+ / BAT- pads, if securely
accessible. PPK2 VOUT->BAT+, GND->BAT-, VIN unused. Disconnect real battery
and XIAO USB before connecting/enabling. Preserve board regulator in path;
do not inject5V into3V3 or bypass the regulator. No USB parallel supply or
USB charger feeding the PPK2 output. Verify polarity from actual board labels.
PPK2 USB DATA/POWER->Mac; Power Profiler GUI and Python cannot own port together.
Saleae passive D0/GND probes remain identical before/after. No other power feeds.
Alternative if battery pads inaccessible: approved5V feed through Seeed-required
series diode to5V pin, USB disconnected; fixed supply/diode in BOTH conditions.
Do not silently change supply path between conditions.
Ampere mode only if an external supply is routed in series: supply+->VIN,
VOUT->approved board power input, commonGND. USB directly powering XIAO is not
a valid parallel current-measurement path.

## Instrument and preflight acceptance

PPK2-api0.9.2 exists in ~/ppk2-venv. Intended serialF4AE42C6C779, but PPK2
not enumerated in current inspection. Reconnect USB DATA/POWER, enumerate,
then read calibration/modifiers with output explicitly keptOFF after wiring
confirmation. Record actual selected port; distinguish its two CDC interfaces.
Known-load check:1kOhm1% at3300mV, mean3.3mA +/-5%, before trusting board values.
No load or output enabled without approval. Finish every powered capture OFF.

Confirm baseline audio still operates with XIAO USB removed. USB serial driver
has a50ms transmit timeout when host unavailable; detached-console overhead
can affect sampling, so do not assume unplugged behavior from USB-powered tests.
Use Saleae D0 during a controlled workload to preflight before current trials.
If needed, define a common measurement logging configuration for BOTH builds
and establish a NEW reproducible baseline before optimizing; never compare
different logging settings or call the common setup change an optimization.

## Identical trials

Same board ending57:68, Sense expansion/camera/SD presence, microphone position,
ambient room, supply3700mV, leads, USB disconnected, Saleae wiring, firmware
logging settings and source-power path. Measure whole-board supply current,
not MCU-only current. Do not detach camera/etc only in optimized condition.
Use one fixed60s recorded audio workload on the same speaker, fixed volume,
30cm position:0-10s quiet, then5 cycles of2s speech and8s silence. Prepare and
retain the same file; no synthetic microphone input (real acoustic playback).
Operator coordinates each trial. Warm up30s after each power-on, then capture
60s at PPK2 native100kS/s, three baseline trials and three optimized trials.
Each run ends outputOFF. Exclude warmup from statistics; preserve warmup if
captured. Save raw current/native profiler session, timestamps/settings,
concurrent Saleae .sal/CSV, workload markers and screenshots if available.
Suggested names: captures/low-power/baseline-01 through03 and optimized-01
through03. Do not use existing capture helper unchanged for warmup: it currently
starts its statistics immediately and must first be adapted or use GUI selection.

## Numerical pass/fail

- Current: optimized three-trial mean at least5% below baseline mean:
  reduction=100*(baseline-optimized)/baseline. Each optimized trial mean must
  be below lowest baseline mean; coefficient of variation <=3% within each
  group. Otherwise inconclusive/retest for drift or FAIL target, not savings.
- Record per-trial duration, actual voltage setting, sample count, mean, sample
  max, p99 and10ms-window peak; mean/stddev across trial means. Report active/
  inactive means only when D0/current time alignment is documented.
- At constant3.7V, whole-board power_mW=3.7*mean_current_mA; percent power
  reduction equals percent current reduction. These are not measured numbers yet.
- Function: before/after serial checks each60s at16000 +/-1% samples/s,
  zero capture/malformed/overrun errors. No constant/all-zero samples; same
  real speech workload causes meaningful AC signal. Keep thresholds unchanged.
- Function under measurement power path: D0 responsiveness on5/5 speech periods,
  no extra quiet episodes, release after400 +/-20ms below-release frames in
  serial checks; all complete physical HIGH pulses >=380ms. Do not claim onset
  latency from Saleae alone. Both baseline and optimized must satisfy these;
  original detector full acceptance remains unresolved and must not be assumed.
- Keep same logging policy during both current runs. If data-only serial cannot
  be retained safely, serial functional tests are separate from current trials;
  say so explicitly. D0 evidence alone does not prove continuous16kHz acquisition.
- Compile success, flash/hash success, serial function, electrical function and
  measured current reduction are separate verdicts. Optimization only passes
  when current AND functionality pass. Preserve failure evidence and change
  one relevant variable per iteration, requesting every reflash approval.

## TA evidence

Show pre-code prompt/criteria, frozen baseline commit/BIN hash, approved wiring,
three baseline captures, one frequency-only configuration diff, build/flash/hash
logs, three optimized captures, functional serial/Saleae comparison and current
table (baseline vs optimized means/stddev, reduction%). No values invented.
Prepare team checkoff branch only; no merge into main.
