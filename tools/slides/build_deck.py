# =============================================================================
# build_deck.py - builds docs/User_Guide_Slides.pptx from the screenshots
# =============================================================================
#
# usage:  python tools/slides/build_deck.py [shotsDir]
#           shotsDir = folder with the output of capture.js and crop.py
#                      (default: tools/slides/shots)
#
# Produces a 12-slide, 16:9 deck in the project's teal style (#0A6C74):
#    1 title                       7 units and zero (calibration panel)
#    2 hardware + wiring diagram   8 what is drawn on the video (overlay panel)
#    3 CH340 USB driver            9 recording and event markers
#    4 page overview + callouts   10 whole-session chart and CSV export
#    5 connecting the sensor      11 simulated-data warning
#    6 camera                     12 troubleshooting table
#
# Slide text lives in this file: edit it here and re-run, rather than editing
# the .pptx by hand (hand edits are lost on the next build).
#
# Needs python-pptx and Pillow (pip install python-pptx pillow).
# =============================================================================

import json
import os
import sys

from PIL import Image
from pptx import Presentation
from pptx.dml.color import RGBColor
from pptx.enum.shapes import MSO_SHAPE
from pptx.enum.text import MSO_ANCHOR, PP_ALIGN
from pptx.util import Inches, Pt

# ---- Paths ------------------------------------------------------------------------------------
HERE = os.path.dirname(os.path.abspath(__file__))                       # tools/slides
SHOTS = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(HERE, 'shots')
OUT = os.path.join(HERE, '..', '..', 'docs', 'User_Guide_Slides.pptx')  # docs/ in the repo
P = lambda n: os.path.join(SHOTS, n)                                     # path of a screenshot file

# ---- Style ------------------------------------------------------------------------------------
# Same colours as the web page and the Word documents.
TEAL = RGBColor(0x0A, 0x6C, 0x74)     # title bars, headings
DARK = RGBColor(0x1F, 0x29, 0x33)     # body text
GREY = RGBColor(0x55, 0x60, 0x6B)     # secondary text
RED = RGBColor(0xC6, 0x28, 0x28)      # callout badges, warnings
LIGHT = RGBColor(0xEE, 0xF4, 0xF5)    # info box / alternate table rows
WHITE = RGBColor(0xFF, 0xFF, 0xFF)
FONT = 'Segoe UI'                     # Windows UI font; PowerPoint substitutes it elsewhere

# ---- Presentation -----------------------------------------------------------------------------
prs = Presentation()
prs.slide_width, prs.slide_height = Inches(13.333), Inches(7.5)   # 16:9
SW, SH = prs.slide_width, prs.slide_height
BLANK = prs.slide_layouts[6]          # layout 6 of the default template = blank (no placeholders)

S = 1.5                               # PNG px per CSS px (capture.js deviceScaleFactor)
L = Inches(0.5)                       # left margin of slide content
TOP = Inches(1.35)                    # top of content area, below the title bar


def text(slide, x, y, w, h, paras, size=18, color=DARK, bold=False, align=PP_ALIGN.LEFT, anchor=MSO_ANCHOR.TOP):
    """Add a word-wrapped text box.

    paras: list of paragraphs, each either a plain string or a tuple
    (string, options) where options may contain size, color, bold,
    bullet (True = prefix a bullet) and after (space after, pt).
    The keyword arguments are the defaults for paragraphs without options.
    """
    tb = slide.shapes.add_textbox(x, y, w, h)
    tf = tb.text_frame
    tf.word_wrap = True
    tf.vertical_anchor = anchor
    for i, p in enumerate(paras):
        s, o = (p, {}) if isinstance(p, str) else p
        # A new text frame already has one empty paragraph: use it for the first.
        para = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        para.alignment = align
        r = para.add_run()
        r.text = ('•  ' if o.get('bullet', False) else '') + s     # simple typed bullet
        f = r.font
        f.name = FONT
        f.size = Pt(o.get('size', size))
        f.bold = o.get('bold', bold)
        f.color.rgb = o.get('color', color)
        para.space_after = Pt(o.get('after', 8))
    return tb


