# Simulator

Software stand-ins for the rover, so the phone app and the corrections path can be tested before any hardware is bought.

**It cannot prove accuracy.** The positions are made up. Whether the real receiver holds a 2 cm fix is still a hardware test (Stage 1 in [the test plan](../docs/test-plan.md)).

What is here:

- **Fake rover** (`python -m pmsim rover`). Walks a path and streams NMEA at 10 Hz, following [docs/ble-protocol.md](../docs/ble-protocol.md). Takes in RTCM corrections and logs them. Runs over a WebSocket (works today) or Bluetooth LE (see the limits below).
- **Test page** (`web/index.html`). A reference phone client: connects, shows the fix, forwards corrections in packet-sized writes, and gives straight-line steer left / right guidance.
- **Corrections check** (`python -m pmsim ntrip`). Connects to a real RTK2go mountpoint and reports which RTCM messages arrive and how often.
- **Browser check** (`web/browser-check.html`). Shows whether a web page can reach the caster. Short answer: no. See [architecture.md](../docs/architecture.md).

## Set up (Windows, once)

Needs Python 3.12 or newer. From the repo folder:

```powershell
cd sim
```

```powershell
python -m venv .venv
```

```powershell
.venv\Scripts\python -m pip install -r requirements.txt
```

## Run the fake rover

```powershell
.venv\Scripts\python -m pmsim rover
```

Then open <http://localhost:8765/> in Chrome and press **Connect WebSocket**. Press **Start corrections** to send fake RTCM through the page to the rover, the way the real app will.

Options (all have defaults):

| Option | Choices | Default |
|--------|---------|---------|
| `--path` | `line` (50 m out and back), `rect` (the 20 m x 10 m Stage 2 rectangle), `pitch` (rugby union outline, try lines and halfway) | `rect` |
| `--mode` | `fixed` (RTK fixed, about 1 cm noise), `float` (10-50 cm off), `lose-fix` (40 s cycle: fixed, float, GPS only, no fix), `dropouts` (fixed, but goes quiet for 1.5 s every 15 s), `realistic` (GPS only until corrections arrive, float for 8 s, then fixed; drops back if they stop) | `fixed` |
| `--transport` | `ws`, `ble`, `both` | `ws` |
| `--origin LAT,LON` | where the path starts | `52.0,-2.0` |
| `--heading` | compass direction the pitch faces | `0` |
| `--speed` | walking speed, m/s | `1.3` |
| `--noise` | noise multiplier, `0` for perfect | `1` |
| `--mtu` | fake Bluetooth packet size for writes; bigger writes are dropped and logged, to catch chunking bugs. `0` = no limit | `247` |
| `--seed` | fixed random seed for repeatable runs | random |
| `--corrections` | what the test page's corrections feed sends: `fake` frames, or `rtk2go` relayed live (needs the email, below) | `fake` |

Every run saves the RTCM bytes the rover received to `logs/` (git ignores it), and prints a summary every 5 seconds: fix, position, bytes, frames, CRC errors and message types.

Example, the hardest useful test:

```powershell
.venv\Scripts\python -m pmsim rover --path pitch --mode realistic --mtu 185
```

### From a phone (including iPhone)

Phone and PC on the same Wi-Fi. Find the PC's address with `ipconfig`, then open `http://<pc address>:8765/` on the phone and press **Connect WebSocket**. Windows may ask to let Python through the firewall the first time: allow it on private networks.

Bluetooth will not work from that page, because Web Bluetooth needs https. That is fine for testing the app logic.

## Bluetooth: what works and what does not

The Bluetooth code (`pmsim/ble_winrt.py`) talks straight to the Windows Bluetooth API. On the PC this was built on (Qualcomm FastConnect 7800, Windows 11 build 28120) **Windows refuses to advertise a GATT service**: it reports `Aborted` with no error code. Plain Bluetooth adverts do work on the same adapter, and the adapter says it supports the peripheral role, so the code gets as far as it can and then falls back to WebSocket with a clear message.

Things to try on another day:

- Disconnect other Bluetooth devices (earbuds especially, as LE Audio can hold the radio), or toggle Bluetooth off and on, then run with `--transport ble`.
- Try another Windows PC or a cheap USB Bluetooth dongle.
- Without the PC: the free **nRF Connect** app on an Android phone can act as a peripheral with the UUIDs from the protocol doc, which is enough to test the app's connect code.
- Or wait for the ESP32-S3, which costs £10 and is the real target anyway.

Why not the `bless` library? It was the first choice, but on Python 3.12 its Windows dependencies clash with current `bleak`, and once forced to install it hung waiting for the same advertising that Windows aborts. Talking to WinRT directly is about 150 lines and gives a clearer error.

## Check the real corrections (RTK2go)

