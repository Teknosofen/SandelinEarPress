// =============================================================================
// inject.js - fake hardware for the screenshot runs (used by capture.js)
// =============================================================================
//
// capture.js injects this script into the web page BEFORE the page's own code
// runs (DevTools "Page.addScriptToEvaluateOnNewDocument"). It replaces the two
// pieces of hardware the page talks to, so the screenshots can be made on any
// PC, with no sensor and no otoscope plugged in:
//
//   * navigator.serial                  -> a fake Web Serial port that streams
//                                          exactly what the Arduino Nano firmware
//                                          nano-1.1.0 sends (protocol 2, 50 Hz,
//                                          cmH2O): status lines + data lines with
//                                          sequence numbers and XOR checksums.
//   * navigator.mediaDevices.getUserMedia -> a canvas "camera" showing a neutral,
//                                          clearly labelled example picture.
//
// It also pre-loads the page's saved settings (localStorage), so every run
// starts from the same, screenshot-friendly configuration.
//
// The token __MODE__ below is replaced by capture.js with "sensor" or
// "simulate" before injection. In "simulate" mode the status line reports
// mode=simulate, which makes the page show its red SIMULATED warnings.
//
// The waveform is made up (a Valsalva of ~38 cmH2O and a swallow); the
// screenshots therefore never contain real patient data.
// =============================================================================