def frame(title, subtitle=None):
    """New content slide: teal title bar, optional grey subtitle, slide number bottom right."""
    s = prs.slides.add_slide(BLANK)
    bar = s.shapes.add_shape(MSO_SHAPE.RECTANGLE, 0, 0, SW, Inches(1.0))
    bar.fill.solid()
    bar.fill.fore_color.rgb = TEAL
    bar.line.fill.background()        # no outline
    text(s, Inches(0.5), Inches(0.12), Inches(12.3), Inches(0.8), [title], size=30, color=WHITE, bold=True,
         anchor=MSO_ANCHOR.MIDDLE)
    if subtitle:
        text(s, Inches(0.5), Inches(1.1), Inches(12.3), Inches(0.5), [subtitle], size=16, color=GREY)
    # Slide number (the slide was just added, so the count is its number).
    text(s, SW - Inches(1.2), SH - Inches(0.45), Inches(0.9), Inches(0.35), [str(len(prs.slides))],
         size=11, color=GREY, align=PP_ALIGN.RIGHT)
    return s


def picture(slide, name, x, y, maxw, maxh, border=True):
    """Insert screenshot `name`, scaled to fit inside maxw x maxh and centred in that box.

    Returns (left, top, width, height, scale) where scale = slide EMU per
    image pixel; the overview slide uses it to place callouts on the image.
    """
    iw, ih = Image.open(P(name)).size
    k = min(maxw / iw, maxh / ih)                 # keep the aspect ratio
    w, h = int(iw * k), int(ih * k)
    l, t = x + (maxw - w) // 2, y + (maxh - h) // 2
    pic = slide.shapes.add_picture(P(name), l, t, w, h)
    if border:                                    # thin grey frame separates light screenshots from the slide
        pic.line.color.rgb = RGBColor(0xC8, 0xD0, 0xD6)
        pic.line.width = Pt(0.75)
    return l, t, w, h, k


def badge(slide, n, cx, cy, d=Inches(0.42), fill=RED):
    """Round numbered callout (white number on a red disc) centred on (cx, cy)."""
    c = slide.shapes.add_shape(MSO_SHAPE.OVAL, int(cx - d / 2), int(cy - d / 2), d, d)
    c.fill.solid()
    c.fill.fore_color.rgb = fill
    c.line.color.rgb = WHITE                      # white ring keeps it readable on dark video
    c.line.width = Pt(1.5)
    tf = c.text_frame
    tf.margin_left = tf.margin_right = tf.margin_top = tf.margin_bottom = 0
    tf.vertical_anchor = MSO_ANCHOR.MIDDLE
    r = tf.paragraphs[0].add_run()
    r.text = str(n)
    tf.paragraphs[0].alignment = PP_ALIGN.CENTER
    r.font.size = Pt(14)
    r.font.bold = True
    r.font.color.rgb = WHITE
    r.font.name = FONT


def steps(slide, x, y, w, h, items, size=17):
    """Numbered step list. Each item is a plain string, or (bold heading, grey detail line)."""
    paras = []
    for i, it in enumerate(items, 1):
        if isinstance(it, tuple):
            paras.append((f'{i}.  {it[0]}', {'bold': True, 'size': size, 'after': 2}))
            paras.append((it[1], {'size': size - 3, 'color': GREY, 'after': 10}))
        else:
            paras.append((f'{i}.  {it}', {'size': size, 'after': 10}))
    return text(slide, x, y, w, h, paras)


# ---- Extra crops made from the full screenshots ----------------------------------------------
# r = region boxes (CSS px) from capture.js. The overview images run from the
# top of the page down to just below the marker row (10 CSS px margin).
r = json.load(open(P('sensor_rects.json')))
bottom_css = r['marks'][1] + r['marks'][3] + 10
full = Image.open(P('sensor_full.png'))
full.crop((0, 0, full.width, int(bottom_css * S))).save(P('sensor_overview.png'))
sim = Image.open(P('simulate_full.png'))
sim.crop((0, 0, sim.width, int(bottom_css * S))).save(P('simulate_overview.png'))
# Status pills (top right of the page, ending with the credit text): 6 CSS px
# margin left/top/bottom; on the right the crop runs to 8 CSS px from the page
# edge, because the nowrap credit text extends past the measured pills box.
pr = r['pills']
full.crop((int((pr[0] - 6) * S), int((pr[1] - 6) * S),
           full.width - int(8 * S), int((pr[1] + pr[3] + 6) * S))).save(P('sensor_pills.png'))

