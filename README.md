# SandelinsEarPressure

ESP32-C3 (Seeed Studio XIAO ESP32C3) streams pressure over USB serial to a browser page
that shows, records and overlays it on the otoscope video.

```
platformio.ini        build environments (simulate / sensor)
src/main.cpp          firmware
web/ear_pressure_recorder.html   the PC side (open in Chrome or Edge)
```

## Documentation

- [docs/User_Manual.docx](docs/User_Manual.docx) – operator manual (setup, recording a session, settings, troubleshooting)
- [docs/DESIGN.docx](docs/DESIGN.docx) – design description, readable narrative version with diagrams
- [docs/DESIGN.md](docs/DESIGN.md) – design description, code-level reference (firmware, web app, serial protocol)
- [docs/diagrams/](docs/diagrams/) – system overview, firmware loop and web-app data flow as SVG and editable draw.io files
- [REVIEW.md](REVIEW.md) – known weaknesses and planned improvements

## Quick start

1. Open this folder in VS Code (PlatformIO IDE extension installed).
2. Plug in the XIAO ESP32C3 with a USB cable.
3. Select the **simulate** environment (status bar, bottom) and click **Upload**.
4. Open `web/ear_pressure_recorder.html` in Chrome or Edge, click **Connect sensor**,
   pick the XIAO. A fake Valsalva appears every 16 s.
5. When the real sensor is wired up: implement `sensorBegin()` and `readPressurePa()` in
   `src/main.cpp`, switch to the **sensor** environment and upload.

## Wiring (I2C)

| XIAO ESP32C3 | Sensor |
|--------------|--------|
| D4 (GPIO6)   | SDA    |
| D5 (GPIO7)   | SCL    |
| 3V3          | VCC (check the sensor's voltage range) |
| GND          | GND    |

## Serial format (protocol 2)

```
$<seq>,<ms>,<pressure_Pa>*<CS>                                     one line per sample, 100 Hz
# fw=1.0.0 proto=2 mode=simulate unit=Pa rate=100 sensor=none*<CS>  status, once per second
```

- `CS` = XOR of all characters between the first character and `*`, as two hex digits
  (NMEA style). Lines with a wrong checksum are rejected and counted by the page.
- `seq` advances by one for every sample slot, so the page counts missing samples from gaps.
- The status line tells the page whether the data are **simulated** (red frame and banner in the
  video, red status pill, `WARNING` line in the CSV) and which unit is sent ("Sensor sends" is set
  automatically). Data are only stored after the first status line has arrived.
- Older firmware sending `milliseconds,pressure` (or a bare value) is still accepted.
- Other lines starting with `#` are ignored.

## Troubleshooting

- **Board not found for upload:** hold the BOOT button while plugging in the USB cable,
  upload, then replug normally.
- **Serial port number changes after upload:** normal for native USB on the C3.
- **Browser can't open the port:** close PlatformIO's Serial Monitor first; only one
  program can hold the port.
- **Board restarts when a program closes the port:** normal for the ESP32-C3's built-in USB
  (DTR/RTS handling). The page notices the restart and carries on.
- **The first ~0.5 s after connecting is ignored** on purpose: that window can contain a partial
  line and stale lines from the board's USB buffer.
