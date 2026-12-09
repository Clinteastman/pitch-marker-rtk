# Simulator

Software stand-ins for the rover, so the phone app and the corrections path can be tested before any hardware is bought.

**It cannot prove accuracy.** The positions are made up. Whether the real receiver holds a 2 cm fix is still a hardware test (Stage 1 in [the test plan](../docs/test-plan.md)).

What is here:

- **Fake rover** (`python -m pmsim rover`). Walks a path and streams NMEA at 10 Hz, following [docs/ble-protocol.md](../docs/ble-protocol.md). Takes in RTCM corrections and logs them. Runs over a WebSocket (works today) or Bluetooth LE (see the limits below).
- **Test page** (`web/index.html`). A reference phone client: connects, shows the fix, forwards corrections in packet-sized writes, and gives straight-line steer left / right guidance.
- **Corrections check** (`python -m pmsim ntrip`). Connects to a real RTK2go mountpoint and reports which RTCM messages arrive and how often.
- **Browser check** (`web/browser-check.html`). Shows whether a web page can reach the caster. Short answer: no. See [architecture.md](../docs/architecture.md).
- **Fake receiver and fake caster** (`python -m pmsim receiver`, `python -m pmsim caster`). A fake LG290P on a TCP port and a fake NTRIP caster (v1 and v2), for testing the rover firmware on a PC. See [firmware/README.md](../firmware/README.md).
- **Dress rehearsal** (`python -m pmsim rehearse`, or `.\rehearse.ps1`). Every real software part chained together: the fake LG290P carried by the simulated walker, the firmware core built for the PC with its own NTRIP client, and the pitch page in a real phone-sized Chrome, marking a whole pitch with faults set off mid-line. See [docs/dress-rehearsal.md](../docs/dress-rehearsal.md).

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

A whole marking job, end to end on the PC: tie the pitch to the ground with two pegs, then go through every peg and line of a rugby union pitch with live guidance. A simulated person can walk it for you, steered only by the screen.

**It proves the guidance logic, not the accuracy.** The rover's noise and the person are both models.

### Try it in the browser

```powershell
.venv\Scripts\python -m pmsim rover --path walk --mode realistic
```

Open <http://localhost:8765/pitch.html> at phone size. Press **Menu**, then **Connect**, then **Start corrections** (realistic mode stays on GPS only until corrections arrive). The walker goes to peg A and peg C, the page records them, then the walker follows the job on its own. **Next** skips ahead.

On localhost the box "Simulator: let the simulated walker press buttons" is ticked, so the walker can press Record and Next. With `--path walk` the walker waits until the page connects.

### The screen

Made for a phone in a fixed mount on the machine, portrait, read at arm's length in daylight. No touching while walking.

- **One big cue band** at the top, the same for every dash: `PUT DOWN in 1.5 m` (amber), `PUT DOWN NOW` (white, green edge), `PAINTING` (green), `LIFT FRONT in 3.2 m` (green), `LIFT NOW` (red). It beeps once at PUT DOWN NOW and twice at LIFT NOW, and buzzes where the phone can (Android; iPhones do not let web pages buzz). The machine is a transfer-wheel marker with no lever: you lift the front to stop painting.
- **A moving map** below it, heading-up like a sat-nav, about 12 m ahead. All lines faint, the line being painted now bold yellow, what is already painted solid white. The machine is drawn at the paint wheel.
- **How far off the line** only as a small number in the corner ("3 cm left").
- **A whole-pitch overview** in the corner, showing the lines done.
- **Hands-free** (on by default): pegs are marked when you stand still on them, and the next line comes up when a line is done.
- **Menu**: rover link, pitch size, setup, wheel offset and settings.

| Setup | Peg | PUT DOWN in | PUT DOWN NOW |
|---|---|---|---|
| ![setup](screenshots/1-setup.jpg) | ![peg](screenshots/2-peg.jpg) | ![put down in](screenshots/3-put-down-soon.jpg) | ![put down now](screenshots/4-put-down-now.jpg) |

