/*
  ============================================================================
  SandelinsEarPressure - ESP32-C3 pressure streamer (firmware)
  Board: Seeed Studio XIAO ESP32C3
  ============================================================================

  PURPOSE
  -------
  Reads a (nasal) pressure sensor at a fixed rate and streams every sample to
  the PC over the board's native USB serial port. The PC side is the browser
  page web/ear_pressure_recorder.html, which reads the stream with the Web
  Serial API, overlays it on the otoscope video and records/exports it.

  WIRE FORMAT (one text line per sample, terminated by "\r\n" from println)
  -----------
      <milliseconds since boot>,<gauge pressure in Pa with 2 decimals>

  e.g.  "123456,512.37"

  * The millisecond timestamp is taken when the sample is acquired, so the
    browser can reconstruct accurate sample timing even if USB delivers lines
    in bursts (the page estimates the device-to-PC clock offset from it).
  * 115200 baud is configured, but the baud rate is ignored by native USB CDC
    (data moves at USB full-speed regardless); it is harmless to keep.
  * Lines starting with '#' are treated as comments/status by the page and are
    not plotted. Use them for banners, diagnostics, etc.

  BUILD ENVIRONMENTS (selected in platformio.ini)
  ------------------
    simulate : generates a fake Valsalva + swallow every 16 s, so the whole
               PC-side chain can be tested with no sensor connected.
    sensor   : reads the real I2C sensor; implement sensorBegin() and
               readPressurePa() below for the chosen part.

  WIRING (I2C)
  ------------
  XIAO ESP32C3 default I2C pins: SDA = D4 (GPIO6), SCL = D5 (GPIO7).
  ============================================================================
*/

#include <Arduino.h>   // Arduino core for ESP32: Serial, millis(), micros(), random(), PI ...
#include <Wire.h>      // I2C driver used to talk to the pressure sensor

// ---------------------------------------------------------------------------
// Compile-time switch between simulated and real sensor.
// platformio.ini passes -DSIMULATE=0 or -DSIMULATE=1. If the file is compiled
// without that flag (e.g. a different build setup), fall back to simulation so
// the device still produces a recognisable waveform instead of nothing.
// ---------------------------------------------------------------------------
#ifndef SIMULATE
#define SIMULATE 1
#endif

// Sample rate in Hz. Equalisation manoeuvres (Valsalva, Toynbee, Frenzel,
// swallowing) have their energy well below ~10 Hz, so 50-100 Hz gives plenty
// of time resolution. The period is derived from this in loop():
// 1 000 000 us / 100 Hz = 10 000 us between samples.
#define SAMPLE_HZ 100          // 50-100 Hz is plenty for equalization maneuvers

/* ------------------------------------------------------------------ */
/* Sensor-specific part. Return pressure in PASCAL (gauge, relative to  */
/* the room) and set ok=false if the read failed.                       */
/* ------------------------------------------------------------------ */

// Helper for digital sensors with a transfer function of the form
//   P = (count - outMin) * (pMax - pMin) / (outMax - outMin) + pMin
// Take outMin/outMax/pMin/pMax from YOUR sensor's datasheet.
//
// This is the usual linear transfer function for digital-output pressure
// sensors (Honeywell ABP/ABP2/HSC, TE/Measurement Specialties, etc.):
//   count  : raw ADC value read from the sensor
//   outMin : count at the minimum rated pressure (often 10% of full scale)
//   outMax : count at the maximum rated pressure (often 90% of full scale)
//   pMinPa : minimum rated pressure, converted to Pa (negative for +/- parts)
//   pMaxPa : maximum rated pressure, converted to Pa
// Returns the linearly interpolated pressure in Pa.
float countsToPa(float count, float outMin, float outMax, float pMinPa, float pMaxPa) {
  return (count - outMin) * (pMaxPa - pMinPa) / (outMax - outMin) + pMinPa;
}

// One-time sensor initialisation, called from setup().
void sensorBegin() {
  // Start the I2C peripheral as bus master on the board's default pins.
  Wire.begin();                // default pins of the XIAO ESP32C3: SDA=GPIO6, SCL=GPIO7
  // Fast-mode I2C (400 kHz). Most pressure sensors support this; it keeps a
  // read short so it fits comfortably inside the 10 ms sample period.
  // Drop to 100000 if the wiring is long or the sensor only supports standard mode.
  Wire.setClock(400000);
  // TODO: sensor-specific init (reset, mode, averaging, ...)
}

// Reads one pressure sample.
//   ok (out) : set to true if a valid reading was obtained, false otherwise.
//   return   : gauge pressure in Pa (relative to ambient). Value is ignored
//              by the caller when ok == false.
//
// NOTE: until this is implemented, the "sensor" build sends NO data lines at
// all (only the "# ... ready" banner), because ok is always false and loop()
// skips failed reads. The browser will then warn "no numeric lines".
float readPressurePa(bool &ok) {
  // TODO: replace with the real sensor read, for example:
  //
  //   Wire.requestFrom(SENSOR_ADDR, 2);
  //   if (Wire.available() < 2) { ok = false; return 0; }
  //   uint16_t counts = (Wire.read() << 8) | Wire.read();
  //   ok = true;
  //   return countsToPa(counts, OUT_MIN, OUT_MAX, P_MIN_PA, P_MAX_PA);
  //
  // (Many sensors also return 2 status bits in the top of the first byte;
  //  mask them off and check them for "stale data" / "fault" before use.)
  //
  // Or use the manufacturer's library (add it under lib_deps in platformio.ini).
  ok = false;
  return 0;
}

