# SandelinsEarPressure – Design description

| | |
|---|---|
| Firmware | `src/main.cpp`, version **1.0.0** |
| Web app | `web/ear_pressure_recorder.html`, version **1.3.0** |
| Serial protocol | **2** |
| Date | 2026-11-15 |
| Author | Teknosofen |

Related documents: [README.md](../README.md) (quick start, wiring), [REVIEW.md](../REVIEW.md)
(known weaknesses and planned improvements), `docs/User_Manual.docx` (operator manual).

---

## 1. Purpose and scope

The system records **nasal (nasopharyngeal) pressure** while a patient performs middle-ear
equalisation manoeuvres (Valsalva, Toynbee, Frenzel, swallowing). At the same time it shows the
**tympanic membrane** through a Welch Allyn digital otoscope. The pressure is drawn on top of the
otoscope video, so the clinician can see eardrum movement and the pressure that caused it in one
picture. The picture can be recorded as video, and the numbers exported as CSV.

It is a research / bench tool. It is not a certified medical device (see REVIEW.md §6).

### 1.1 Requirements the design is built around

| ID | Requirement | Met by |
|---|---|---|
| R1 | Sample nasal pressure at ≥ 50 Hz with accurate sample timing | Firmware fixed-rate loop, 100 Hz, device timestamps (§3.3) |
| R2 | Overlay pressure on live otoscope video, time-aligned | Canvas compositing with adjustable video delay (§4.6) |
| R3 | Record the combined picture | `canvas.captureStream` + `MediaRecorder` (§4.8) |
| R4 | Export raw numbers for analysis | CSV with metadata header (§4.9) |
| R5 | Mark manoeuvres in the data | Event markers (§4.5) |
| R6 | Detect corrupted or lost data | Protocol 2: checksum + sequence number (§5) |
| R7 | Simulated data must never pass as patient data | Status line `mode=`, warnings in video, UI and CSV (§4.4) |
| R8 | No installation on the PC; data stays local | Single HTML file in Chrome/Edge; nothing is uploaded |

---

## 2. System overview

```
 ┌───────────────┐  tube   ┌──────────────┐  I2C   ┌──────────────────┐  USB (CDC serial)
 │ Nasal olive   │────────▶│ Pressure     │───────▶│ XIAO ESP32C3     │──────────────┐
 │ (+ filter)    │         │ sensor       │        │ firmware 1.0.0   │              │
 └───────────────┘         └──────────────┘        └──────────────────┘              ▼
                                                                         ┌────────────────────────┐
 ┌───────────────┐  USB (UVC video)                                      │ PC: Chrome / Edge      │
 │ Welch Allyn   │──────────────────────────────────────────────────────▶│ ear_pressure_recorder  │
 │ otoscope cam  │                                                       │ .html (Web Serial,     │
 └───────────────┘                                                       │ getUserMedia, Canvas,  │
                                                                         │ MediaRecorder)         │
                                                                         └───────────┬────────────┘
                                                                                     ▼
                                                                Downloads: .mp4/.webm, .csv, .png
```

- The patient is coupled to the electronics **pneumatically only** (air in a tube). That gives
  inherent galvanic isolation between patient and PC.
- The two USB devices are independent. The browser joins them on the PC's clock.

---

## 3. Firmware (ESP32-C3)

### 3.1 Platform

| Item | Value |
|---|---|
| Board | Seeed Studio XIAO ESP32C3 (RISC-V, 160 MHz, 4 MB flash) |
| Framework | Arduino on ESP-IDF, PlatformIO `espressif32` platform |
| PC link | Native USB-Serial/JTAG controller as CDC serial (`ARDUINO_USB_MODE=1`, `ARDUINO_USB_CDC_ON_BOOT=1`) |
| Sensor bus | I2C, 400 kHz, SDA = D4/GPIO6, SCL = D5/GPIO7 |

### 3.2 Build variants

`platformio.ini` defines two environments that differ only in the `SIMULATE` define:

