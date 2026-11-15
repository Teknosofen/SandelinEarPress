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

  WIRE FORMAT, protocol 2 (text lines terminated by "\r\n")
  -----------
  Data line, one per sample:

      $<seq>,<milliseconds since boot>,<gauge pressure in Pa, 2 decimals>*<CS>

  e.g.  "$3901,39026,19.00*13"

  Status line, once per second (and at boot):

      # fw=<version> proto=2 mode=<simulate|sensor> unit=Pa rate=<Hz> sensor=<name>*<CS>

  e.g.  "# fw=1.0.0 proto=2 mode=simulate unit=Pa rate=100 sensor=none*61"

  * <seq> is a sample counter that increases by 1 for EVERY sample slot,
    including slots where the sensor read failed (those are not sent). The
    page detects missing samples from gaps in seq, and a device reset from seq
    going backwards.
  * <CS> is an NMEA-style checksum: the XOR of all characters between the
    first character ('$' or '#') and the '*', written as two uppercase hex
    digits. The page drops any line whose checksum does not match. This
    catches truncated or merged lines (possible because writes never block,
    see setup()).
  * The millisecond timestamp is taken when the sample is acquired, so the
    browser can reconstruct accurate sample timing even if USB delivers lines
    in bursts (the page estimates the device-to-PC clock offset from it).
  * The status line tells the page the firmware version, whether the data is
    SIMULATED or comes from the real sensor, and the unit. The page shows a
    clear warning for simulated data and sets its input unit automatically.
    It is repeated every second because the boot-time copy is normally sent
    before the PC has opened the port.
  * 115200 baud is configured, but the baud rate is ignored by native USB CDC
    (data moves at USB full-speed regardless); it is harmless to keep.
  * Other lines starting with '#' are treated as plain comments by the page.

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

// Firmware version, reported in every status line (and so in the page's CSV
// header). Bump it whenever the firmware behaviour changes.
#define FW_VERSION "1.0.0"

// Name of the pressure sensor, reported in the status line. Set it to the
// real part number (no spaces) when readPressurePa() is implemented.
#define SENSOR_NAME "none"

// How often the status line is sent, in ms.
#define STATUS_INTERVAL_MS 1000

// Mode text for the status line, derived from the build environment, so a
// simulated build can never claim to be a real sensor.
#if SIMULATE
#define MODE_NAME "simulate"
#else
#define MODE_NAME "sensor"
#endif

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
/* Line framing (protocol 2)                                            */
/* ------------------------------------------------------------------ */

// XOR of all characters in the zero-terminated string s (NMEA-style checksum).
static uint8_t xorChecksum(const char *s) {
  uint8_t c = 0;
  while (*s) c ^= (uint8_t)*s++;
  return c;
}

// Send one framed line: <prefix><body>*<CS>\r\n, where CS = XOR of body.
// The whole line is built in a buffer first and written with ONE call, so
// it is never split into several USB writes by this code. (With
// non-blocking writes a line can still be cut off if the TX buffer is full;
// the checksum lets the page detect that.)
//   prefix : '$' for data lines, '#' for status lines
//   body   : everything between the prefix and the '*'
//
// The line is only written if it fits COMPLETELY in the USB TX buffer
// (availableForWrite). Otherwise it is dropped as a whole. This matters
// because, measured on the XIAO ESP32C3 (core 2.0.x), writing while no
// program on the PC is reading slowed the loop down to a few samples per
// minute despite setTxTimeoutMs(0). Checking first keeps the loop on time
// and also guarantees that a line is never cut in half. A dropped data line
// shows up on the PC as a gap in <seq>.
// Returns true if the line was written.
static bool sendFramed(char prefix, const char *body) {
  char line[128];
  int n = snprintf(line, sizeof line, "%c%s*%02X\r\n", prefix, body, xorChecksum(body));
  if (n <= 0 || n >= (int)sizeof line) return false;     // formatting error / too long
  if (Serial.availableForWrite() < n) return false;      // would not fit: drop the whole line
  Serial.write((const uint8_t *)line, n);
  return true;
}

// Send the status line (see WIRE FORMAT above). The body starts with a
// space so the line reads "# fw=...". The space is part of the checksum.
static void sendStatus() {
  char body[100];
  snprintf(body, sizeof body, " fw=%s proto=2 mode=%s unit=Pa rate=%d sensor=%s",
           FW_VERSION, MODE_NAME, SAMPLE_HZ, SENSOR_NAME);
  sendFramed('#', body);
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
  // First status line. Usually missed for the same reason; loop() repeats
  // it every STATUS_INTERVAL_MS.
  sendStatus();
}

// Called repeatedly by the Arduino core. Implements a fixed-rate sampler
// without delay(): it returns at once until the next sample is due.
void loop() {
  // Time (in micros()) at which the next sample is due. "static" keeps the
  // value between calls; it is initialised once, on the first call.
  static uint32_t nextUs = micros();
  const uint32_t periodUs = 1000000UL / SAMPLE_HZ;  // 10 000 us at 100 Hz
  // Sample counter. Incremented for every sample slot (taken or not), so any
  // slot that does not produce a line - failed read, dropped line, or a slot
  // skipped because the loop was late - leaves a gap in the sequence that
  // the page counts as a missing sample.
  static uint32_t seq = 0;

  uint32_t nowUs = micros();
  // The signed difference handles micros() wrapping around every ~71.6 min:
  // (int32_t)(a - b) < 0 means "a is before b" even across the wrap.
  if ((int32_t)(nowUs - nextUs) < 0) return;         // not time for the next sample yet

  // If the loop fell behind by two or more whole periods (e.g. a slow I2C
  // read), skip the missed slots instead of taking them back-to-back. A
  // burst of samples taken within microseconds of each other would carry no
  // information and would make the stream rate jump. The skipped slots
  // still advance seq, so the PC sees them as missing.
  uint32_t late = (nowUs - nextUs) / periodUs;
  if (late >= 2) {
    seq += late;
    nextUs += late * periodUs;
  }
  // Schedule the next sample relative to the previous deadline rather than
  // "now", so small timing errors do not accumulate (no long-term rate drift).
  nextUs += periodUs;

  uint32_t thisSeq = seq++;

  // Acquisition timestamp sent with the sample (ms since boot; wraps after
  // ~49.7 days, which is irrelevant for this use).
  uint32_t ms = millis();
  bool ok = true;              // the simulator always "succeeds"
#if SIMULATE
  float pa = simulatedPa(ms / 1000.0f);
#else
  float pa = readPressurePa(ok);
#endif

  // Periodic status line, sent between samples so it does not disturb the
  // sample timing. Checked before the "failed read" exit so that it is also
  // sent when the sensor is not responding (the page can then still see the
  // firmware version and mode).
  static uint32_t lastStatusMs = 0;
  if (ms - lastStatusMs >= STATUS_INTERVAL_MS) {
    lastStatusMs = ms;
    sendStatus();
  }

  if (!ok) return;                                   // skip failed reads instead of sending zeros

  // Emit "$<seq>,<ms>,<pa>*<CS>" with two decimals for the pressure (0.01 Pa
  // resolution is far finer than any realistic sensor noise, but keeps the
  // format fixed). The ESP32 Arduino core's snprintf supports %f.
  char body[48];
  snprintf(body, sizeof body, "%lu,%lu,%.2f",
           (unsigned long)thisSeq, (unsigned long)ms, (double)pa);
  sendFramed('$', body);
}