/* ------------------------------------------------------------------ */
/* Simulated Valsalva + swallow, same shape as the web page's simulator */
/* ------------------------------------------------------------------ */

// Classic "smoothstep" easing: maps x in [0,1] to a smooth S-curve in [0,1]
// with zero slope at both ends (3x^2 - 2x^3). Inputs outside [0,1] are
// clamped first. Used to make the simulated pressure ramps look physiological
// rather than having sharp corners.
static float smoothstep01(float x) {
  if (x < 0) x = 0;
  if (x > 1) x = 1;
  return x * x * (3 - 2 * x);
}

// Returns a simulated gauge pressure in Pa for time t (seconds since boot).
// The pattern repeats every 16 s:
//   1.0 - 4.5 s : Valsalva. Ramps up to ~5000 Pa (~37.5 mmHg) over 0.8 s,
//                 holds with a 1.3 Hz, 150 Pa wobble (1.8-3.9 s) to mimic the
//                 unsteadiness of a real manoeuvre, then ramps back down over
//                 0.6 s starting at 3.9 s.
//   8.0 - 8.3 s : swallow, positive phase: half-sine up to +1200 Pa.
//   8.3 - 8.8 s : swallow, negative phase: half-sine down to -900 Pa.
//   otherwise   : 0 Pa (plus noise).
// About +/-20 Pa of uniform random noise is added to every sample.
// Unlike the browser simulator, no constant offset is added here, so the
// page's auto-zero will measure close to 0 Pa.
float simulatedPa(float t) {
  // p = position within the current 16 s cycle; v = noise-free pressure.
  float p = fmodf(t, 16.0f), v = 0;
  if (p >= 1.0f && p < 4.5f) {
    // Valsalva: product of a rising and a falling smoothstep gives a plateau.
    float up = smoothstep01((p - 1.0f) / 0.8f);
    float down = 1 - smoothstep01((p - 3.9f) / 0.6f);
    v = 5000.0f * up * down;
    // Wobble during the plateau. Uses absolute t, not p, which is fine for
    // a cosmetic effect.
    if (p > 1.8f && p < 3.9f) v += 150.0f * sinf(2 * PI * 1.3f * t);
  } else if (p >= 8.0f && p < 8.3f) {
    // Swallow, first (positive) half-sine over 0.3 s.
    v = 1200.0f * sinf(PI * (p - 8.0f) / 0.3f);
  } else if (p >= 8.3f && p < 8.8f) {
    // Swallow, second (negative) half-sine over 0.5 s.
    v = -900.0f * sinf(PI * (p - 8.3f) / 0.5f);
  }
  // random(a, b) returns an integer in [a, b), i.e. -20..+20 here.
  return v + (float)random(-20, 21);
}

/* ------------------------------------------------------------------ */
/* Arduino entry points                                                 */
/* ------------------------------------------------------------------ */

// Runs once after reset/power-up.
void setup() {
  // Open the USB CDC serial port. With ARDUINO_USB_CDC_ON_BOOT=1 (set in
  // platformio.ini) "Serial" is the native USB port, not a UART pin pair.
  Serial.begin(115200);
  // With the default timeout, Serial.print() blocks while waiting for the PC
  // to read data. That would freeze sampling whenever the browser page is
  // closed. A timeout of 0 makes writes non-blocking: data is dropped
  // instead when nobody is listening.
  // Side effect: if the TX buffer is ever full, a line can be partly written,
  // so the receiver must be robust against truncated/merged lines.
  Serial.setTxTimeoutMs(0);    // don't stall the sampling loop when no PC is listening
  sensorBegin();
  // Banner line. Starts with '#', so the page shows it as "last line
  // received" but does not try to plot it. It is usually missed because the
  // PC has not opened the port yet when it is sent.
  Serial.println("# SandelinsEarPressure ready");
}

// Called repeatedly by the Arduino core. Implements a fixed-rate sampler
// without delay(): it returns at once until the next sample is due.
void loop() {
  // Time (in micros()) at which the next sample is due. "static" keeps the
  // value between calls; it is initialised once, on the first call.
  static uint32_t nextUs = micros();
  // The signed difference handles micros() wrapping around every ~71.6 min:
  // (int32_t)(a - b) < 0 means "a is before b" even across the wrap.
  if ((int32_t)(micros() - nextUs) < 0) return;      // not time for the next sample yet
  // Schedule the next sample relative to the previous deadline rather than
  // "now", so timing errors do not accumulate (no long-term rate drift).
  // If the loop ever falls far behind (e.g. a slow I2C read), samples are
  // then taken back-to-back until the schedule has caught up.
  nextUs += 1000000UL / SAMPLE_HZ;

  // Acquisition timestamp sent with the sample (ms since boot; wraps after
  // ~49.7 days, which is irrelevant for this use).
  uint32_t ms = millis();
  bool ok = true;              // the simulator always "succeeds"
#if SIMULATE
  float pa = simulatedPa(ms / 1000.0f);
#else
  float pa = readPressurePa(ok);
#endif
  if (!ok) return;                                   // skip failed reads instead of sending zeros

  // Emit "<ms>,<pa>\r\n" with two decimals (0.01 Pa resolution is far finer
  // than any realistic sensor noise, but keeps the format fixed).
  Serial.print(ms);
  Serial.print(',');
  Serial.println(pa, 2);
}