# ---- 1. Title ---------------------------------------------------------------------------------
s = prs.slides.add_slide(BLANK)
bg = s.shapes.add_shape(MSO_SHAPE.RECTANGLE, 0, 0, SW, SH)     # full-slide teal background
bg.fill.solid()
bg.fill.fore_color.rgb = TEAL
bg.line.fill.background()
text(s, Inches(0.8), Inches(1.1), Inches(6.6), Inches(1.7), ['Ear equalization recorder'], size=44, color=WHITE, bold=True)
text(s, Inches(0.8), Inches(3.1), Inches(6.6), Inches(2.4), [
    'Nasal pressure overlaid on the otoscope video during middle-ear equalization',
    ('How to set up the device and use the control panel', {'size': 18, 'color': RGBColor(0xCF, 0xE6, 0xE8)})],
    size=22, color=WHITE)
text(s, Inches(0.8), Inches(6.3), Inches(9), Inches(0.5),
     ['Teknosofen  ·  Arduino Nano + SSCDRRN001PDAA5  ·  web app v1.3'],
     size=14, color=RGBColor(0xCF, 0xE6, 0xE8))
picture(s, 'sensor_stage.png', Inches(7.6), Inches(1.4), Inches(5.3), Inches(4.7), border=False)

# ---- 2. Hardware ------------------------------------------------------------------------------
s = frame('1  The hardware', 'Arduino Nano + Honeywell SSCDRRN001PDAA5 analog pressure sensor, powered over USB')
picture(s, 'wiring.png', L, TOP + Inches(0.35), Inches(8.6), Inches(5.5))
steps(s, Inches(9.35), TOP + Inches(0.45), Inches(3.6), Inches(5.5), [
    ('Nose tube on port P1', 'Nasal olive → filter → tube with Nafion dryer → P1. Leave P2 open to room air.'),
    ('USB cable to the PC', 'Gives the sensor 5 V and carries the data (115200 baud, 50 samples/s, cmH2O).'),
    ('Otoscope camera to the PC', 'The Welch Allyn camera shows up as an ordinary USB webcam.'),
    ('Firmware', 'Flash with PlatformIO, environment nano_sensor (nano_simulate = test signal).'),
], size=16)

# ---- 3. CH340 driver --------------------------------------------------------------------------
s = frame('2  USB driver (CH340)', 'Most Nano clones use a CH340 USB-to-serial chip. Windows usually installs it by itself.')
steps(s, L, TOP + Inches(0.5), Inches(7.4), Inches(5.6), [
    ('Plug the Nano in and open Device Manager', 'Right-click Start → Device Manager → Ports (COM & LPT).'),
    ('"USB-SERIAL CH340 (COMx)" listed?', 'Then the driver is already installed: note the COM number and go on to the next slide.'),
    ('Shown as "USB2.0-Serial" with a yellow triangle?', 'Download CH341SER.EXE from the chip maker WCH: wch-ic.com/downloads/CH341SER_EXE.html'),
    ('Run CH341SER.EXE and click INSTALL', 'Administrator rights are needed. Then unplug and re-plug the Nano.'),
    ('Check Device Manager again', 'It should now show "USB-SERIAL CH340 (COMx)".'),
], size=17)
# Light info box on the right with the extra facts.
box = s.shapes.add_shape(MSO_SHAPE.ROUNDED_RECTANGLE, Inches(8.3), TOP + Inches(0.5), Inches(4.5), Inches(5.2))
box.fill.solid()
box.fill.fore_color.rgb = LIGHT
box.line.color.rgb = RGBColor(0xC8, 0xD0, 0xD6)
box.adjustments[0] = 0.05             # small corner radius
text(s, Inches(8.6), TOP + Inches(0.7), Inches(4.0), Inches(4.9), [
    ('Good to know', {'bold': True, 'color': TEAL, 'size': 18}),
    ('Device Manager entry when it works:', {'size': 14, 'color': GREY, 'after': 2}),
    ('USB-SERIAL CH340 (COM8)', {'size': 15, 'bold': True, 'after': 2}),
    ('USB ID 1A86:7523', {'size': 13, 'color': GREY, 'after': 12}),
    ('Linux: driver built in (ch341). macOS: usually built in, otherwise WCH\'s CH34x driver.', {'bullet': True, 'size': 14}),
    ('Original Nanos with an FTDI chip install automatically.', {'bullet': True, 'size': 14}),
    ('No COM port at all? Try another cable: many USB cables only carry power.', {'bullet': True, 'size': 14}),
    ('In the web page, pick the port named "USB-SERIAL CH340".', {'bullet': True, 'size': 14}),
], size=14)

