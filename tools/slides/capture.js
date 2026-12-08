// =============================================================================
// capture.js - scripted session + full-page screenshot of the web app
// =============================================================================
//
// usage:  node tools/slides/capture.js <mode> [outDir]
//           mode   = "sensor"   (normal session, recording running)
//                  | "simulate" (firmware reports mode=simulate -> red warnings)
//           outDir = where to write the files (default: tools/slides/shots)
//
// What it does:
//   1. Starts Microsoft Edge headless with the DevTools protocol on a local port.
//   2. Injects inject.js (fake sensor + fake camera + saved settings) and opens
//      web/ear_pressure_recorder.html.
//   3. Clicks through a short session, timed to match the made-up waveform in
//      inject.js: connect sensor, start camera, start recording (sensor mode
//      only), mark "Valsalva" at ~3.8 s and "Swallow" at ~8.5 s.
//   4. At ~10.8 s it measures the bounding boxes of the UI regions and saves:
//        <mode>_full.png    whole page, 1440 CSS px wide at 1.5x = 2160 px
//        <mode>_rects.json  regions in CSS px (multiply by 1.5 for PNG pixels)
//
// Needs Node 22+ (built-in fetch and WebSocket; no npm packages) and Edge.
// Set the EDGE environment variable if Edge is installed somewhere else
// (any Chromium browser, e.g. Chrome, works the same way).
// =============================================================================

const { spawn } = require('child_process');   // to start the browser
const fs = require('fs');                      // to read inject.js and write the results
const path = require('path');
const { pathToFileURL } = require('url');      // repo path -> file:// URL for the page

// ---- Arguments and paths ------------------------------------------------------
const MODE = process.argv[2];
if (MODE !== 'sensor' && MODE !== 'simulate') {
  console.error('usage: node capture.js sensor|simulate [outDir]');
  process.exit(2);
}
const OUT = path.resolve(process.argv[3] || path.join(__dirname, 'shots'));
fs.mkdirSync(OUT, { recursive: true });

// The page under test, located relative to this script (tools/slides/ -> repo root).
const PAGE = pathToFileURL(path.join(__dirname, '..', '..', 'web', 'ear_pressure_recorder.html')).href;
// Default Edge install location on Windows; overridable with EDGE=...
const EDGE = process.env.EDGE || 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
// Separate DevTools ports for the two modes, so both can run at the same time.
const port = 9340 + (MODE === 'sensor' ? 0 : 1);
// The fake hardware, with the mode filled in (see inject.js header). The
// quoted form '__MODE__' is replaced, so the token mentioned in inject.js's
// comments is left alone and only the string literal in the code changes.
const inject = fs.readFileSync(path.join(__dirname, 'inject.js'), 'utf8').replace("'__MODE__'", `'${MODE}'`);

// ---- Start the browser --------------------------------------------------------
// --headless=new          : no window, but the full browser engine (canvas, MediaRecorder, ...)
// --remote-debugging-port : the DevTools endpoint this script talks to
// --user-data-dir         : a throw-away profile, so runs never touch the user's own profile
// --autoplay-policy=...   : let the <video> element play without a user click
const edge = spawn(EDGE, ['--headless=new', '--disable-gpu', '--remote-debugging-port=' + port,
  '--user-data-dir=' + path.join(OUT, 'profile_' + MODE),
  '--autoplay-policy=no-user-gesture-required', 'about:blank'], { stdio: 'ignore' });

// Promise-based pause, used to pace the scripted session.
const sleep = ms => new Promise(r => setTimeout(r, ms));

