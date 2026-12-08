# Slide guide generator

Rebuilds [docs/User_Guide_Slides.pptx](../../docs/User_Guide_Slides.pptx) from fresh screenshots
of the web app. No sensor or camera is needed: `inject.js` fakes both, so the screenshots
always show the same made-up session (Valsalva + swallow, "example camera image").

## Requirements

- Node.js 22 or newer (uses its built-in `fetch` and `WebSocket`; no npm packages)
- Python 3 with `pip install python-pptx pillow`
- Microsoft Edge (default path on Windows). For another Chromium browser set `EDGE`, e.g.
  `set EDGE=C:\Program Files\Google\Chrome\Application\chrome.exe`

## Run (from the repository root)

```
node tools/slides/capture.js sensor
node tools/slides/capture.js simulate
python tools/slides/crop.py
python tools/slides/build_deck.py
```

Each capture takes about 15 s and prints a status line. Check that it says
`connected · 50 Hz` and `0 rejected · 0 missing`. All intermediate images go to `tools/slides/shots/`,
which git ignores.

## Files

| File | Purpose |
|---|---|
| `inject.js` | Fake serial port (Nano firmware nano-1.1.0, protocol 2, 50 Hz, cmH2O), fake camera, preset settings |
| `capture.js` | Opens the page in headless Edge, clicks through a session, saves a full-page screenshot plus region boxes |
| `crop.py` | Cuts out each panel; renders `docs/diagrams/nano-analog-wiring.svg` to PNG |
| `build_deck.py` | Builds the 12-slide deck; **all slide text is in this file** |

If the page layout changes (new panels, renamed CSS classes), update the selectors in
`capture.js` and the callout positions in `build_deck.py` (slide 4).