| Environment | `SIMULATE` | Data source | Status line `mode=` |
|---|---|---|---|
| `simulate` | 1 | `simulatedPa()` – synthetic Valsalva + swallow every 16 s | `simulate` |
| `sensor` | 0 | `readPressurePa()` – real I2C sensor (**to be implemented**) | `sensor` |

`MODE_NAME` comes from the same `#if SIMULATE` that chooses the data source. A simulated build
therefore **cannot** report `mode=sensor`. That is the basis of requirement R7.

### 3.3 Sampling loop

`loop()` is a non-blocking, fixed-rate scheduler (no `delay()`):

```
every call:
  if micros() < nextUs: return                 (not due yet; wrap-safe signed compare)
  late = (micros() - nextUs) / period
  if late ≥ 2: seq += late; nextUs += late·period   (skip missed slots, no burst)
  nextUs += period                              (deadline-based: no long-term drift)
  thisSeq = seq++
  ms = millis(); pa = read (or simulate)
  if 1 s since last status: send status line
  if read failed: return                        (slot leaves a gap in seq)
  send "$thisSeq,ms,pa*CS"
```

Design decisions:

- **Deadline-based scheduling** (`nextUs += period`) keeps the average rate exact at
  `SAMPLE_HZ` = 100 Hz, regardless of jitter in each loop pass.
- **Skip instead of catch up.** Tests on the real board showed that the loop can stall (see §3.5).
  Catching up would send thousands of samples taken microseconds apart. Skipped slots still
  advance `seq`, so the PC sees them as missing rather than not knowing about them.
- **The timestamp is taken at acquisition** (`millis()` just before the read). The PC uses it to
  rebuild the true sample timing even though USB delivers lines in bursts (§4.3).
- **Failed reads are skipped**, not sent as zeros. A zero would look like real atmospheric pressure.

### 3.4 Output framing

All protocol lines go through `sendFramed(prefix, body)`:

1. The complete line `<prefix><body>*<CS>\r\n` is built in a 128-byte buffer.
   `CS = XOR(body)` as two uppercase hex digits.
2. If `Serial.availableForWrite()` is smaller than the line length, the line is **dropped as a
   whole** and the function returns `false`.
3. Otherwise it is written with one `Serial.write()` call.

`sendStatus()` builds `" fw=… proto=2 mode=… unit=Pa rate=100 sensor=…"` and sends it with prefix
`#`. It is sent at boot and then every `STATUS_INTERVAL_MS` (1000 ms), from inside the sample slot
so it does not disturb the timing.

### 3.5 USB behaviour found during testing

These measurements on the real board, with core 2.0.x and `setTxTimeoutMs(0)`, shaped the design:

| Observation | Consequence in the design |
|---|---|
| While no PC program reads the port, writes slow the loop to a few samples per minute | Check `availableForWrite()` before writing; skip missed slots |
| Closing the port with DTR/RTS asserted (the default for most programs) **resets the board** | Page handles device restarts (`seq` and `ms` going backwards) |
| Stale lines from the device TX buffer arrive when the port is opened | Page ignores the first 0.5 s after connecting (§4.2) |

### 3.6 Sensor interface (to implement)

| Function | Contract |
|---|---|
| `sensorBegin()` | Start I2C and initialise the sensor. Called once from `setup()`. |
| `readPressurePa(bool &ok)` | Return gauge pressure in **Pa** (relative to ambient). Set `ok = false` on any failure, including sensor status bits for stale data or a fault. Must finish well within one period (10 ms). |
| `countsToPa(...)` | Helper for the common linear transfer function `P = (count − outMin)·(pMax − pMin)/(outMax − outMin) + pMin`. |

When the sensor is implemented, also set `SENSOR_NAME` (reported in the status line and the CSV)
and bump `FW_VERSION`.

### 3.7 Simulator

