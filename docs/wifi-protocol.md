# Rover over Wi-Fi: the page, the live position and setup

With option A the rover joins the phone's hotspot to fetch corrections (see [architecture.md](architecture.md)). While it is on the hotspot it also serves the phone page and the live position itself, over plain Wi-Fi. That works on an iPhone, which has no Web Bluetooth, and needs nothing on the internet.

Bluetooth stays as it is ([ble-protocol.md](ble-protocol.md)). Both work at the same time, so either can be tested.

![The phone page served by the rover code, with a live RTK fix](images/wifi-page-live-fix.jpg)

*The rover code (PC build) serving the page, with a live fix from the fake receiver and corrections it fetched itself.*

## Finding the rover

Open **http://rover.local/** on the phone that runs the hotspot.

`rover.local` is found with mDNS (Bonjour):

- **iPhone**: supported.
- **Android**: Android 12 and later resolve `.local` names (added to the DNS resolver in late 2021, [Android docs](https://source.android.com/docs/core/ota/modular-system/dns-resolver), [Esper](https://www.esper.io/blog/android-dessert-bites-26-mdns-local-47912385)), but not on mobile data or VPN networks. Older Android and Chrome do not resolve `.local` at all ([Home Assistant forum](https://community.home-assistant.io/t/detail-mdns-android-os-limitations-on-the-web-server-components-documentation/374099)). We found no report either way of a phone reaching a device **on its own hotspot** by name, so this needs a test on real phones.

If the name does not work, these give the address:

1. **The setup page** shows it (`Rover address: http://...`) once the rover has joined the hotspot. See "First-time setup" below.
2. **Bluetooth**: reading the Settings characteristic gives an `ip=` line, for example `ip=172.20.10.2`.
3. **The phone's hotspot screen** lists connected devices. The rover calls itself `rover`. Many Android phones show its address there.
4. **iPhone hotspots** always use `172.20.10.x`, and the first device to join usually gets `172.20.10.2`.
5. **The USB serial log** prints `Wi-Fi: joined, rover page at http://...`.

## What the rover serves

The same as the simulator's WebSocket server (`sim/pmsim/ws_server.py`), so a page that works with the simulator works with the rover.

| Address | What |
|---------|------|
| `GET /` | The phone page (`index.html`), stored gzipped in flash |
| `GET /<file>` | Other page files (today `browser-check.html`) |
| `WS /rover` | The live link, below |
| `WS /corrections` | Opens, then closes at once with code 1000 and the reason `the rover gets corrections itself over Wi-Fi`. The simulator relays corrections here; the rover does not need to |
| `GET /setup`, `POST /setup` | The setup page, below |
| `GET /status.json` | Wi-Fi, NTRIP and fix state and the rover's address. Never a password or the caster user |

**`/rover` WebSocket:**

- **Text frames from the rover**: NMEA, whole sentences, sometimes several in one frame. GGA, RMC and GST at 10 Hz. Join the text and split on `\n`, as for the Position characteristic.
- **Binary frames from the rover**: the 20-byte Status record (version 2, same layout as the Status characteristic) once a second. Its MTU field is `0`, meaning no packet limit.
- **Binary frames from the phone**: RTCM3 corrections (option B), up to 16 KB per message, sent straight to the receiver. As with Bluetooth, they are counted but not sent on while the rover's own Wi-Fi corrections are flowing, so two streams never mix.
- The rover pings every 10 s. A client silent for 30 s is dropped. A client that falls 16 KB (about 6 s of positions) behind is dropped rather than sent stale positions. The page should reconnect when the socket closes.
- At most 6 connections at once (page loads and WebSockets together).
- A WebSocket or form post from another site's page is refused (`403`): the browser's `Origin` header must match the address the request went to. So a web page the phone happens to open cannot drive the rover.

## First-time setup without Bluetooth

1. Switch the rover on. If no hotspot is saved, or it cannot join the saved one within a minute, it starts its own open Wi-Fi network called **PitchRTK-setup-XXXX** (XXXX is from its serial number, the same as the Bluetooth name).
2. Join that network on the phone. Most phones then open the setup page by themselves. If not, open **http://192.168.4.1/setup**.
3. Fill in the hotspot name and password, and the caster (for RTK2go: `rtk2go.com`, port `2101`, the mountpoint, and an email address as the user). Press **Save**.
4. Leave the setup network and switch the hotspot on. Most phones cannot join a network and run a hotspot at the same time. While nobody is on the setup network the rover looks for the hotspot every 10 s.
5. Once the rover joins the hotspot, the setup network stays on for one more minute and then switches off.

The setup page is also at `/setup` on the hotspot, for changes later. Bluetooth setup still works too.

How the form behaves:

- Password and user boxes are always empty. Leave one empty to keep what is saved. Tick "Hotspot has no password" for an open hotspot.
- Changing the caster clears the saved user and caster password, unless you type them again in the same save. Changing the hotspot name clears those and the hotspot password the same way, and a new hotspot password alone also clears the caster login (someone else's hotspot could copy the name). So nobody can point the rover at their own caster, or at their own hotspot (NTRIP sends the login in plain text), and collect the saved email address.
- Every value gets the same checks as a Bluetooth write. If any value is wrong, nothing is saved, and the message names the box but never repeats what was typed.

## Known limits

- **The ESP32-S3 has 2.4 GHz Wi-Fi only.** On an iPhone, turn on **Maximise Compatibility** in Personal Hotspot. On Android, set the hotspot band to 2.4 GHz if it has the choice.
- **The hotspot must stay on** for the whole session, and the rover must stay joined. Some phones switch the hotspot off when nothing has been connected for a while; the rover reconnects once it is back.
- **The page is plain `http://`.** A device on a hotspot cannot get a certificate, and browsers keep these features for `https://` pages:
  - no service worker, so no offline install or "add to home screen" app;
  - no Screen Wake Lock, so the page cannot keep the screen on by itself;
  - no location from the phone's own GPS (not needed: the rover gives a better one).
- **Keeping the screen on.** The usual workaround is a short muted video played in a loop, started by a tap (browsers only play video after a tap). This works on iPhone Safari and Android Chrome. Or set the phone's screen timeout to its longest while marking. If the screen goes off, the browser pauses the page and the WebSocket drops; the page should reconnect when the screen comes back.
- **Mobile data.** Corrections are about 1.4 KB/s, so about 5 MB an hour.
- **The setup network is open and the setup page has no login.** It is only on while the rover is not on the hotspot. Someone nearby at that moment could change the settings, but can never read a password or the email back (see above). That is the same as Bluetooth, which also has no pairing.
- **Corrections in are passed on as they are.** Bytes a phone sends on `/rover` (or the Bluetooth Corrections characteristic) go to the receiver unchecked, as they arrive in pieces. So a device already on the hotspot or the setup network could send the receiver commands. Only the phone and the rover should be on the hotspot.
- **Bluetooth and Wi-Fi share one radio** on the ESP32-S3. Both together, at 10 Hz, needs testing on the real board.

## Changing the page

The page files are copied from a folder and gzipped into the firmware at build time by [`firmware/tools/embed_web.py`](../firmware/tools/embed_web.py). Every file at the top of the folder becomes `/<name>`, and `index.html` must be there.

- Default folder: `sim/web/` (the test page).
- ESP32 build: set `PITCHRTK_WEB_DIR` to another folder before `pio run`.
- PC build: `cmake -B build -DWEB_DIR=<folder>`.

Flash has room for a few hundred KB of page. Today it is 6.8 KB gzipped.

## Tested on the PC (9 December 2026)

The web server, the WebSocket and the setup page are plain C++ in `firmware/lib/pmcore`, so the PC build runs the exact code the ESP32 runs.

- Host unit tests: SHA-1 and the WebSocket handshake against the published examples, masked and fragmented frames fed byte by byte, bad frames refused, request parsing, form decoding, the setup form's rules, no secret ever in the setup page or `status.json`, and the server over real sockets (page, 404, 405, form post in two pieces, `/corrections` close, `/rover` both ways, ping, slow client dropped, captive portal redirect).
- `sim/tests/test_firmware_web.py`: the PC build with the fake receiver and fake caster. A WebSocket client gets 10 Hz NMEA with good checksums and 20-byte Status records, its RTCM reaches the receiver, the gzipped page is byte for byte `sim/web/index.html`, and the setup form saves settings that the NTRIP client then uses.
- In a browser: the page served by the PC build connected to `/rover` and showed RTK FIXED at 10 Hz (screenshot above). "Start corrections" showed the close reason. The setup page saved a new hotspot password, and neither the password nor the email appeared in the page or the log.

Not yet tested on the real board: see "What still needs real hardware" in [firmware/README.md](../firmware/README.md).
