# SandelinsEarPressure

ESP32-C3 (Seeed Studio XIAO ESP32C3) streams pressure over USB serial to a browser page
that shows, records and overlays it on the otoscope video.

```
platformio.ini        build environments (simulate / sensor)
src/main.cpp          firmware
web/ear_pressure_recorder.html   the PC side (open in Chrome or Edge)
```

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

## Serial format

One line per sample: `milliseconds,pressure_in_Pa`. Lines starting with `#` are ignored.

## Troubleshooting

- **Board not found for upload:** hold the BOOT button while plugging in the USB cable,
  upload, then replug normally.
- **Serial port number changes after upload:** normal for native USB on the C3.
- **Browser can't open the port:** close PlatformIO's Serial Monitor first; only one
  program can hold the port.