(async () => {
  // ---- Connect to the browser tab over the DevTools protocol --------------------
  // Poll the /json endpoint until the browser is up and lists its page target
  // (up to 60 x 250 ms = 15 s).
  let target;
  for (let i = 0; i < 60 && !target; i++) {
    try { target = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find(t => t.type === 'page'); }
    catch { await sleep(250); }
  }
  if (!target) throw new Error('Edge did not start (check the EDGE path)');
  const ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise(r => ws.onopen = r);

  // Minimal DevTools client: each command gets an id; the reply with the same
  // id resolves the matching promise. Events (messages without id) are ignored.
  let id = 0; const pend = new Map();
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id && pend.has(m.id)) { pend.get(m.id)(m); pend.delete(m.id); }
  };
  const send = (method, params = {}) => new Promise(r => {
    const i = ++id; pend.set(i, r); ws.send(JSON.stringify({ id: i, method, params }));
  });
  // Evaluate a JavaScript expression in the page and return its (JSON) value.
  const js = async expr =>
    (await send('Runtime.evaluate', { expression: expr, returnByValue: true, awaitPromise: true })).result.result.value;

  // ---- Load the page with the fake hardware -----------------------------------
  await send('Page.enable');
  // A typical laptop-width desktop layout, rendered at 1.5x for sharp slides.
  await send('Emulation.setDeviceMetricsOverride', { width: 1440, height: 1500, deviceScaleFactor: 1.5, mobile: false });
  await send('Page.addScriptToEvaluateOnNewDocument', { source: inject });   // runs before the page's scripts
  await send('Page.navigate', { url: PAGE });
  await sleep(1500);                                                       // let the page initialise

  // ---- Scripted session (times are device time of the fake waveform) ----------
  await js(`document.getElementById('btnSerial').click()`);                // Connect sensor
  await js(`document.getElementById('btnCam').click()`);                   // Start camera
  await sleep(2600);                                                       // t ~ 2.6 s of data
  if (MODE === 'sensor') await js(`document.getElementById('btnRec').click()`);  // Start recording
  await sleep(1200);                                                       // t ~ 3.8 s: Valsalva starts
  await js(`document.querySelector('[data-mark="Valsalva"]').click()`);
  await sleep(4700);                                                       // t ~ 8.5 s: swallow
  await js(`document.querySelector('[data-mark="Swallow"]').click()`);
  await sleep(2300);                                                       // t ~ 10.8 s: take the picture

  // ---- Measure the UI regions ---------------------------------------------------
  // Each region is [left, top, width, height] in CSS px relative to the page
  // (scroll offset added). crop.py and build_deck.py use these to cut out
  // panels and to place the numbered callouts. A few status texts are returned
  // too, so the console output shows at a glance that the run looked right.
  const rects = await js(`(() => {
    const r = el => { const b = el.getBoundingClientRect(); return [b.left + scrollX, b.top + scrollY, b.width, b.height]; };
    const q = s => document.querySelector(s);
    const side = [...document.querySelectorAll('.side section')].map(r);   // side-panel sections, in page order
    return { page: [0, 0, document.documentElement.scrollWidth, document.documentElement.scrollHeight],
      header: r(q('.top')), pills: r(q('.pills')), stage: r(q('.stage')), readout: r(q('.readout')),
      actions: r(q('.actions')), marks: r(q('.marks')), msg: r(q('#msg')),
      // "Whole session": from its heading down to the bottom of the chart
      session: (() => { const a = q('.sessionhead').getBoundingClientRect(), b = q('#sess').getBoundingClientRect();
                        return [a.left + scrollX, a.top + scrollY, b.right - a.left, b.bottom - a.top]; })(),
      sensor: side[0], camera: side[1], calibration: side[2], overlay: side[3], export: side[4],
      pill: document.getElementById('pillSensorTxt').textContent, dev: document.getElementById('devInfo').textContent,
      link: document.getElementById('linkStats').textContent, unit: document.getElementById('inUnit').value,
      cam: document.getElementById('pillCamTxt').textContent };
  })()`);

  // ---- Full-page screenshot -----------------------------------------------------
  // Grow the viewport to the full page height so one capture holds everything.
  const h = rects.page[3];
  await send('Emulation.setDeviceMetricsOverride', { width: 1440, height: Math.ceil(h), deviceScaleFactor: 1.5, mobile: false });
  await sleep(400);                                                        // let the layout settle
  const shot = await send('Page.captureScreenshot', { format: 'png', captureBeyondViewport: true });
  fs.writeFileSync(path.join(OUT, MODE + '_full.png'), Buffer.from(shot.result.data, 'base64'));
  fs.writeFileSync(path.join(OUT, MODE + '_rects.json'), JSON.stringify(rects, null, 1));
  // Expected e.g.: pill "connected · 50 Hz", link "... 0 rejected · 0 missing", unit "cmH2O".
  console.log(MODE, JSON.stringify({ pill: rects.pill, dev: rects.dev, link: rects.link, unit: rects.unit, cam: rects.cam }));
  ws.close(); edge.kill(); process.exit(0);
})().catch(e => { console.error(e); edge.kill(); process.exit(1); });