# ---- 4. Page overview with callouts ------------------------------------------------------------
s = frame('3  The page at a glance', 'Open web/ear_pressure_recorder.html in Chrome or Edge (Web Serial is needed)')
l, t, w, h, k = picture(s, 'sensor_overview.png', L, TOP + Inches(0.35), Inches(8.3), Inches(5.65))


def at(rect, fx=0.0, fy=0.0):
    """Slide position of a point in a region: rect in CSS px, fx/fy = fraction of its width/height.

    CSS px -> PNG px (x S) -> slide EMU (x k, the picture's scale) + picture offset.
    """
    return l + rect[0] * S * k + rect[2] * S * k * fx, t + rect[1] * S * k + rect[3] * S * k * fy


# (region, fx, fy): where each badge sits. Chosen so the badges land on empty
# space or on a region's edge, not on top of the text they point at.
callouts = [('pills', -0.045, 0.5), ('stage', 0.5, 0.3), ('readout', 0.25, 0.5), ('actions', 0.62, 0.5),
            ('marks', 0.5, 0.5), ('sensor', 1.0, 0.08), ('camera', 1.0, 0.08), ('calibration', 1.0, 0.08)]
for i, (key, fx, fy) in enumerate(callouts, 1):
    badge(s, i, *at(r[key], fx, fy))
# Legend on the right: the same numbered badges with a short explanation.
labels = ['Status: sensor and camera', 'Live video with pressure overlay', 'Pressure now / peak / lowest',
          'Record, snapshot, save CSV', 'Event markers (M key)', 'Sensor connection', 'Camera choice',
          'Calibration and zero (Z key)']
y0 = TOP + Inches(0.5)
for i, lab in enumerate(labels, 1):
    yy = y0 + Inches(0.62) * (i - 1)
    badge(s, i, Inches(9.25), yy + Inches(0.2))
    text(s, Inches(9.6), yy, Inches(3.5), Inches(0.5), [lab], size=16, anchor=MSO_ANCHOR.MIDDLE)
text(s, Inches(9.0), y0 + Inches(0.62) * 8 + Inches(0.1), Inches(4), Inches(0.8),
     ['Below: whole-session chart, overlay settings and CSV export.'], size=13, color=GREY)

# ---- 5. Connect the sensor ---------------------------------------------------------------------
s = frame('4  Connect the sensor')
picture(s, 'sensor_sensor.png', L, TOP + Inches(0.2), Inches(5.2), Inches(3.9))
picture(s, 'sensor_pills.png', L, TOP + Inches(4.4), Inches(5.2), Inches(0.9))
text(s, L, TOP + Inches(5.35), Inches(5.2), Inches(0.4), ['Green = connected. Red = simulated data or error.'],
     size=13, color=GREY)
steps(s, Inches(6.2), TOP + Inches(0.3), Inches(6.7), Inches(5.6), [
    ('Click "Connect sensor"', 'Chrome lists the serial ports: choose "USB-SERIAL CH340 (COMx)" and click Connect.'),
    ('Wait 1–2 seconds', 'The Nano restarts when the port opens. Then the pill turns green: "connected · 50 Hz".'),
    ('Check the Device line', 'It shows firmware, mode (sensor or simulate), sensor type and sample rate.'),
    ('Check the Link line', '"0 rejected · 0 missing" means every sample arrived intact (checksums and numbering).'),
    ('Keep the baud rate at 115200', 'Only change it if the firmware was built with a different rate.'),
], size=17)