// Everything is wrapped in an immediately-invoked function so that no helper
// names leak into the page's global scope and clash with the page's own code.
(() => {
  // "sensor" or "simulate"; substituted by capture.js (see header).
  const MODE = '__MODE__';

  // ---- Saved settings ---------------------------------------------------------
  // The page stores its side-panel settings as JSON under this localStorage key.
  // Writing it before the page loads makes the page start with:
  //   cmH2O in and out, the label "Right ear", a 10 s trace window, automatic
  //   vertical range, reading + trace shown, auto-zero on connect, 100 % overlay
  //   size, 55 % background opacity, 150 ms video delay and 115200 baud.
  // Wrapped in try/catch because localStorage can be blocked for file:// pages
  // in some browser configurations; the page then simply uses its defaults.
  try {
    localStorage.setItem('earPressure.v1', JSON.stringify({
      dispUnit: 'cmH2O', inUnit: 'cmH2O', label: 'Right ear', win: '10', yMode: 'auto',
      showReadout: true, showTrace: true, autoZero: true, ovSize: '100', ovOpacity: '55', delay: '150', baud: '115200'
    }));
  } catch (e) { /* ignore: defaults are fine */ }

  // ---- Protocol 2 framing (same rules as the firmware) --------------------------
  // Checksum = XOR of every character of the line body (between the leading
  // '$' / '#' and the '*'), written as two upper-case hex digits.
  const cs = s => {
    let x = 0;
    for (const ch of s) x ^= ch.charCodeAt(0);   // XOR the character codes together
    return x.toString(16).toUpperCase().padStart(2, '0');
  };

  // Status line, exactly as nano-1.1.0 sends it once per second:
  //   "# fw=nano-1.1.0 proto=2 mode=<MODE> unit=cmH2O rate=50 sensor=SSCDRRN001PDAA5*<CS>\r\n"
  // The page reads unit= from it to set "Sensor sends" automatically, and
  // mode= to decide whether to show the SIMULATED warnings.
  const status = () => {
    const b = ' fw=nano-1.1.0 proto=2 mode=' + MODE + ' unit=cmH2O rate=50 sensor=SSCDRRN001PDAA5';
    return '#' + b + '*' + cs(b) + '\r\n';
  };

  // Data line: "$<seq>,<device ms>,<pressure with 2 decimals>*<CS>\r\n".
  // seq increases by one per sample; the page uses gaps in it to count
  // missing samples.
  const data = (seq, ms, v) => {
    const b = seq + ',' + ms + ',' + v.toFixed(2);
    return '$' + b + '*' + cs(b) + '\r\n';
  };

  // ---- Made-up pressure waveform (cmH2O) ----------------------------------------
  // smoothstep: 0 below x=0, 1 above x=1, an S-curve in between. Used for soft
  // pressure ramps instead of unrealistic vertical jumps.
  const ss = x => { x = Math.min(1, Math.max(0, x)); return x * x * (3 - 2 * x); };

  // Pressure at device time t (seconds since the port was opened):
  //   * a small 0.6 cmH2O offset at rest (the page's auto-zero removes it),
  //   * a Valsalva from t = 3.5 s: ramps up to ~38 cmH2O in 0.7 s, holds with a
  //     slight 1.3 Hz wobble, ramps down from t = 6.0 s,
  //   * a swallow at t = 8.5 s: a short positive bump followed by a dip,
  //   * +/-0.15 cmH2O of random noise so the trace looks like a real signal.
  // capture.js clicks the matching markers at about the same moments.
  const wave = t => {
    let v = 0.6;                                                    // resting offset
    if (t > 3.5 && t < 7)                                           // Valsalva
      v += 38 * ss((t - 3.5) / 0.7) * (1 - ss((t - 6.0) / 0.6))
         + (t > 4.2 && t < 6 ? 2.2 * Math.sin(2 * Math.PI * 1.3 * t) : 0);
    if (t > 8.5 && t < 8.8) v += 12 * Math.sin(Math.PI * (t - 8.5) / 0.3);  // swallow: bump
    if (t > 8.8 && t < 9.3) v -= 9 * Math.sin(Math.PI * (t - 8.8) / 0.5);   // swallow: dip
    return v + (Math.random() - 0.5) * 0.3;                         // noise
  };

  // ---- Fake Web Serial port ------------------------------------------------------
  // Implements only what the page uses: open(), a byte ReadableStream on
  // .readable, and close(). Data are produced in real time: every 20 ms the
  // timer emits all samples whose device time has passed (one sample per
  // 20 ms = 50 Hz), plus a status line at the start of every new second.
  const enc = new TextEncoder();               // strings -> UTF-8 bytes, like a real port delivers
  const port = {
    readable: null,
    async open() {
      // seq: sample number; ms: device time of the next sample (starts at 4 ms
      // like the real firmware after reset); lastS: second of the last status line.
      let seq = 0, ms = 4, t0 = performance.now(), timer, lastS = -1;
      this.readable = new ReadableStream({
        start(ctrl) {
          timer = setInterval(() => {
            const now = performance.now() - t0;  // real time since open(), ms
            let out = '';
            while (ms < now) {                   // catch up on every sample that is due
              const t = ms / 1000;
              if (Math.floor(t) !== lastS) { lastS = Math.floor(t); out += status(); }  // 1 status line per second
              out += data(seq++, ms, wave(t));
              ms += 20;                          // 50 Hz
            }
            if (out) ctrl.enqueue(enc.encode(out));  // hand the bytes to the page's reader
          }, 20);
        },
        cancel() { clearInterval(timer); }       // page disconnected: stop producing data
      });
    },
    async close() { /* nothing to release */ }
  };

  // ---- Fake camera --------------------------------------------------------------
  // Returns a 1280x960 video stream drawn on a canvas: a round, softly lit
  // field on black (roughly how an otoscope image is framed) with the words
  // "example camera image", so nobody mistakes it for a real eardrum.
  navigator.mediaDevices.getUserMedia = async () => {
    const c = document.createElement('canvas');
    c.width = 1280; c.height = 960;
    const g = c.getContext('2d');
    // Redraw on every animation frame so captureStream() keeps producing frames.
    const draw = () => {
      g.fillStyle = '#000'; g.fillRect(0, 0, 1280, 960);                 // black background
      const rg = g.createRadialGradient(610, 440, 30, 640, 480, 420);    // off-centre highlight
      rg.addColorStop(0, '#d9b8a8'); rg.addColorStop(0.55, '#a8746a');
      rg.addColorStop(0.9, '#4a2a26'); rg.addColorStop(1, '#000');
      g.fillStyle = rg; g.beginPath(); g.arc(640, 480, 420, 0, 7); g.fill();  // round field (7 rad > 2*pi = full circle)
      g.fillStyle = 'rgba(255,255,255,.55)'; g.font = '28px Segoe UI, Arial'; g.textAlign = 'center';
      g.fillText('example camera image', 640, 470);
      requestAnimationFrame(draw);
    };
    draw();
    // The canvas must be in the document for the browser to keep rendering it;
    // it is made invisible (1x1 px, transparent) so it does not appear in the screenshot.
    document.body.appendChild(c);
    c.style.cssText = 'position:absolute;width:1px;height:1px;opacity:0';
    const s = c.captureStream(30);               // 30 frames per second
    // A canvas track's label is a random id; the page shows the label in the
    // Camera pill, so give it a readable name instead.
    Object.defineProperty(s.getVideoTracks()[0], 'label', { value: 'Otoscope camera (example)' });
    return s;
  };

  // Replace navigator.serial: requestPort() (the browser's port picker) returns
  // the fake port at once; addEventListener() is a no-op because the page only
  // uses it for connect/disconnect notifications, which never happen here.
  Object.defineProperty(navigator, 'serial', { value: { requestPort: async () => port, addEventListener() {} } });
})();
