# Code review – SandelinsEarPressure (2026-11-15)

Scope: `platformio.ini`, `src/main.cpp`, `web/ear_pressure_recorder.html` (v1.1.0).
Ordered by priority. Items marked **[done]** were fixed in this pass; the rest are proposals.

---

## 1. Must fix / blocking

### 1.1 Project layout – **[done]**
`main.cpp` was in the project root. PlatformIO only compiles `src/`, so neither environment
would build. Moved to `src/main.cpp` and the page to `web/` (the layout the README already
describes). Removed `_.gitignore` (same as `.gitignore` apart from line endings) and the root
`extensions.json` (the active one is in `.vscode/`). `files (1).zip` is a byte-identical copy of
the original files and can be deleted. Both `simulate` and `sensor` now build.

### 1.2 The real sensor is not implemented
`readPressurePa()` always returns `ok=false`, so the `sensor` build sends **no data at all**.
Choosing the sensor:
- Full scale: a forceful Valsalva can go well above 40 mmHg (5.3 kPa). Choose a
  differential/gauge sensor of roughly ±7…±15 kPa with a burst rating far above that
  (a sneeze or cough into the line). Examples worth evaluating: TE MS4525DO (±1 or ±2 psi),
  Honeywell ABP2/HSC series in a suitable mbar range.
- Use a part with status bits (stale/fault) and check them in `readPressurePa()`.
- Add I2C error recovery: re-run `Wire.begin()` after N consecutive failures, so a glitch
  doesn't leave the stream silent for the rest of the session.

### 1.3 Simulated data can pass as real patient data – **[done: firmware 1.0.0 / page 1.3.0]**
Implemented as proposed: a checksummed status line every second; a red frame and banner drawn
into the video (cannot be switched off, so it is recorded); a red status pill; a `WARNING` line
plus `simulated_data`/`data_source` in the CSV header; "Sensor sends" set from the reported unit.
An automatic marker is added when the source changes during a session.

Original finding:
If the `simulate` firmware is flashed by mistake (or `SIMULATE` is undefined, which defaults
to 1), the page shows **"connected"** with a plausible waveform. Nothing in the CSV or the video
shows that the data is fake.
**Fix:** have the firmware send a status line every ~2 s, e.g.
`# fw=1.0 mode=simulate unit=Pa rate=100 sensor=MS4525DO-2psi`. The page then parses it and
shows a red "SIMULATED" banner in the overlay and the CSV. It can also set "Sensor sends"
automatically, which removes the next risk (1.4).

### 1.4 Calibration settings can be changed mid-recording without any trace
- Changing **Sensor sends** or **Scale factor** while data streams mixes units or gains in the
  stored data. `raw_Pa` is stored *after* unit conversion, and `corr` uses the scale in effect
  at that moment. Only the auto-zero backfill uses the new scale.
- **Zero now** shifts all following samples, but the CSV has no record of when the offset
  changed, so the step in the data looks like a physiological change.
- **Fix:** lock the Calibration controls while a source is active (or store true raw values and
  recompute), and log every zero/scale change as an automatic marker plus a metadata row.

### 1.5 Auto-zero silently trusts the first second
Auto-zero assumes the line is open to air for 1 s after connecting. If the olive is already in
the nose, or the patient swallows, the whole session is offset. **Fix:** reject the auto-zero
if the noise during that second is too high, or if the offset is outside the sensor's typical
range. Show the zero offset in the overlay or CSV header.

---

## 2. Data integrity and loss

### 2.1 Fragile line parsing – **[done: protocol 2]**
Data lines are now `$<seq>,<ms>,<pa>*<CS>`. The page rejects bad checksums, counts missing
samples from `seq` gaps, requires exactly 1–2 fields for legacy lines, and ignores the first
0.5 s after connecting (partial and stale lines). Counts are shown under Sensor > Link and in
the CSV header.

Testing on the real board also showed why this matters: while no program was reading the port,
the old firmware's writes slowed the loop to a few samples per minute. On reconnect it then sent
the whole backlog as a burst of thousands of samples (about 4,600 after 46 s). The firmware now
writes a line only if it fits completely in the TX buffer, and skips missed sample slots instead
of bursting (see 3).

Original finding:
`Serial.setTxTimeoutMs(0)` (right choice for not stalling the sampler) means a full TX buffer
can **truncate** a line, and the first line after connecting is often partial anyway. The parser
splits on `,;` and whitespace and takes the first two numbers, so:
- `123456,5` followed by `123466,512.37` merges into `123456,5123466,512.37` and is stored
  as **5 123 466 Pa**. The auto Y-range jumps, and peak is ruined until reset.
- A decimal-comma line `123456,512,37` is read as 512 Pa without any error.

**Fix:** firmware sends a sequence number and a short checksum, e.g.
`$<seq>,<ms>,<pa>*<xor-hex>`. The page accepts only well-formed lines, counts dropped and missing
samples (`seq` gaps), and shows the loss rate in the Sensor pill. At minimum: require exactly
2 fields, reject values outside the sensor range, and reject device times that jump by more
than ~1 s.

### 2.2 Everything lives in browser memory
- Video chunks are kept in RAM until Stop: 8 Mbit/s ≈ **3.6 GB per hour**. A long session can
  crash the tab and lose both video and data.
