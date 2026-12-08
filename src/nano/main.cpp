/*
  ============================================================================
  SandelinsEarPressure - Arduino Nano + analog pressure sensor (firmware)
  Board : Arduino Nano (ATmega328P, 5 V, 16 MHz)
  Sensor: Honeywell TruStability SSCDRRN001PDAA5
  ============================================================================

  PURPOSE
  -------
  The "extreme simplicity" variant of the sensor unit. An analog, ratiometric
  pressure sensor is read with the Nano's built-in 10-bit ADC and the result is
  streamed to the browser page (web/ear_pressure_recorder.html) in exactly the
  same serial format as the ESP32-C3 firmware (src/main.cpp), so the page
  works with either board without changes.

  Wiring: see docs/diagrams/nano-analog-wiring.svg
      Nano pin 27 (+5V) -> sensor pin 2 (Vs), 100 nF to GND at the sensor
      Nano pin 19 (A0)  <- 1 kOhm <- sensor pin 3 (Vout), 1 uF from A0 to GND
      Nano pin 29 (GND) -> sensor pin 4 (GND)
      Nano pin 18 (AREF): not connected
  Pneumatics: nose -> tube with Nafion drying section -> filter -> port P1;
  port P2 open to room air.

  SENSOR DECODING (SSC D RR N 001PD A A 5)
  ----------------------------------------
    SSC   TruStability SSC series      D   DIP package
    RR    dual radial barbed ports     N   dry gases only (hence the Nafion dryer)
    001PD +/-1 psi differential        A   analog output
    A     transfer function 10-90 %    5   5.0 V supply
  Transfer function (datasheet):
      Vout = 0.8 * Vs * (P - Pmin) / (Pmax - Pmin) + 0.10 * Vs
  i.e. 0.5 V at -1 psi, 2.5 V at 0, 4.5 V at +1 psi with a 5.0 V supply.

  WHY THE ADC REFERENCE IS LEFT AT "DEFAULT" (AVCC = the 5 V supply)
  ----------------------------------------------------------------
  The sensor output is RATIOMETRIC: it is a fixed fraction of its own supply.
  The ADC with the default reference measures Vin as a fraction of the same
  5 V. The supply voltage therefore cancels out:
      ADC code / 1024 = Vout / Vs = 0.1 + 0.8 * (P - Pmin) / (Pmax - Pmin)
  so the noisy, loosely regulated USB 5 V (often 4.6-5.2 V) does not affect the
  reading. Do NOT switch to the internal 1.1 V reference, and do not connect
  anything to AREF.

  RESOLUTION AND RATE
  -------------------
  One ADC step = 5 V / 1024 = 4.9 mV = about 17 Pa (0.13 mmHg). Each output
  sample is the average of OVERSAMPLE (64) conversions taken back to back
  (~7 ms of the 20 ms period at 50 Hz). With the sensor and ADC noise acting
  as dither this gives roughly 2 Pa effective resolution and also low-pass
  filters the signal. Accuracy is limited by the sensor (offset and span
  tolerance), not by the ADC; the page's zeroing removes the offset.

  WIRE FORMAT: protocol 2, same structure as src/main.cpp
  -------------------------------------------------------
      $<seq>,<ms>,<pressure in cmH2O, 2 decimals>*<CS>
      # fw=nano-1.1.0 proto=2 mode=<sensor|simulate> unit=cmH2O rate=50 sensor=<name>*<CS>
  The pressure is sent in cmH2O (1 cmH2O = 98.0665 Pa), not in Pa as by the
  ESP32 firmware. The status line says so (unit=cmH2O), and the page sets its
  "Sensor sends" unit from that automatically; the page still stores and
  exports Pa internally (CSV columns raw_Pa / pressure_Pa) plus the chosen
  display unit. Two decimals = 0.01 cmH2O (~1 Pa) steps, finer than the
  ~0.02 cmH2O effective resolution, so nothing is lost by the rounding.
  Calculations inside this firmware stay in Pa; only the output is scaled.
  CS = XOR of all characters between the first character and '*', two hex
  digits. seq advances for every sample slot, so the page counts any slot
  without a line (out-of-range reading, skipped slot) as a missing sample.
  The status line is repeated every second.

  DIFFERENCES FROM THE ESP32-C3 BOARD
  -----------------------------------
  * The Nano talks to the PC through a USB-to-serial chip (CH340 or FT232),
    so the BAUD RATE MATTERS: 115200, which is also the page's default.
  * Opening the port resets the Nano (DTR auto-reset) and the bootloader
    runs for 1-2 s before this program starts. The page handles that: it
    waits for the first status line before storing data.
  * The UART keeps sending at the baud rate whether or not the PC reads,
    so the stalling seen on the ESP32-C3's native USB cannot happen here.
  * AVR's snprintf() has no float support (%f prints '?'), so the pressure
    is formatted with dtostrf().

  BUILD ENVIRONMENTS (platformio.ini)
  -----------------------------------
    nano_sensor   : reads the sensor on A0
    nano_simulate : same synthetic Valsalva + swallow as the ESP32 simulator,
                    reported as mode=simulate (the page shows red warnings)
  ============================================================================
*/