`simulatedPa(t)` repeats a 16 s pattern: a Valsalva from 1.0 to 4.5 s (smoothstep ramps to
5000 Pa with a 1.3 Hz, 150 Pa wobble), and a swallow at 8.0–8.8 s (+1200 Pa then −900 Pa
half-sines). About ±20 Pa of noise is added. The browser's own simulator uses the same shape plus
a 40 Pa offset, to demonstrate auto-zero.

---

## 4. Web application

### 4.1 Structure

A single self-contained HTML file with no external dependencies. It runs in Chrome or Edge on a
desktop, from `file://` or any web server.

| Part | Content |
|---|---|
| `<style>` | Design tokens (CSS custom properties), layout grid, components |
| Markup | Header with status pills; video canvas; readouts; action and marker rows; session chart; settings panel; version dialog; hidden `<video>` |
| `<script>` | One IIFE in strict mode, organised in sections (below) |

| Script section | Responsibility |
|---|---|
| constants & helpers | `UNITS` table (Pa per unit, display decimals), `VERSION`, `now()` clock, `clamp` |
| state | `S` – all mutable runtime state; `CFG` – snapshot of the settings; `YR/YR2` – auto-range state |
| settings | `loadSettings` / `saveSettings` (localStorage key `earPressure.v1`), `readCfg` |
| data handling | `addSample`, timestamping, auto-zero, `parseLine`, `checkFrame`, `applyStatus`, `trackSeq`, `handleLine`, `zeroNow`, markers, source tracking |
| simulated sensor | `simPa`, `simTick`, `startSim`, `stopSim` |
| serial | `toggleSerial`, `readLoop`, `disconnectSerial` |
| camera | `openStream`, `listCameras`, `pickPreferred`, `startCamera`, `stopCamera` |
| drawing helpers | `niceTicks`, `autoRange`, `visibleExtent`, `plotTrace` |
| video overlay | `drawOverlay`, `drawComposite`, `drawSession` |
| recording / export | `startRec`, `stopRec`, `buildCSV`, `saveCSV`, `clearData` |
| UI refresh | `refreshUI` (DOM updates, 5 Hz) |
| main loop / wiring | `frame` (requestAnimationFrame), `init` (event handlers) |

### 4.2 Data path

```
Web Serial bytes
  └─ readLoop: TextDecoder (streaming) → split on '\n' → trim
       └─ handleLine
            ├─ ignored during the 0.5 s settle window after connect
            ├─ parseLine → data | status | legacy | comment | bad
            ├─ status  → applyStatus (unit, source, unlocks data)
            ├─ data    → (only after a status line) trackSeq → addSample
            ├─ legacy  → (only if the stream is not protocol 2) addSample
            └─ bad     → S.bad++
addSample(devMs, val)
  ├─ timestamp on the PC clock (§4.3)
  ├─ convert to Pa with the "Sensor sends" unit
  ├─ auto-zero accumulation (first 1 s of a stream)
  ├─ corr = (raw − zeroPa) × scale
  └─ append to S.tPc / S.tDev / S.raw / S.corr; update peak/lowest
```

**Storage:** four parallel arrays with the same index for one sample (`tPc` PC time in s,
`tDev` device ms, `raw` Pa before zero/scale, `corr` corrected Pa). `tPc` is kept strictly
increasing, so `idxAt(t)` can binary-search it in O(log n). At 100 Hz, an hour is 360 000 samples
per array, which is unproblematic.

### 4.3 Time base and clock alignment

- The single time base is `performance.now()/1000` ("PC time"). It is monotonic and never jumps
  when the system clock changes. Samples, markers and recording intervals all use it.
  Wall-clock time is derived only for export (`performance.timeOrigin`).
- **Device → PC clock mapping:** `tPc = deviceTime + devOffset`, where `devOffset` is the
  *smallest* `arrival − deviceTime` seen so far. The line that arrived with the least USB delay
  gives the best estimate. The offset is nudged up by 100 ppm of elapsed time per sample, so it
  can follow crystal drift (newer low-latency samples pull it down again).