| LIFT FRONT in | LIFT NOW | Menu |
|---|---|---|
| ![lift front in](screenshots/5-lift-front-in.jpg) | ![lift now](screenshots/6-lift-now.jpg) | ![menu](screenshots/7-menu.jpg) |

Checked in Chrome at iPhone (390 x 844) and Android (412 x 915) sizes against the simulator. **Not yet tried on a real iPhone or Android phone.**

### Place the pitch on a map (second way to set up)

Ian's idea: see where you are on a map, drop the pitch on it, turn it to fit, press Place, and the guidance runs from there. The two-peg setup is still there.

- **Place on map** (on the setup screen, or Menu, Place on map / adjust). The map centres on the rover's position, or the phone's own location before there is a fix (the phone's location needs https, so on `http://rover.local` it waits for the rover). The pitch is drawn full size and to scale.
- Drag the pitch to move it. Twist with two fingers, drag the yellow ring, or use the slider and the 0.1 and 1 degree buttons to turn it. Drag elsewhere to pan, pinch to zoom.
- **Nudge** in 1 cm, 10 cm or 1 m steps; the arrows point the way the pitch will move.
- **Place pitch here** saves it on the phone (same place as a peg setup, **Use saved setup** brings it back), so it can be marked again next week from the same spot.
- **Move to here** is the check: stand the wheel on a real corner (an old peg, say) and the pitch moves so its nearest planned peg is exactly there, keeping its angle. The box at the top says how far that peg is from you.

**How close it is, said on the screen too:** satellite photos are usually placed to about 1 to 3 m, so the pitch lands within a metre or two of where it looked. Its shape is still exact. Marking again from the saved spot repeats to about 1 cm, as RTK does. To re-mark an existing pitch, use the two-peg setup on its old corners, or Move to here on one corner.

| Place on map (iPhone size) | Adjust (Android size) | Guidance from a placed pitch |
|---|---|---|
| ![place](screenshots/8-place-on-map.jpg) | ![adjust](screenshots/10-place-adjust-android.jpg) | ![placed](screenshots/9-placed-guidance.jpg) |

**Map source: none built in.** We checked the terms on 9 Dec 2026, looking for satellite tiles that an open-source (MIT) page may load free, with no account, key or payment. None was clearly allowed, so the page ships with no map source:

- **Esri World Imagery**: the old tile address still answers with no key, but its terms link opens an app page with no readable terms. Esri's current basemap docs say tiles need an ArcGIS account and token ([basemaps docs](https://developers.arcgis.com/documentation/mapping-and-location-services/mapping/basemaps/), [terms of use](https://developers.arcgis.com/documentation/terms-of-use/)). Not clear enough to build in.
- **EOX Sentinel-2 cloudless**: non-commercial only, and letting others re-use it needs EOX's written permission ([licence](https://cloudless.eox.at/documentation/license)). Also 10 m pixels, too coarse to place a pitch.
- **OS Open Zoomstack**: free, but a drawn map, not photos.

So Menu, **Satellite map (optional)** takes a tile address (with `{z}`, `{x}`, `{y}`) and its credit line, for a source you are allowed to use (for example under your own account). Without one, or if the tiles do not load, the map is a plain 10 m grid with you and the pitch on it, which still works for placing a pitch against where you stand.

#### Satellite map (optional): use your own free key

The grid is the default. To see photos, get your own free key from a map provider and paste its tile address into the page. The key stays on your phone (in the browser's storage); it is never in this repo. Both providers below have a free tier and ask for an account, and both require their credit line on the map.

**Esri (ArcGIS Location Platform)**
1. Sign up for a free ArcGIS Location Platform account at [location.arcgis.com](https://location.arcgis.com/).
2. Create an API key with the basemap (static basemap tiles) privilege ([how](https://developers.arcgis.com/documentation/security-and-authentication/api-key-authentication/)).
3. In the page, Menu, Satellite map: paste the imagery tile address from Esri's [static basemap tiles docs](https://developers.arcgis.com/documentation/mapping-and-location-services/mapping/basemaps/introduction-static-basemap-tiles-service/), with your key on the end. It looks like `https://static-map-tiles-api.arcgis.com/arcgis/rest/services/static-basemap-tiles-service/v1/arcgis/imagery/static/tile/{z}/{y}/{x}?token=YOUR_KEY`.
4. Credit: "Powered by Esri" and the imagery sources, as in Esri's [attribution rules](https://developers.arcgis.com/documentation/esri-and-data-attribution/).
Terms: [ArcGIS terms of use](https://developers.arcgis.com/documentation/terms-of-use/).

**MapTiler**
1. Sign up for a free MapTiler Cloud account ([plans](https://www.maptiler.com/cloud/pricing/)); the key is on your account page.
2. Paste the satellite tile address from MapTiler's [tiles API docs](https://docs.maptiler.com/cloud/api/tiles/), with your key. It looks like `https://api.maptiler.com/tiles/satellite-v4/{z}/{x}/{y}?key=YOUR_KEY`.
3. Credit: as on MapTiler's [copyright page](https://www.maptiler.com/copyright/), for example "© MapTiler © OpenStreetMap contributors" and the imagery credit.
Terms: [MapTiler terms](https://www.maptiler.com/terms/).

Check the exact address on the provider's page: they change. The page fills in `{z}`, `{x}` and `{y}` in any order, and draws any tile size. If the tiles fail, it says so and shows the grid. So far the tile drawing is only checked against a local fake tile server, not a real provider.

The map is our own small canvas code (web mercator tiles, pan, zoom), not Leaflet or MapLibre, to keep the page small for the ESP32: the whole page is about 90 KB. Only the tiles, if set, come from the internet. The placing maths is in `guidance.js` (`placeFrame`, `movePlacement`, `rotatePlacement`, `Session.usePlacement`, `snapToNearest`), with tests.

### Served by the rover

The page will also be served by the rover's ESP32 over the phone's hotspot (`http://rover.local/pitch.html`). So:

- It is self-contained: `pitch.html`, `guidance.js` and `pitch-layout.js`, about 90 KB in all, no fonts or scripts from anywhere else, relative links only.
- The WebSocket address is the page's own host plus `/rover`. The Menu has a box to type another one (saved on the phone).
- It works on plain http. **Keeping the screen on:** the Wake Lock API needs https, so on `http://rover.local` the page falls back to a tiny muted video playing in a loop. That trick is untested on a real phone. If the screen still goes off, set the phone's Auto-Lock to Never.
- Bluetooth is optional (Chrome on Android or a PC, over https or localhost only). iPhone Safari uses the WebSocket.
- **The link comes back by itself.** If the WebSocket drops (the hotspot blinks, the rover restarts) the page tries again every 2 s with no tap; until then it says LINK LOST, and LIFT NOW if the wheel was down.
- **A reload carries on.** The page keeps the job on the phone (`pitchRtkJob`: the step, the pegs already in, and on a line where the paint stopped). If the page reloads within 2 hours (phones reload pages they put to sleep), it reconnects by itself and picks up at the same step, backing you up if you rolled on past planned paint. Finishing the pitch, or Redo setup, clears it. Beeps need one tap after a reload (a browser rule); the painted trail on the moving map starts afresh.

### Run a whole pitch with no browser

```powershell
.venv\Scripts\python -m pmsim mark
```

Marks the whole pitch in `fixed`, `realistic` and `lose-fix` modes (about 10-20 s each, faster than real time) and prints a table. `--modes fixed,dropouts`, `--seed`, `--heading`, `--length`, `--width`, `--in-goal`, `--wheel-offset 0.3`, `--wheel-side 0.12`, `--no-tip` and `--json results.json` are there too. `run_job(place={...})` in `pmsim/markrun.py` sets the pitch up as if placed on a map instead (with a made-up placing error, and optionally the corner check). It needs Node.js, because the guidance is the page's own JavaScript.

How it fits together, ten times a simulated second:

```
rover (fix mode, noise) --NMEA--> guidance.js in Node --screen--> walker --> rover ...
```

The guidance gets the rover's real NMEA text, the same as the page. The walker sees only the screen, never the plan, so a mistake in the guidance (a wrong left or right, a bad setup) puts paint in the wrong place. Scoring uses the walker's true position, which only the simulator knows.

### What the guidance does

- **Setup.** Push the paint wheel onto peg A, stand still, press Record; the same on peg C. Each Record averages 2 s of RTK fixed positions and refuses if the rover is moving. The two pegs fix the origin and which way the pitch faces (rotation only, no stretching). If they are more than 5 cm further apart or closer than the width says, it warns. The setup is saved on the phone for next time.
- **Position.** Latitude and longitude to metres with the WGS84 ellipsoid (the same maths as `pmsim/geo.py`), then rotated into pitch metres.
- **Heading** comes from movement only: the RMC course above 0.3 m/s, or successive fixes 0.5 m apart. It holds the last heading when you stop. No phone compass, because the phone sits on a metal machine. On a line the map faces along the line.
- **Wheel offset.** If the antenna is not over the paint wheel, set where the wheel is from the antenna, in cm, facing the way the machine goes: **ahead** (+, or - for behind) and **right** (+, or - for left). Both default to 0. Everything (setup pegs, pegs, lines, the map) then uses the wheel; a small note on the map shows the offset in use ("offset 12 cm fwd, 4 cm left"). Older saved settings (one number) load as the ahead part.
  - **Measure it:** tape from the point under the antenna to where the wheel touches the grass, along the machine and across it.
  - **Or calibrate it on a peg** (Menu, Settings): walk the wheel straight onto any peg, stand still for a few seconds, **Record 1**. Walk on, loop round, and come back onto the same peg from the other side, **Record 2**. The wheel was in the same place both times, so the two antenna positions and the two directions give the offset (half way between them when the turn is 180 degrees; `solveOffset` in `guidance.js` solves it exactly). It shows the result, how far round you turned and how still you held, and says to try again if the turn was under 150 degrees, the offset is over 1.5 m, or you were not still. Then **Save** or **Try again**. The direction comes from walking on, so walk the last metre straight; a 5 degree error in it moves a 30 cm offset by about 2.6 cm.

  | Offset in use, on the map | Offset settings and calibrating |
  |---|---|
  | ![offset note](screenshots/11-offset-note.jpg) | ![offset settings](screenshots/12-offset-settings.jpg) | At setup it uses the way you pushed the machine onto the peg, so push it straight on and do the last few cm without turning it. With an offset set, the page needs to know which way the machine faces before it can say where the wheel is: after a saved setup or a map placement loaded with the machine standing still, it shows **WALK A FEW STEPS** (no guidance, no pegs marked) until you move about half a metre.
- **Lines.** Go to a start point 1 m before the line, then the cue band counts down to each put-down and lift, with "NOW" about 0.4 s early to allow for reaction time. Paint stops if the wheel is more than 10 cm off the line.
- **Lifting the front tips the machine back** 5-10 degrees, so the antenna moves back a few cm. The guidance ignores a step back of up to 15 cm, so the cue does not flicker back to PAINTING.
- **Pegs.** Distance to the nearest peg still to go in, "PEG HERE" within 2 cm.
- **Only on an RTK fix.** Anything but GGA quality 4, or no GGA for 0.5 s: `LIFT NOW` (red) for the whole outage if you were painting, else `WAIT FOR FIX` (grey). Losing the rover link counts as losing the fix.
- **After a fix loss** mid-line, if any planned paint was passed while the fix was out (even just before a dash), it says `BACK UP 82 cm` to just before it. A line is never marked done with its end still unpainted.

### The simulated walker

`pmsim/walker.py`. Kept simple:

| Trait | Value |
|---|---|
| Reaction | acts on the screen as it was 0.4 s ago, give or take 0.08 s each time |
| Speed | 1.4 m/s between jobs, 1.1 m/s painting, slower on short marks |
| Wobble | a slowly wandering sideways drift (about 3 cm/s) |
| Steering | does nothing within 2 cm of the line, then drifts back gently |
| Paint wheel | down when the cue band says PUT DOWN NOW or PAINTING, up otherwise; never flicks it faster than 0.3 s |
| Lifting the front | tips the antenna back 0.4 m x sin(5-10 degrees), plus up to 2 cm sideways |
| Last few cm onto a peg | nudges without turning the machine |
| Fix lost | lifts the front and stops, after its reaction time |

### Results (seed 1, pitch facing 37 degrees)

Error is how far the paint was from the line, sideways. **Dash ends** is how far each painted end landed from its planned end, along the line. **Put down / lift bias**: + means late. "Paint with no fix" is paint put down after the fix went, before the person reacted: the phone cannot lift the wheel, only tell the person.

| Mode | Max cm | Mean cm | Dash ends max / mean cm | Put down / lift bias cm | Gaps (total cm) | Overspray cm | Missed dashes | Paint with no fix cm (longest) | Paint called with no fix | Pegs (worst cm) | Setup pegs off by cm |
|---|---|---|---|---|---|---|---|---|---|---|---|
| fixed | 8.4 | 2.1 | 25.6 / 7.8 | 3.5 / 0.3 | 44 (534) | 399 | 0 of 64 | 0 (0) | 0 | 23 (3.6) | -0.7 |
| realistic | 8.2 | 2.1 | 25.4 / 8.3 | 5.1 / 0.2 | 51 (631) | 371 | 0 of 64 | 44 (44) | 0 | 23 (3.6) | -0.7 |
| lose-fix | 8.8 | 2.1 | 32.1 / 9.2 | 5.8 / -2 | 55 (782) | 337 | 0 of 64 | 1639 (44) | 0 | 23 (3.7) | -1.9 |
| dropouts | 8.2 | 2.1 | 32.4 / 9.4 | 7.5 / -1.1 | 57 (833) | 325 | 0 of 64 | 4257 (44) | 0 | 23 (3.7) | -0.5 |
| fixed, wheel 0.3 m ahead | 8.1 | 2.1 | 26.2 / 8.3 | 4 / 0.9 | 44 (561) | 430 | 0 of 64 | 0 (0) | 0 | 23 (3) | -0.6 |
| realistic, wheel 0.3 m ahead | 8.4 | 2.1 | 29.5 / 9.3 | 7 / -1.7 | 57 (814) | 315 | 0 of 64 | 44 (44) | 0 | 23 (3) | -0.6 |
| fixed, wheel 0.2 m ahead, 0.12 m right | 8.3 | 2.1 | 33.1 / 8.7 | 5.3 / 0.6 | 50 (649) | 407 | 0 of 64 | 0 (0) | 0 | 23 (3.6) | -0.9 |
| realistic, wheel 0.2 m ahead, 0.12 m right | 8.3 | 2.1 | 29.6 / 9.1 | 7.4 / -1.7 | 57 (812) | 291 | 0 of 64 | 44 (44) | 0 | 23 (3.6) | -0.9 |

What it shows:

- The screen never called for paint, or the wheel down, without an RTK fix, in any mode.
- Losing the fix costs at most a reaction time of paint (44 cm here), and BACK UP stops it leaving gaps.
- The sideways error is mostly the person's wobble, not the maths.
- Dash ends land about 8-9 cm from plan on average. **Put-downs land 3-8 cm late; lifts are on time.** (Before a scoring fix these read about 15 cm late: the score dropped the first tick of each stroke.) Worth timing with Ian on the real machine before changing the cue's 0.4 s lead (`CUE_LEAD_S` in `guidance.js`).
- A wheel 0.3 m ahead of the antenna, or 0.2 m ahead and 0.12 m to the side, makes no real difference, as long as the offset is set. Left at 0 with the wheel 12 cm to the side, the lines are about 12 cm out on average and pegs up to 40 cm out (the setup pegs were approached from different directions), which the score shows.
- **Calibrating on a peg** (`run_calibration` in `pmsim/markrun.py`, the walker doing it): 30 cm ahead comes back as 30.1 cm; 12 cm ahead, 4 cm left as 12.2 cm, 4.0 cm; 20 cm behind, 15 cm right as 20.2 cm, 14.3 cm. A 90 degree turn is called out.
- **Placed on a map** (seed 1): placed exactly, it marks like a peg setup (pegs worst 3 cm). Placed 0.94 m out (0.8 m across, 0.5 m back), every peg is 93-97 cm out, all the same way: the shape holds, the whole pitch moves. Turned 0.5 degrees, the far corners move up to 62 cm. Standing on corner A and pressing Move to here pulls it back to a normal score.
- Pegs far from the setup line are a few cm out. A 1 cm error on a setup peg over a 70 m baseline turns the pitch by about 0.01 degrees, which is about 2-3 cm 110 m away. Setup pegs further apart (say A and the far corner D) would shrink this.

### Ian's app

The steps in `web/pitch-layout.js` have the same shape as the steps in Ian's app ([Gogzee/pitch-marker](https://github.com/Gogzee/pitch-marker), `index.html`): `kind`, `title`, `text`, `pts` for pegs, `from` / `to` for lines, `dashes` (x across the pitch, or y with `along: true`). The pitch sizes and dash positions match his, so a line here lands where his diagram draws it. **His repo has no licence, so no code was copied from it**; the layout and the page are written fresh. Only rugby union is here. His `path` and `box` steps (arcs and boxes, for other sports) are not done yet.

To move into his app, `web/guidance.js` would go in as it is: `new PitchGuidance.Session({steps, setup, auto, wheelOffset})`, `feed(text)` with each notification, and `screen()` to draw (`screen().cue` is the cue band). `web/pitch.html` shows the wiring.

### Simulator only

With `--path walk` the WebSocket carries two extra things, never on Bluetooth and not in the protocol: the page sends its screen as a JSON text frame (`{"screen": {...}}`), and the walker sends button presses back (`{"walker": "next", "step": 9}`). The page only sends them when the simulator box in the Menu is ticked (it is ticked by itself only on localhost), so the real rover never sees them.

When the real firmware serves the page (the dress rehearsal) it ignores these extras, so they go on a socket of their own: open the page with `?sim=ws://HOST:PORT/sim` in its address and run `python -m pmsim receiver --path walk --sim-port PORT`.

### Tests for this part

`tests/js/guidance.test.js` (run by pytest with Node, or `node --test tests/js/guidance.test.js`) covers the layout, the two-peg frame at several headings, the width warning, left and right, dashes both ways, the cue wording, tipping without flicker, paint only on a fresh RTK fix, BACK UP (including the two cases Codex found), heading from movement, the wheel offset, and auto marking pegs. `tests/test_guidance_js.py` checks the page's maths against the rover's. `tests/test_markrun.py` marks the whole pitch in fixed, lose-fix, realistic and wheel-offset runs, and placed on a map (exact, a metre out, and a metre out then snapped to a corner), and fails if paint is ever called without a fix, a dash is missed, the error grows or the dash ends drift (flipping the left and right sign makes it fail at once). `tests/test_scoring_walker.py` checks the scoring and the walker on their own.

| Path | What |
|------|------|
| `web/pitch.html` | the pitch marking page |
| `web/guidance.js` | guidance logic: NMEA, two-peg setup, heading, cues, line and peg guidance, the job session |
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

`tests/test_rehearsal.py` covers the dress rehearsal's parts (the fault hooks, the walker's side channel, the Wi-Fi relay) and, when Playwright (`requirements-rehearsal.txt`), Chrome and the firmware host build are there, the page in a real browser getting its link back by itself and carrying on after a reload. Without them that one test is skipped.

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
| `pmsim/receiver.py` | fake LG290P on TCP, for the firmware's PC build |
| `pmsim/caster.py` | fake NTRIP caster, v1 and v2, with logins and dropped streams |
| `pmsim/rehearsal.py`, `rehearse.ps1` | the dress rehearsal: everything chained together, faults, scoring ([docs](../docs/dress-rehearsal.md)) |
| `requirements-rehearsal.txt` | Playwright, only for the dress rehearsal |
| `web/` | test page and browser check page |