#include <Arduino.h>
#include <stdlib.h>    // dtostrf()

// ---------------------------------------------------------------------------
// Compile-time configuration
// ---------------------------------------------------------------------------

// Simulator or real sensor. Set by platformio.ini (-DSIMULATE=0/1); defaults
// to the simulator so an unconfigured build can never pose as real data.
#ifndef SIMULATE
#define SIMULATE 1
#endif

// Output sample rate in Hz. 50 Hz resolves equalisation manoeuvres well
// (their content is below ~10 Hz). The period (20 ms) must stay longer than
// OVERSAMPLE ADC conversions (~0.11 ms each).
#define SAMPLE_HZ 50

// Number of ADC conversions averaged into one output sample. 64 x 1023 fits
// easily in the 32-bit sum. 64 conversions take ~7 ms at the default ADC
// clock (125 kHz, ~112 us per analogRead incl. overhead).
#define OVERSAMPLE 64

// Analog input the sensor output is wired to (Nano physical pin 19).
#define SENSOR_PIN A0

// Sensor full-scale range in Pa: +/-1 psi = +/-6894.757 Pa.
#define P_MIN_PA (-6894.757f)
#define P_MAX_PA ( 6894.757f)

// Plausibility window for the sensor output, as a fraction of the supply.
// The sensor's valid output is 0.10-0.90 of Vs (plus some over-range
// headroom). A reading near either rail means a wiring fault (open or
// shorted wire), not a pressure, and is not sent.
#define RATIO_MIN 0.025f
#define RATIO_MAX 0.975f

// Version, sensor name and status interval, reported in the status line and
// written by the page into every CSV file. The "nano-" prefix makes the
// board visible there.
#define FW_VERSION "nano-1.1.0"

// Output unit. OUT_UNIT is the unit name sent in the status line; it must be
// a unit the page knows (Pa, daPa, hPa, kPa, mmHg, cmH2O, mmH2O, psi).
// PA_PER_OUT_UNIT converts: value sent = pressure in Pa / PA_PER_OUT_UNIT.
#define OUT_UNIT "cmH2O"
#define PA_PER_OUT_UNIT 98.0665f
#define SENSOR_NAME "SSCDRRN001PDAA5"
#define STATUS_INTERVAL_MS 1000

// Mode text for the status line, derived from the same SIMULATE switch that
// selects the data source, so a simulator build cannot claim mode=sensor.
#if SIMULATE
#define MODE_NAME "simulate"
#else
#define MODE_NAME "sensor"
#endif

/* ------------------------------------------------------------------ */
/* Sensor                                                               */
/* ------------------------------------------------------------------ */

// One-time set-up of the analog input.
void sensorBegin() {
  // AVCC (= 5 V) as ADC reference: ratiometric with the sensor (see header).
  analogReference(DEFAULT);
  pinMode(SENSOR_PIN, INPUT);
  // The first conversion after power-up / a reference change can be off;
  // read once and discard it.
  (void)analogRead(SENSOR_PIN);
}

// Read one pressure sample.
//   ok (out) : false if the averaged reading lies outside the plausibility
//              window (wiring fault); true otherwise.
//   return   : gauge pressure in Pa (P1 relative to P2 / room air).
float readPressurePa(bool &ok) {
  // Sum OVERSAMPLE back-to-back conversions. Blocking is fine here: it takes
  // ~7 ms of the 20 ms sample period and nothing else needs the CPU.
  uint32_t sum = 0;
  for (uint8_t i = 0; i < OVERSAMPLE; i++) sum += analogRead(SENSOR_PIN);

  // Average as a fraction of the supply. The ATmega ADC maps 0..Vref to
  // codes 0..1023 with code = Vin * 1024 / Vref, hence the division by 1024.
  float ratio = (float)sum / (OVERSAMPLE * 1024.0f);

  if (ratio < RATIO_MIN || ratio > RATIO_MAX) { ok = false; return 0; }
  ok = true;
  // Invert the transfer function:
  //   P = (ratio - 0.1) / 0.8 * (Pmax - Pmin) + Pmin
  // which for this symmetric +/-1 psi part is (ratio - 0.5) * 17236.9 Pa.
  return (ratio - 0.1f) / 0.8f * (P_MAX_PA - P_MIN_PA) + P_MIN_PA;
}

/* ------------------------------------------------------------------ */
/* Simulated Valsalva + swallow (same shape as src/main.cpp)            */
/* ------------------------------------------------------------------ */

// Smooth S-curve from 0 to 1 for x in [0,1] (clamped outside).
static float smoothstep01(float x) {
  if (x < 0) x = 0;
  if (x > 1) x = 1;
  return x * x * (3 - 2 * x);
}