RTK2go wants an email address as the user name. **It is never put in the repo.** Either set it for this window:

```powershell
$env:RTK2GO_EMAIL = "someone@example.com"
```

or create `sim/ntrip.env` (git ignores it) containing one line, `RTK2GO_EMAIL=someone@example.com`.

Then:

```powershell
.venv\Scripts\python -m pmsim ntrip --mount Dclt --seconds 60
```

It prints bytes per second and a table of message types with how often each arrives. Add `--save logs\dclt.rtcm3` to keep the raw bytes.

To list the mountpoints nearest a place (no login needed):

```powershell
.venv\Scripts\python -m pmsim sourcetable --near 52.38,-2.21
```

Do not hammer RTK2go: it bans addresses that send it requests it does not like.

## Pitch marking prototype

A whole marking job, end to end on the PC: tie the pitch to the ground with two pegs, then step through every peg and line of a rugby union pitch with live guidance. A simulated person can walk it for you, steered only by the screen.

**It proves the guidance logic, not the accuracy.** The rover's noise and the person are both models.

### Try it in the browser

```powershell
.venv\Scripts\python -m pmsim rover --path walk --mode realistic
```

Open <http://localhost:8765/pitch.html> (works at phone size). Tick **Auto** so the page presses Record and Next for the simulated walker, press **Connect WebSocket**, then **Start corrections** (realistic mode stays on GPS only until corrections arrive). The walker goes to peg A, then peg C, then follows the job. **Next** skips ahead; **Near me** zooms the diagram.

Without Auto you press the buttons yourself. With `--path walk` the walker waits until the page connects.

### Run a whole pitch with no browser

```powershell
.venv\Scripts\python -m pmsim mark
```

Marks the whole pitch in `fixed`, `realistic` and `lose-fix` modes (about 5-10 s each, faster than real time) and prints a table of how far off each line the paint went. `--modes fixed,dropouts`, `--seed`, `--heading`, `--length`, `--width`, `--in-goal` and `--json results.json` are there too. It needs Node.js, because the guidance is the page's own JavaScript.

How it fits together, ten times a simulated second:

```
rover (fix mode, noise) --NMEA--> guidance.js in Node --screen--> walker --> rover ...
```

The guidance gets the rover's real NMEA text, the same as the page. The walker sees only the screen, never the plan, so a mistake in the guidance (a wrong left or right, a bad setup) puts paint in the wrong place. Scoring uses the walker's true position, which only the simulator knows.

### What the guidance does

- **Setup.** Stand on peg A, press Record; stand on peg C, press Record. Each Record averages 2 s of RTK fixed positions and refuses if the rover is moving. The two pegs fix the origin and which way the pitch faces (rotation only, no stretching). If they are more than 5 cm further apart or closer than the width says, it warns. The setup is saved on the phone for next time.
- **Position.** Latitude and longitude to metres with the WGS84 ellipsoid (the same maths as `pmsim/geo.py`), then rotated into pitch metres.
- **Lines.** Go to a start point 1 m before the line, then: how far off the line, as "Steer left 4 cm" relative to the way you walk; how far along; paint on between `from` and `to`, and on and off at each dash, with a countdown ("Paint OFF in 2.7 m"). Paint goes off if you are more than 10 cm off the line.
- **Pegs.** Distance and direction to the nearest peg still to go in ("1.2 m ahead, 30 cm left"), and "On the spot" within 2 cm.
- **Only on an RTK fix.** Anything but GGA quality 4, or no GGA for 0.5 s, turns the screen grey and paint off.
- **After a fix loss** mid-line, the person has walked on a bit with the paint off, so it says "Back up 82 cm to where the paint stopped" before painting again.

### The simulated walker

`pmsim/walker.py`. Kept simple:

| Trait | Value |
|---|---|
| Reaction | acts on the screen as it was 0.4 s ago |
| Speed | 1.4 m/s between jobs, 1.1 m/s painting, slower on short marks |
| Wobble | a slowly wandering sideways drift (about 3 cm/s) |
| Steering | does nothing while the screen says "On line" (2 cm), then drifts back gently |
| Paint timing | reads the countdown and tries to press on time, with about 0.08 s error each press |
| Fix lost | lets go of the trigger and stops, after its reaction time |

### Results (seed 1, pitch facing 37 degrees)

Error is how far the paint was from the line, sideways. Gaps are dash ends painted a little late or early (about 12 cm each). "Paint with no fix" is paint put down after the fix went, before the person reacted: the phone cannot stop the spray, only tell the person.

