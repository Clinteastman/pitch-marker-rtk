# Simulator

Software stand-ins for the rover, so the phone app and the corrections path can be tested before any hardware is bought.

**It cannot prove accuracy.** The positions are made up. Whether the real receiver holds a 2 cm fix is still a hardware test (Stage 1 in [the test plan](../docs/test-plan.md)).

What is here:

- **Fake rover** (`python -m pmsim rover`). Walks a path and streams NMEA at 10 Hz, following [docs/ble-protocol.md](../docs/ble-protocol.md). Takes in RTCM corrections and logs them. Runs over a WebSocket (works today) or Bluetooth LE (see the limits below).
- **Test page** (`web/index.html`). A reference phone client: connects, shows the fix, forwards corrections in packet-sized writes, and gives straight-line steer left / right guidance.
- **Corrections check** (`python -m pmsim ntrip`). Connects to a real RTK2go mountpoint and reports which RTCM messages arrive and how often.
- **Browser check** (`web/browser-check.html`). Shows whether a web page can reach the caster. Short answer: no. See [architecture.md](../docs/architecture.md).
- **Fake receiver and fake caster** (`python -m pmsim receiver`, `python -m pmsim caster`). A fake LG290P on a TCP port and a fake NTRIP caster (v1 and v2), for testing the rover firmware on a PC. See [firmware/README.md](../firmware/README.md).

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
| `pmsim/receiver.py` | fake LG290P on TCP, for the firmware's PC build |
| `pmsim/caster.py` | fake NTRIP caster, v1 and v2, with logins and dropped streams |
| `web/` | test page and browser check page |