- Samples and markers are not autosaved. A crash, a reload, or a closed laptop lid loses the
  session; the "Leave site?" warning only covers deliberate closing.

**Fix:** use the File System Access API. Ask for a session folder once (`showDirectoryPicker`),
then stream video chunks to `session_x.mp4` as they arrive and append CSV rows every few seconds.
That gives no RAM growth and almost no loss on a crash. Keep the current download path as a
fallback.

### 2.3 Recording freezes when the tab is hidden
Drawing is driven by `requestAnimationFrame`, which stops when the tab is hidden or minimised. The
recorded video then freezes, while the pressure data keeps coming. **Fix:** draw from
`video.requestVideoFrameCallback` and fall back to a timer while `document.hidden`. At minimum,
warn when the page is hidden during a recording.

### 2.4 CSV lacks metadata – **[partly done in v1.2.0]**
v1.2.0 adds `#` header lines to the CSV: app version, export time, wall-clock session start,
duration, sample count, mean rate, units, scale, zero offset, video delay, label, marker and
recording counts. Zero offset and scale are the values *at export*; changes during the session
are still not logged (see 1.4). Firmware version, sensor model, and a shared base name for the
CSV and video are still open.

Originally not recorded anywhere: absolute start date/time (wall clock), zero offset (and its changes),
scale, input unit, video delay, app/firmware version, sensor model, label, measured sample rate.
The file name uses the *save* time, not the session start. **Fix:** add `#` header lines or a
sidecar `session.json`, and give the CSV and the video the same base name.

---

## 3. Firmware details (`src/main.cpp`)

- **[done]** Catch-up bursts and banner loss are fixed (see 2.1 and 1.3).
- **Catch-up bursts (original):** after a stall, `nextUs += period` makes the loop take samples back-to-back
  until it has caught up. Better: if more than ~2 periods behind, set `nextUs = micros()` and
  report the skip in a `#` line.
- **Banner is lost:** `# ready` is sent at boot, before the PC opens the port. The periodic
  status line from 1.3 fixes this.
- **Platform not pinned:** `platform = espressif32` can change with any PlatformIO update. Pin it
  once things work (e.g. `espressif32@6.9.0`).
- Consider a watchdog (`esp_task_wdt`) so a hung I2C bus resets the board instead of going silent.
  The page already handles device resets (`devOffset` re-estimate).

---

## 4. Clinical workflow and features

- **Video ↔ pressure sync** relies on the manual "Video delay" slider, and the delay differs per
  camera and resolution. Idea: an LED on an ESP32 GPIO that the firmware flashes while sending
  `#sync`. Point the otoscope at it once; the page detects the brightness jump in the video and
  sets the delay automatically.
- **Marker timing:** markers use the moment of the key press. A clinician reacting to the
  *video* is reacting ~150 ms late. Consider an option to shift markers by the video delay.
  Markers cannot be edited or deleted (add undo, or click a marker in the session chart to edit).
- **Per-manoeuvre analysis:** peak is session-wide since the last reset. Useful additions:
  auto-reset at each marker; a per-marker summary (peak, time to peak, duration above a
  threshold, pressure-time integral) shown in a table and exported.
- **Audio track:** optionally add the microphone to the recording (patient feedback, "pop",
  verbal annotations).
- **Auto-reconnect:** use `navigator.serial.getPorts()` and the `connect` event to reopen a
  previously granted port after a replug. Also close the port on "connection lost" (today the
  stale `S.port` is left open).
- **Otoscope button:** check whether the Welch Allyn capture button shows up as a key press or HID
  event. If it does, map it to Snapshot or Mark.

---

## 5. Minor / cosmetic

- Overlay Y-axis: top labels overlap ("10" over "8") when the range is small. Visible with no data.
- Changing camera resolution *during* a recording stretches the image (the canvas size is frozen
  but `drawImage` fills it). Keep the aspect ratio or block the change while recording.
- `stopCamera(silent)`: the parameter is unused.
- `avgAtIdx` caps at 1000 samples. With a faster (1 kHz) sensor, readout averaging is silently
  limited to 1 s.
- The overlay readout uses delayed data (matches video) while the readout strip below uses the
  latest data. Deliberate, but worth a tooltip, since the two numbers differ during fast changes.

---

## 6. Safety, hygiene and privacy

- Pneumatic coupling (tube to sensor) gives inherent galvanic isolation from the patient.
  Keep it that way: no conductive parts in the patient path.
- Put a hydrophobic/bacterial filter between the nasal olive and the sensor (hygiene, and it
  protects the sensor from moisture); use single-use olives.
- The laptop, otoscope camera and sensor together form a system. For anything beyond bench or
  research use, the usual medical-electrical system considerations apply (e.g. IEC 60601-1
  clause 16, mains-powered laptop near the patient).
- The label is burned into the video, and files land unencrypted in Downloads. Keep patient
  identifiers out of labels and file names, or handle the files according to your data-protection
  rules.

---

## 7. Housekeeping

- The folder is not a git repository: `git init` and commit, so changes like these are reviewable.
- For the web page: the pure functions (`handleLine`, `addSample` timestamping, `buildCSV`,
  `niceTicks`) are easy to unit-test once moved into a separate `app.js`. Optional; the
  single-file design is convenient for deployment.