- A device-time jump backwards of more than 0.5 s means the board restarted, and the estimate is
  reset.

### 4.4 Protocol handling and data provenance

- `parseLine` is a **pure function** (no state), which makes it easy to unit-test.
- **Status before data:** in a protocol-2 stream, data lines are dropped until the first valid
  status line. The unit and the simulate/sensor mode are therefore known before anything is
  stored. That costs at most about 1 s of data after connecting.
- **Unit:** `applyStatus` sets "Sensor sends" to the reported unit. An unknown unit blocks the
  data and shows an error.
- **Source tracking:** `S.source` is the current source (`sensor`, `simulated (firmware)`,
  `simulated (page)`, `unknown (legacy firmware)`). `S.sources` collects every source that
  contributed to the session. A change of source during a session adds an automatic marker.
- **Simulated-data warnings** (any simulated source in `S.sources`):

| Where | Simulated data streaming now | Simulated data earlier in session |
|---|---|---|
| Video canvas (recorded) | Red frame + solid banner "SIMULATED DATA — not a patient measurement" | Banner "Session contains SIMULATED data" |
| Sensor pill | Red "SIMULATED (firmware/page)" | – |
| Session chart header | "… · contains SIMULATED data" | same |
| CSV | First line `# WARNING,SIMULATED DATA…`, `simulated_data,YES`, `data_source` | same |

  The video warning is drawn last in `drawOverlay` and does not depend on the overlay checkboxes.

- **Link quality:** `S.good` (accepted), `S.bad` (rejected lines), `S.lost` (from `seq` gaps).
  Shown in the pill (% lost), under Sensor > Link, and in the CSV header. They are reset by
  "Clear data".

### 4.5 Zero, scale and markers

- **Auto-zero** (if enabled): the mean of the first 1 s of a new stream becomes `zeroPa`; the
  samples from that second are recomputed ("backfilled").
- **Zero now** (button / `Z`): mean of the last 0.5 s. It applies to *future* samples only.
- **Scale factor:** gain applied when a sample is stored.
- **Markers:** `{t: PC time, label}` at the moment of the key press or click. Shown as dashed
  lines in both charts; in the CSV, a marker is attached to the next sample row.

### 4.6 Rendering

- `frame()` runs on `requestAnimationFrame`:
  - composite canvas every frame;
  - session chart every 150 ms;
  - DOM status every 200 ms.
- **Composite canvas:** the camera frame is drawn from a hidden `<video>`, with optional
  mirror/flip as a canvas transform. Its size follows the camera resolution, but is frozen while
  recording.
- **Overlay:** reading (top left), session time / label / REC dot (top right), scrolling trace
  (bottom), simulated-data warning. All sizes are designed for a 720 px high frame, scaled by
  `u = h/720 × Size`.
- **Video delay:** the overlay shows data at `now − delay`, so pressure lines up with the camera's
  latency. The readout strip below the video shows the latest data.
- **`plotTrace`** is shared by both charts:
  - recording shading, time grid, value grid ("nice" 1-2-5 ticks), markers, trace;
  - with more than 2 samples per pixel it uses **min/max decimation per pixel column**, so spikes
    stay visible.
- **Auto Y-range:** always includes 0 and has a minimum span of 1333 Pa (about 10 mmHg), with 8 %
  padding. It grows at once and shrinks gradually.

### 4.7 Camera

`getUserMedia` with soft constraints (the selected resolution, 30 fps). After permission is
granted, the device list is read again with real names. With "Default camera" selected, a device
whose name matches `welch|allyn|macroview|otoscop|usb video` is preferred. Unplugging is detected
via `track.onended`.

### 4.8 Recording

`canvas.captureStream(30)` → `MediaRecorder`:
- format: the first supported of MP4/H.264 High, MP4/H.264 Baseline, MP4, WebM VP9, VP8, WebM;
- 8 Mbit/s, 1 s chunks.