| Mode | Max cm | Mean cm | Gaps (total cm) | Overspray cm | Missed dashes | Paint with no fix cm (longest) | Paint called with no fix | Pegs (worst cm) |
|---|---|---|---|---|---|---|---|---|
| fixed | 8.4 | 2.1 | 60 (735) | 228 | 0 of 64 | 0 (0) | 0 | 23 (4.7) |
| realistic | 7.6 | 2.2 | 56 (760) | 236 | 0 of 64 | 44 (44) | 0 | 23 (4.7) |
| lose-fix | 8.0 | 2.0 | 71 (889) | 176 | 0 of 64 | 1991 (44) | 0 | 23 (4.2) |
| dropouts | 7.4 | 2.0 | 67 (1104) | 195 | 0 of 64 | 4796 (44) | 0 | 23 (4.6) |

What it shows:

- The screen never called for paint without an RTK fix, in any mode.
- Losing the fix costs at most a reaction time of paint (44 cm here), and "Back up" stops it leaving gaps.
- The sideways error is mostly the person's wobble, not the maths.
- Pegs far from the setup line are a few cm out (worst 4.7 cm at the far end). A 1 cm error on a setup peg over a 70 m baseline turns the pitch by about 0.01 degrees, which is about 2-3 cm 110 m away. Setup pegs further apart (say A and the far corner D), or a longer average when recording, would shrink this. Worth checking with real hardware.
- With a hand trigger, dash ends land about 10 cm early or late. A beep on the countdown, or an automatic valve, would help.

### Ian's app

The steps in `web/pitch-layout.js` have the same shape as the steps in Ian's app ([Gogzee/pitch-marker](https://github.com/Gogzee/pitch-marker), `index.html`): `kind`, `title`, `text`, `pts` for pegs, `from` / `to` for lines, `dashes` (x across the pitch, or y with `along: true`). The pitch sizes and dash positions match his, so a line here lands where his diagram draws it. **His repo has no licence, so no code was copied from it**; the layout is written fresh. Only rugby union is here. His `path` and `box` steps (arcs and boxes, for other sports) are not done yet.

To move into his app, `web/guidance.js` would go in as it is: `new PitchGuidance.Session({steps, setup})`, `feed(text)` with each Bluetooth notification, and `screen()` to draw. `web/pitch.html` shows the wiring.

### Simulator only

With `--path walk` the WebSocket carries two extra things, never on Bluetooth and not in the protocol: the page sends its screen as a JSON text frame (`{"screen": {...}}`), and the walker sends button presses back (`{"walker": "record"}`). The real rover never sees them.

### Tests for this part

`tests/js/guidance.test.js` (run by pytest with Node, or `node --test tests/js/guidance.test.js`) covers the layout, the two-peg frame at several headings, the width warning, left and right both ways along a line, dashes both ways, paint only on a fresh RTK fix, Back up, and auto marking pegs. `tests/test_guidance_js.py` checks the page's maths against the rover's. `tests/test_markrun.py` marks the whole pitch in fixed, lose-fix and realistic modes and fails if paint is ever called without a fix, a dash is missed, or the error grows (flipping the left and right sign makes it fail at once). `tests/test_scoring_walker.py` checks the scoring and the walker on their own.

| Path | What |
|------|------|
| `web/pitch.html` | the pitch marking page |
| `web/guidance.js` | guidance logic: NMEA, two-peg setup, line and peg guidance, the job session |
| `web/pitch-layout.js` | rugby union job steps, in Ian's step shape |
| `headless/guide-stdio.js` | runs `guidance.js` in Node for the headless run |
| `pmsim/walker.py` | the simulated person |
| `pmsim/markrun.py`, `pmsim/scoring.py` | the headless run and the scoring |
| `screenshots/` | the page at phone size |

## Tests

```powershell
.venv\Scripts\python -m pytest
```

They cover NMEA checksums and lat/lon formatting, the paths, the geo maths, RTCM framing and CRC, the Status record, the fix modes, and an end-to-end WebSocket run (connect, take fake corrections, forward them in chunks, check the rover counted every frame and refused an oversize write). No Bluetooth or internet needed.

## Files

| Path | What |
|------|------|
| `pmsim/protocol.py` | UUIDs and the 14-byte Status record |
| `pmsim/nmea.py` | GGA, RMC, GST sentences and parsing |
| `pmsim/paths.py`, `pmsim/geo.py` | paths in pitch metres, and conversion to lat/lon |
| `pmsim/engine.py` | the rover: fix modes, noise, RTCM intake |
| `pmsim/hub.py` | runs the rover at 10 Hz and sends to every client |
| `pmsim/ws_server.py` | WebSocket transport and the test pages |
| `pmsim/ble_winrt.py` | Bluetooth transport (Windows) |
| `pmsim/rtcm.py` | RTCM3 frame parser, CRC-24Q, fake frames |
| `pmsim/ntrip.py` | NTRIP client and sourcetable |
| `web/` | test page and browser check page |