# ---- 6. Camera ---------------------------------------------------------------------------------
s = frame('5  Start the camera')
picture(s, 'sensor_camera.png', L, TOP + Inches(0.3), Inches(5.2), Inches(4.4))
steps(s, Inches(6.2), TOP + Inches(0.3), Inches(6.7), Inches(5.6), [
    ('Close the Welch Allyn viewer first', 'A webcam can only be used by one program at a time.'),
    ('Click "Start camera" and allow access', 'The browser asks once for permission to use the camera.'),
    ('Pick the otoscope in "Camera"', 'After the first start the list shows the camera names.'),
    ('Resolution', '"Auto" is fine; choose a fixed size if the image looks soft.'),
    ('Mirror / Flip', 'Turn the image so it matches what you see through the otoscope. These also apply to the recording.'),
], size=17)

# ---- 7. Calibration ----------------------------------------------------------------------------
s = frame('6  Units and zero')
picture(s, 'sensor_calibration.png', L, TOP + Inches(0.2), Inches(5.2), Inches(5.6))
steps(s, Inches(6.2), TOP + Inches(0.3), Inches(6.7), Inches(5.6), [
    ('"Sensor sends" is set automatically', 'The Nano reports cmH2O and the page picks that up from its status line.'),
    ('"Show as": choose the display unit', 'cmH2O, mmHg, Pa, kPa, ... The CSV file always contains Pa as well.'),
    ('Zero with the nose olive open to the air', 'Click "Zero now" or press Z. Auto-zero runs once each time the sensor connects.'),
    ('Scale factor stays 1', 'Use it only to correct a sensor checked against a reference.'),
    ('Readout averaging', 'Smooths the big numbers (100 ms is a good start); the trace and CSV are not averaged.'),
], size=17)

# ---- 8. Overlay settings -----------------------------------------------------------------------
s = frame('7  What is drawn on the video')
picture(s, 'sensor_overlay.png', L, TOP + Inches(0.15), Inches(4.2), Inches(5.75))
picture(s, 'sensor_stage.png', Inches(4.95), TOP + Inches(0.15), Inches(4.4), Inches(3.4))
text(s, Inches(9.6), TOP + Inches(0.15), Inches(3.4), Inches(5.8), [
    ('Reading', {'bold': True, 'after': 2}), ('Big number + peak, top left.', {'size': 14, 'color': GREY}),
    ('Pressure trace', {'bold': True, 'after': 2}), ('Window 5–60 s; range automatic or fixed min/max.', {'size': 14, 'color': GREY}),
    ('Size and opacity', {'bold': True, 'after': 2}), ('Scale the overlay; darken its background for contrast.', {'size': 14, 'color': GREY}),
    ('Video delay', {'bold': True, 'after': 2}), ('The camera image lags. Raise the delay until a pressure change lines up with the eardrum movement.', {'size': 14, 'color': GREY}),
    ('Label', {'bold': True, 'after': 2}), ('E.g. "Right ear", shown top right with the time.', {'size': 14, 'color': GREY}),
], size=17)
text(s, Inches(4.95), TOP + Inches(3.75), Inches(4.4), Inches(2), [
    'Everything you see in the video area, overlay included, is exactly what gets recorded and saved in snapshots.'],
    size=15, color=TEAL)

# ---- 9. Recording and markers ------------------------------------------------------------------
s = frame('8  Record and mark events')
picture(s, 'sensor_controls.png', L, TOP + Inches(0.2), Inches(12.3), Inches(1.3))
picture(s, 'sensor_readout.png', L, TOP + Inches(1.75), Inches(6.0), Inches(1.4))
steps(s, L, TOP + Inches(3.4), Inches(6.1), Inches(2.8), [
    ('"Start recording"', 'Records the video area to an MP4 (or WebM) file; stop to save it. The timer shows the length.'),
    ('"Snapshot (PNG)"', 'Saves the current picture with the overlay.'),
], size=16)
steps(s, Inches(6.9), TOP + Inches(1.75), Inches(6.0), Inches(4.4), [
    ('Mark the manoeuvre as it starts', 'Click Valsalva, Toynbee, Frenzel or Swallow: a dashed line appears in the trace and in the CSV.'),
    ('Free-text marker', 'Type a note and click "Mark" or press M.'),
    ('Peak and lowest', 'Hold the extremes since the last "Reset": handy for reading off the Valsalva pressure.'),
], size=16)