Chunks are kept in memory and downloaded on stop as `ear_pressure_<stamp>.mp4|webm`. Recording
intervals are kept in `S.recs` for chart shading and the CSV `recording_time_s` column.
Limitations (RAM growth, frozen frames in a hidden tab) are listed in REVIEW.md §2.2–2.3.

### 4.9 CSV export

```
[# WARNING,SIMULATED DATA - not a patient measurement]     only if simulated data
# app,…  # exported,…  # session_start,…  # duration_s,…  # samples,…  # mean_rate_Hz,…
# sensor_unit,…  # display_unit,…  # scale_factor,…  # zero_offset_Pa,…  # video_delay_ms,…
# label,…  # markers,…  # recordings,…  # simulated_data,…  # data_source,…  # firmware,…
# sensor,…  # protocol,…  # rejected_lines,…  # missing_samples,…
time_s,device_ms,raw_Pa,pressure_Pa,pressure_<unit>,recording_time_s,marker
…one row per sample…
```

- UTF-8 with BOM and CRLF line endings, for Excel.
- "Swedish" variant: `;` as separator and decimal comma (header included).
- `zero_offset_Pa` and `scale_factor` are the values *at export*.

### 4.10 Settings and persistence

The settings-panel controls listed in `PERSIST` are stored in `localStorage` (`earPressure.v1`)
on every change and restored at start. Samples, markers and video live only in memory: closing the
tab loses them, and a "Leave site?" prompt appears while there is unsaved data or a recording.

---

## 5. Interface specification – serial protocol 2

| Line | Format | Example |
|---|---|---|
| Data | `$<seq>,<ms>,<pa>*<CS>` | `$3901,39026,19.00*13` |
| Status | `# fw=<v> proto=2 mode=<simulate\|sensor> unit=<unit> rate=<Hz> sensor=<name>*<CS>` | `# fw=1.0.0 proto=2 mode=simulate unit=Pa rate=100 sensor=none*61` |
| Comment | `# <text>` (no `fw=`) | `# SandelinsEarPressure ready` |
| Legacy (accepted) | `<ms>,<value>` or `<value>` | `123456,512.37` |

- `seq`: uint32 counter that advances by 1 per sample slot, sent or not. A backwards jump means a
  device restart.
- `ms`: `millis()` at acquisition.
- `pa`: gauge pressure in Pa, 2 decimals.
- `CS`: XOR of all characters between the first character and `*`, two uppercase hex digits.
- Status repeats every 1 s. `unit` must be a key of the page's `UNITS` table.
- Lines end in `\r\n`; the receiver trims whitespace.

---

## 6. Versioning

| Item | Where | Rule |
|---|---|---|
| Firmware | `FW_VERSION` in `main.cpp` | Bump on any behaviour change; reported in the status line and the CSV |
| Web app | `VERSION` / `RELEASED` in the script, and the header comment | Bump on functional changes; shown in the footer, the Version dialog and the CSV |
| Protocol | `proto=` in the status line | Bump on any incompatible line-format change |

---

## 7. Verification performed (2026-11-15)

| Test | Result |
|---|---|
| Build both PlatformIO environments | Pass |
| Real board, simulate build: 2.5 s capture, checksum and `seq` check | 254/254 lines valid, 0 gaps |
| Real board: open/close cycles after idle periods (pyserial) | 100.0 Hz, 0 missing after settle; no bursts |
| Parser unit test: 17 395 real board lines plus 15 corrupted, truncated, merged and legacy cases | All pass |
| Headless Edge end-to-end with a fake Web Serial port (stale lines, 1 bad line, 5-sample gap), simulate and sensor modes | 1 rejected, 5 missing, correct zero, red warnings only in simulate mode, CSV header correct |
| Comments-only edits: comment-stripped token comparison against the original | Identical |

Not yet verified: Web Serial through Chrome's port picker with the real board (needs a user
click), the real sensor, and the Welch Allyn camera.