// Simulated gauge pressure in Pa at time t (s). 16-s cycle: Valsalva ramp to
// ~5000 Pa with a 1.3 Hz wobble at 1.0-4.5 s, swallow (+1200 / -900 Pa) at
// 8.0-8.8 s, +/-20 Pa noise throughout.
float simulatedPa(float t) {
  float p = fmod(t, 16.0f), v = 0;
  if (p >= 1.0f && p < 4.5f) {
    float up = smoothstep01((p - 1.0f) / 0.8f);
    float down = 1 - smoothstep01((p - 3.9f) / 0.6f);
    v = 5000.0f * up * down;
    if (p > 1.8f && p < 3.9f) v += 150.0f * sin(2 * PI * 1.3f * t);
  } else if (p >= 8.0f && p < 8.3f) {
    v = 1200.0f * sin(PI * (p - 8.0f) / 0.3f);
  } else if (p >= 8.3f && p < 8.8f) {
    v = -900.0f * sin(PI * (p - 8.3f) / 0.5f);
  }
  return v + (float)random(-20, 21);
}

/* ------------------------------------------------------------------ */
/* Line framing (protocol 2)                                            */
/* ------------------------------------------------------------------ */

// XOR of all characters of a zero-terminated string (NMEA-style checksum).
static uint8_t xorChecksum(const char *s) {
  uint8_t c = 0;
  while (*s) c ^= (uint8_t)*s++;
  return c;
}

// Send <prefix><body>*<CS>\r\n as one write.
//
// Unlike the ESP32 version there is NO "does it fit in the buffer" check:
//  * the AVR serial TX buffer is only 64 bytes (63 usable), smaller than the
//    ~81-byte status line, so such a check would never let it through;
//  * it is not needed: the UART shifts bytes out at the baud rate whether or
//    not the PC is reading, so a blocking write always finishes quickly.
// Worst case per 20 ms period: data line (~25 bytes, ~2 ms at 115200 baud)
// + status line once per second (~81 bytes, ~7 ms) + oversampling (~7 ms)
// = ~16 ms, still inside the period. If a period is ever overrun, loop()
// skips the missed slot and the page sees it as a gap in seq.
// Returns false only if the line could not be formatted.
static bool sendFramed(char prefix, const char *body) {
  char line[96];
  int n = snprintf(line, sizeof line, "%c%s*%02X\r\n", prefix, body, xorChecksum(body));
  if (n <= 0 || n >= (int)sizeof line) return false;     // formatting error / too long
  Serial.write((const uint8_t *)line, n);
  return true;
}

// Status line; the body starts with a space so it reads "# fw=...".
static void sendStatus() {
  char body[96];
  snprintf(body, sizeof body, " fw=%s proto=2 mode=%s unit=%s rate=%d sensor=%s",
           FW_VERSION, MODE_NAME, OUT_UNIT, SAMPLE_HZ, SENSOR_NAME);
  sendFramed('#', body);
}

/* ------------------------------------------------------------------ */
/* Arduino entry points                                                 */
/* ------------------------------------------------------------------ */

void setup() {
  // 115200 baud must match the page's "Baud rate" setting (its default).
  Serial.begin(115200);
  sensorBegin();
  // On-board LED (D13, Nano pin 16) blinks once per status line as a
  // simple "firmware is running" indicator.
  pinMode(LED_BUILTIN, OUTPUT);
  Serial.println("# SandelinsEarPressure (Nano) ready");
  sendStatus();
}

// Fixed-rate sampler without delay(); same scheduling rules as src/main.cpp:
// deadline-based (no long-term drift), missed slots skipped rather than
// caught up in a burst, and every slot numbered.
void loop() {
  static uint32_t nextUs = micros();
  const uint32_t periodUs = 1000000UL / SAMPLE_HZ;  // 20 000 us at 50 Hz
  static uint32_t seq = 0;

  uint32_t nowUs = micros();
  // Wrap-safe "not due yet" test (micros() wraps every ~71.6 min).
  if ((int32_t)(nowUs - nextUs) < 0) return;

  // Two or more whole periods late: skip those slots (they count as missing).
  uint32_t late = (nowUs - nextUs) / periodUs;
  if (late >= 2) {
    seq += late;
    nextUs += late * periodUs;
  }
  nextUs += periodUs;
  uint32_t thisSeq = seq++;

  // Time stamp at acquisition. With 64x oversampling the reading represents
  // the ~7 ms after this instant; that small constant offset is irrelevant
  // next to the camera delay the page compensates for.
  uint32_t ms = millis();
  bool ok = true;
#if SIMULATE
  float pa = simulatedPa(ms / 1000.0f);
#else
  float pa = readPressurePa(ok);
#endif

  // Status line once per second (also when readings are failing, so the page
  // still learns the firmware version and mode). Toggle the LED with it.
  static uint32_t lastStatusMs = 0;
  if (ms - lastStatusMs >= STATUS_INTERVAL_MS) {
    lastStatusMs = ms;
    sendStatus();
    digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
  }

  if (!ok) return;  // implausible reading: leave a gap in seq instead of sending it

  // Scale Pa to the output unit (cmH2O), then format with dtostrf (AVR
  // snprintf cannot print floats). Width 1 = no padding; 2 decimals.
  char valTxt[16];
  dtostrf(pa / PA_PER_OUT_UNIT, 1, 2, valTxt);
  char body[48];
  snprintf(body, sizeof body, "%lu,%lu,%s",
           (unsigned long)thisSeq, (unsigned long)ms, valTxt);
  sendFramed('$', body);
}
