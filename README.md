# SandelinsEarPressure

A small microcontroller streams nasal pressure over USB serial to a browser page that shows,
records and overlays it on the otoscope video. Two hardware options use the same serial format,
so the page works with either:

| Option | Board | Sensor | Rate | Firmware | Environments |
|---|---|---|---|---|---|
| Simple (analog) | Arduino Nano (5 V) | Honeywell SSCDRRN001PDAA5, ±1 psi, analog, on A0 | 50 Hz | `src/nano/main.cpp` | `nano_sensor`, `nano_simulate` |
| Digital | Seeed XIAO ESP32C3 | I2C sensor (driver to be written) | 100 Hz | `src/main.cpp` | `sensor`, `simulate` |

```
platformio.ini                   build environments (all four)
src/main.cpp                     firmware, XIAO ESP32C3
src/nano/main.cpp                firmware, Arduino Nano + analog sensor
web/ear_pressure_recorder.html   the PC side (open in Chrome or Edge)
```

## Documentation

- [docs/User_Manual.docx](docs/User_Manual.docx) – operator manual (setup, recording a session, settings, troubleshooting)
- [docs/User_Guide_Slides.pptx](docs/User_Guide_Slides.pptx) – short slide guide with screenshots: hardware, USB driver, each part of the control panel (rebuild with [tools/slides/](tools/slides/))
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

## Wiring – Arduino Nano + SSCDRRN001PDAA5 (analog)

Diagram: [docs/diagrams/nano-analog-wiring.svg](docs/diagrams/nano-analog-wiring.svg)

| Nano pin | Connects to |
|---|---|
| 27 (+5V) | Sensor pin 2 (Vs), with 100 nF to GND at the sensor |
| 19 (A0)  | Sensor pin 3 (Vout) through 1 kΩ, with 1 µF from A0 to GND |
| 29 (GND) | Sensor pin 4 (GND) |
| 18 (AREF) | not connected (the ADC uses the 5 V supply as reference: ratiometric) |

Nose → tube with Nafion drying section → filter → port P1; port P2 open to room air.
**Check the sensor pinout in the Honeywell datasheet before powering up.**

### USB driver for the Nano (CH340)

Most Nano clones (including ours) use a **CH340** USB-to-serial chip instead of the FTDI chip on
original Nanos.

1. Plug in the Nano and open **Device Manager** (right-click Start) → **Ports (COM & LPT)**.
2. If it shows **USB-SERIAL CH340 (COMx)**, the driver is already installed (Windows 10/11
   usually installs it automatically). Note the COM number.
3. If it instead shows **USB2.0-Serial** with a yellow warning triangle under *Other devices*,
   download **CH341SER.EXE** from the chip maker WCH:
   <https://www.wch-ic.com/downloads/CH341SER_EXE.html>, run it, click **INSTALL**
   (needs administrator rights), then unplug and re-plug the Nano.
4. Check that Device Manager now shows **USB-SERIAL CH340 (COMx)** (USB ID `1A86:7523`).

- **Linux:** driver built in (`ch341`); add yourself to the `dialout` group for port access.
- **macOS:** recent versions include a driver; otherwise install WCH's *CH34x* macOS driver.
- **No new device at all:** try another USB cable. Many cables carry only power.
- In the web page's port picker, choose the port named *USB-SERIAL CH340*.

### Uploading

Upload with the `nano_sensor` environment. If the upload fails with "not in sync", the Nano has
the new bootloader: change `board` in the `[nano]` section of `platformio.ini` to
`nanoatmega328new`. The page's baud rate must be 115200 (the default).

## Wiring – XIAO ESP32C3 (I2C)

| XIAO ESP32C3 | Sensor |
|--------------|--------|
| D4 (GPIO6)   | SDA    |
| D5 (GPIO7)   | SCL    |
| 3V3          | VCC (check the sensor's voltage range) |
| GND          | GND    |

## Serial format (protocol 2)

```
$<seq>,<ms>,<pressure_Pa>*<CS>                                     one line per sample (100 Hz ESP32, 50 Hz Nano)
# fw=1.0.0 proto=2 mode=simulate unit=Pa rate=100 sensor=none*<CS>  status, once per second
```

- `CS` = XOR of all characters between the first character and `*`, as two hex digits
  (NMEA style). Lines with a wrong checksum are rejected and counted by the page.
- `seq` advances by one for every sample slot, so the page counts missing samples from gaps.
- The status line tells the page whether the data are **simulated** (red frame and banner in the
  video, red status pill, `WARNING` line in the CSV) and which unit is sent ("Sensor sends" is set
  automatically). Data are only stored after the first status line has arrived.
- The Nano firmware sends the pressure in **cmH2O** (`unit=cmH2O`); the ESP32 firmware sends Pa.
  The page reads the unit from the status line, so no setting is needed.
- Older firmware sending `milliseconds,pressure` (or a bare value) is still accepted.
- Other lines starting with `#` are ignored.

## Troubleshooting

- **Nano: no COM port appears / "USB2.0-Serial" with a warning:** install the CH340 driver
  (see *USB driver for the Nano* above).
- **Nano upload fails with esptool errors:** an ESP32 environment (`simulate`/`sensor`) is selected;
  pick `nano_sensor` or `nano_simulate`. Close the web page first so the COM port is free.
- **Nano: page shows "no data" or garbage:** check that the page's baud rate is 115200.
- **Nano: data start 1–2 s after connecting:** normal; opening the port resets the Nano.
- **Board not found for upload (XIAO):** hold the BOOT button while plugging in the USB cable,
  upload, then replug normally.
- **Serial port number changes after upload:** normal for native USB on the C3.
- **Browser can't open the port:** close PlatformIO's Serial Monitor first; only one
  program can hold the port.
- **Board restarts when a program closes the port:** normal for the ESP32-C3's built-in USB
  (DTR/RTS handling). The page notices the restart and carries on.
- **The first ~0.5 s after connecting is ignored** on purpose: that window can contain a partial
  line and stale lines from the board's USB buffer.