# ---- 10. Session chart + export ----------------------------------------------------------------
s = frame('9  Review the session and save the data')
picture(s, 'sensor_session.png', L, TOP + Inches(0.2), Inches(12.3), Inches(3.2))
picture(s, 'sensor_export.png', L, TOP + Inches(3.6), Inches(3.6), Inches(2.4))
steps(s, Inches(4.5), TOP + Inches(3.6), Inches(8.3), Inches(2.6), [
    ('Whole-session chart', 'Every sample since connecting; recordings are shaded red, markers dashed.'),
    ('"Save CSV"', 'Header lines (start time, units, zero offset, firmware), then time, raw and zeroed Pa, chosen unit, recording time and marker.'),
    ('CSV format', 'Choose "semicolon, decimal comma" for Swedish Excel. "Clear data" starts a new session.'),
], size=15)

# ---- 11. Simulated data warning ----------------------------------------------------------------
s = frame('10  Simulated data is always flagged')
picture(s, 'simulate_overview.png', L, TOP + Inches(0.2), Inches(7.6), Inches(5.7))
text(s, Inches(8.4), TOP + Inches(0.4), Inches(4.5), Inches(5.5), [
    ('When the firmware is built as nano_simulate (or "Simulated sensor" is ticked) the page shows:', {'after': 14}),
    ('a red frame and "SIMULATED DATA — not a patient measurement" in the video', {'bullet': True, 'size': 16}),
    ('a red sensor pill: "SIMULATED (firmware)"', {'bullet': True, 'size': 16}),
    ('a WARNING line at the top of the CSV file', {'bullet': True, 'size': 16, 'after': 14}),
    ('The banner cannot be switched off and is part of every recording and snapshot.', {'color': RED, 'bold': True}),
    ('For real measurements flash nano_sensor.', {'color': GREY, 'size': 16}),
], size=17)

# ---- 12. Troubleshooting -----------------------------------------------------------------------
s = frame('11  Troubleshooting')
rows = [('No COM port in the list', 'Install the CH340 driver (slide 3); try another USB cable or port.'),
        ('"Failed to open serial port"', 'Another program holds the port: close the PlatformIO Serial Monitor, Arduino IDE or another browser tab.'),
        ('Connected, but no numbers', 'Wait 2 s after connecting (Nano restart); check the baud rate is 115200.'),
        ('Rejected or missing samples', 'Loose cable or USB hub; connect directly to the PC.'),
        ('Pressure has the wrong sign', 'The tube is on P2: move it to P1.'),
        ('Reading is not 0 at rest', 'Zero (Z) with the olive open to room air.'),
        ('Camera is black or "in use"', 'Close the Welch Allyn viewer and other video apps, then Start camera again.'),
        ('Upload fails in PlatformIO', 'Pick a nano_... environment (not simulate/sensor, which are for the ESP32) and close the web page first.')]
tbl = s.shapes.add_table(len(rows) + 1, 2, L, TOP + Inches(0.3), Inches(12.3), Inches(5.4)).table
tbl.columns[0].width = Inches(4.0)
tbl.columns[1].width = Inches(8.3)
for ri, (a, b) in enumerate([('Problem', 'What to do')] + rows):   # row 0 = header
    for ci, val in enumerate((a, b)):
        cell = tbl.cell(ri, ci)
        cell.text = val
        f = cell.text_frame.paragraphs[0].runs[0].font
        f.name = FONT
        f.size = Pt(15)
        f.bold = (ri == 0 or ci == 0)                              # header row and problem column bold
        f.color.rgb = WHITE if ri == 0 else DARK
        cell.fill.solid()
        cell.fill.fore_color.rgb = TEAL if ri == 0 else (LIGHT if ri % 2 else WHITE)   # banded rows
        cell.vertical_anchor = MSO_ANCHOR.MIDDLE

prs.save(OUT)
print('saved', os.path.abspath(OUT), len(prs.slides), 'slides')
