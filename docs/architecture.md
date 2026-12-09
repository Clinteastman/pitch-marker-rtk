# Architecture

## Parts of the system

### Base station (fixed, on a roof)

- Dual-band GNSS receiver in base mode, outputting RTCM3 corrections.
- Dual-band antenna on a roof or pole mount with a clear view of the sky.
- A small computer (ESP32 or Raspberry Pi) that pushes the corrections to an NTRIP caster over the club's internet.
- Mains or PoE power, weatherproof box.
- Its position is surveyed once and then fixed. Because the base never moves, pitch coordinates saved in the app line up week after week.

### NTRIP caster

- A server that relays corrections from the base to anyone who connects.
- RTK2go is free. Publishing the base there also helps other people in the area.
- A self-hosted caster is an option later if RTK2go is unreliable.
- Live check, 8 December 2026 (`python -m pmsim ntrip`, 90 s on mountpoint `Dclt`, Kidderminster, the nearest RTK2go base found, about 32 km from the club): caster replied `ICY 200 OK`, 1,385 bytes/s (11 kbit/s), 748 frames, no CRC errors. Messages: MSM7 for GPS, GLONASS, Galileo and BeiDou (1077, 1087, 1097, 1127) and legacy 1004/1012, all every 1 s; base position 1005, antenna 1008 and receiver names 1033 every 10 s; ephemeris 1019, 1020, 1042, 1046 every 1 to 3 s; GLONASS biases 1230 every 30 s. That is everything an LG290P rover needs, but 32 km is beyond the 10 to 20 km where RTK fixes are reliable, which is why the plan has its own base.

### Rover (on the line marker)

- Dual-band GNSS receiver giving an RTK fix at **10 Hz or faster**. 1 Hz is too slow for steering at walking pace (you move about 1.3 m between readings).
- Antenna mounted **low and rigid, directly above the paint nozzle**. A tall pole adds error when the marker tilts: on a 1 m pole, a 5 degree lean puts the line about 9 cm off.
- Link to the phone: Bluetooth, or Wi-Fi over the phone's hotspot (ESP32 bridge, or a receiver board with Bluetooth built in).
- Battery (USB power bank).

### Phone app

- Gets corrections from the caster over mobile data to the rover. A web page cannot fetch them itself (see "the browser problem" below), so either the rover fetches them through the phone's hotspot, or a relay is needed.
- Reads the rover's position back.
- Stores pitch layouts (rugby union, football, cricket and so on) anchored to corner points recorded on the first visit.
- Guidance screen: distance off the line, steer left / right, paint on / paint off.

### Rover to phone link

The Bluetooth contract (service, characteristics, NMEA out, RTCM in, packet sizes) is in [ble-protocol.md](ble-protocol.md). With option A the rover is also on the phone's hotspot, so it serves the phone page and the live position over Wi-Fi as well, which works on an iPhone (no Web Bluetooth there): see [wifi-protocol.md](wifi-protocol.md). A simulator in [`sim/`](../sim/) follows it, so the app can be built and tested before any hardware is bought. Notes on what Ian's current app would need to change are in [phone-app-notes.md](phone-app-notes.md).

## Getting corrections to the rover: the browser problem

The first plan was for the phone app (a web page on GitHub Pages, so https) to fetch corrections from RTK2go over mobile data and pass them to the rover over Bluetooth. **A web page cannot do this directly.** Tested on 8 December 2026 with the built-in browser (Chromium 156) and [`sim/web/browser-check.html`](../sim/web/browser-check.html):

| Test | From an https page | From an http page |
|------|--------------------|-------------------|
| `fetch("http://rtk2go.com:2101/")` | Blocked: "Mixed Content". The request never leaves the browser | Request goes out, but the reply is blocked: "No 'Access-Control-Allow-Origin' header" (CORS) |
| `new WebSocket("ws://rtk2go.com:2101/...")` | Blocked at once: "An insecure WebSocket connection may not be initiated from a page loaded over HTTPS" | Fails: the caster does not speak WebSocket |

And from a plain Python client on the same PC:

- **No https.** RTK2go has no TLS on ports 2101, 2102 or 443, so there is no secure address to switch to.
- **No CORS.** The caster sends no CORS headers. Sending the email login needs an `Authorization` header, which makes the browser send a CORS "preflight" (`OPTIONS`) first. RTK2go answered that with `403` and "You have just sent nonsense to the NTRIP Caster... Connection dropped and marked a bad." So a browser trying this risks getting the phone's IP address banned.
- **Not quite HTTP.** NTRIP v1 replies `ICY 200 OK` instead of `HTTP/1.1 200 OK`, which `fetch()` does not accept. NTRIP v2 is real HTTP, but RTK2go still demands the email login, so the preflight problem stays.
- An http page is no way round it: Web Bluetooth only works on https (or localhost), so an http page could fetch nothing and also could not talk to the rover.

So something other than the web page has to talk NTRIP. The options:

| Option | How | Good | Bad |
|--------|-----|------|-----|
| **A. ESP32 fetches corrections itself** | The rover's ESP32-S3 joins the phone's Wi-Fi hotspot and runs a small NTRIP client. Bluetooth then only carries position to the phone | No server to run or pay for. No browser limits. Takes 1-1.5 KB/s of traffic off the Bluetooth link, so the packet size worry goes away. Same rover works with any phone that has a hotspot | Phone hotspot must be on. Wi-Fi name, password and mountpoint must be set in the ESP32 once (a settings characteristic over Bluetooth, or a setup page). A bit more battery |
| B. Small relay over secure WebSocket | A Cloudflare Worker (it can open raw TCP with `connect()`) logs in to RTK2go and passes the bytes to the page over `wss://`. The page forwards them to the rover as in [ble-protocol.md](ble-protocol.md) | Rover firmware stays dumb. Uses the protocol already written | A server someone has to own and keep running. Free-plan CPU limits on long connections need checking. Every user reaches RTK2go from Cloudflare addresses, which RTK2go may limit. The email sits in the Worker as a secret |
| C. Own caster with https and CORS | Run a caster behind a TLS proxy that adds CORS headers | Full control | Most work and the most to maintain |
| D. Native app wrapper | Wrap Ian's page in a small Android app (for example Capacitor) that can open raw TCP | No server | Leaves "just open a web page" behind; app store or side-loading |

**Recommendation: option A, the ESP32 fetches its own corrections over the phone's hotspot.** It needs no server and nothing for the club to maintain, it removes the hardest part of the Bluetooth link (RTCM writes and packet sizes), and the ESP32-S3 in the Stage 1 kit already has Wi-Fi. Keep option B as the fallback if hotspots prove unreliable in testing. The Corrections characteristic stays in the protocol so either way works, and the simulator already exercises it. Option A firmware is in [`firmware/`](../firmware/): on 9 December 2026 it was proven on a PC against the simulator and in one 100 s live run against RTK2go, but not yet on real hardware.

Since the rover is on the hotspot anyway, it also serves the phone page itself at `http://rover.local/` and sends the live position over a WebSocket, so the whole thing stays local and works on an iPhone. Bluetooth stays, so both can be tested. Setting it up needs no Bluetooth either: with no hotspot saved, the rover starts its own setup network with a setup page. The catch is that a page on a local device is plain `http://`, which means no offline install and no Screen Wake Lock, and the hotspot must stay on. Details and workarounds in [wifi-protocol.md](wifi-protocol.md).

What still needs proving with hardware: that a phone's hotspot and Chrome with Bluetooth can run together for an hour without dropping, and the battery cost.

## Enclosures and mounts

All enclosures and mounts are 3D printed, with the print files kept in this repo under `enclosures/` so anyone can print their own:

- Rover box with the antenna mount sitting directly above the paint nozzle.
- Clamp to fit the line marker's handle or frame, plus a phone holder (a published bike handlebar mount, shortlist in [`enclosures/phone-mount/`](../enclosures/phone-mount/)).
- Weatherproof base station box and an antenna bracket for the roof or a pole. Outdoor parts should be printed in PETG or ASA, not PLA, which softens in sun.

## Open questions

- **iPhone or Android?** Android Chrome can talk to Bluetooth devices from a web page (Web Bluetooth). iPhone Safari cannot, so iPhone would need a small native app, or a receiver that appears as the phone's own GPS.
- **Which receiver?** See [parts.md](parts.md). The trade-off is price against update rate and reliability.
- **Base on the roof:** permission from the club, cable route, power and internet access point.
- **Pitch layouts:** confirm dimensions for each pitch type against the governing body rules.
