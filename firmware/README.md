# Rover firmware (ESP32-S3)

Runs on the ESP32-S3 in the rover box, between the Quectel LG290P receiver and the phone. It does four things:

1. **Receiver to phone.** Reads NMEA from the LG290P over a UART (10 updates a second) and sends it to the phone as Bluetooth LE notifications, as in [docs/ble-protocol.md](../docs/ble-protocol.md).
2. **Corrections.** Joins the phone's Wi-Fi hotspot, logs in to an NTRIP caster (RTK2go), and writes the RTCM3 corrections to the receiver's UART. This is option A in [docs/architecture.md](../docs/architecture.md).
3. **Settings.** The phone sets the hotspot and the caster once, through a Settings characteristic or the rover's own setup page. They are kept in flash.
4. **The phone page over Wi-Fi.** On the hotspot it serves the phone page at `http://rover.local/` and sends the live position over a WebSocket, so it works on an iPhone too. With no hotspot set, it starts its own setup network. See [docs/wifi-protocol.md](../docs/wifi-protocol.md).

The Corrections characteristic still works, so the relay fallback (option B) needs no firmware change.

**Status: built and tested on a PC only.** Nothing has been flashed yet. See "What still needs real hardware" at the end.

## How it is laid out

| Path | What |
|------|------|
| `lib/pmcore/src/` | All the logic, in plain C++ with no Arduino calls: NMEA framing, notification chunking, the Status record, RTCM3 framing and CRC-24Q, the NTRIP client, settings, and the web server (HTTP, WebSocket, setup page) over plain sockets. Built for the ESP32 and for the PC |
| `src/main.cpp` | ESP32 wiring only: UART, Bluetooth (NimBLE), Wi-Fi (hotspot, setup network, mDNS), flash |
| `tools/embed_web.py` | Gzips the phone page (`../sim/web/` by default) into a header at build time, for both builds |
| `host/` | PC build: unit tests, and `pmrover_host`, the same core driven over TCP for the integration run |
| `platformio.ini` | ESP32-S3 build |

Because the PC build uses the same `pmcore` code, the PC tests and the live run test what will go on the chip. Only `src/main.cpp` is not run on the PC.

## Wiring

| LG290P | ESP32-S3 | |
|--------|----------|---|
| TXD1 | GPIO 18 (RX) | NMEA in |
| RXD1 | GPIO 17 (TX) | RTCM out |
| GND | GND | |

UART at 460800 baud (the LG290P default). Change `GNSS_RX_PIN`, `GNSS_TX_PIN` and `GNSS_BAUD` in `src/main.cpp` or with `-D` flags in `platformio.ini`. The log goes to the USB port at 115200 baud.

The receiver itself must be set to send GGA, RMC and GST at 10 Hz on that UART and to take RTCM3 in. The firmware does not configure it yet; do that once with Quectel's QGNSS tool.

## Build for the ESP32-S3

Needs PlatformIO (`pip install platformio`). From this folder:

```powershell
pio run -e esp32s3
```

To flash, once there is a board on USB:

```powershell
pio run -e esp32s3 -t upload
```

## Tests on the PC

Needs CMake, Ninja and a C++17 compiler. On Windows the MSYS2 UCRT64 `g++` works (`C:\msys64\ucrt64\bin` on the PATH). From this folder:

```powershell
cmake -S host -B host/build -G Ninja -DCMAKE_CXX_COMPILER=g++
```

```powershell
cmake --build host/build
```

```powershell
host/build/pmcore_tests
```

59 tests: NMEA framing and GGA, chunking, Status, RTCM3 framing and CRC, settings parsing (including that a new caster or hotspot clears the saved login), the NTRIP client (requests, replies, v2 chunked streams, backoff, drops, refusals, Wi-Fi loss and flapping, GGA upstream, and that logs never hold the login), and the web server (SHA-1, WebSocket frames, request parsing, the setup form and page, and the server over real sockets).

With the PC build in place, the simulator's tests (`cd ../sim`, then `.venv\Scripts\python -m pytest`) also run two end-to-end checks of it: one over the Bluetooth path, one over Wi-Fi.

## Integration run on the PC

Three windows, from the `sim` folder. First a fake LG290P on TCP port 5600 (it stays on a GPS-only fix until good corrections arrive, then goes float, then RTK fixed):

```powershell
.venv\Scripts\python -m pmsim receiver
```

Then a fake NTRIP caster. `--drop-after 30` cuts each stream after 30 seconds, to test reconnecting:

```powershell
.venv\Scripts\python -m pmsim caster --port 2111 --drop-after 30
```

Then the firmware core, with the settings a phone would send:

```powershell
..\firmware\host\build\pmrover_host --set ssid=Phone --set host=127.0.0.1 --set port=2111 --set mount=TEST --set user=someone@example.com --seconds 70 --wifi-down 50-55
```

`pmrover_host` options: `--receiver HOST:PORT`, `--set KEY=VALUE` (any Settings line, repeatable), `--user-env NAME` (take the caster user from an environment variable), `--seconds`, `--mtu` (for the fake phone), `--wifi-down A-B` (pretend the hotspot vanishes from A to B seconds), `--http PORT` (serve the phone page, `/rover` and `/setup`, as the ESP32 does). It ends with a `RESULT` line of counts.

To see the page in a browser, add `--http 8088` and open http://localhost:8088/, then press "Connect WebSocket". Leave out the `--set` lines to try the setup page at http://localhost:8088/setup instead.

### Against the real RTK2go

Keep it short and to one connection. The email stays out of the command line:

```powershell
$env:RTK2GO_EMAIL = "someone@example.com"
```

```powershell
..\firmware\host\build\pmrover_host --set ssid=Phone --set host=rtk2go.com --set mount=Dclt --user-env RTK2GO_EMAIL --seconds 100
```

## Results, 9 December 2026 (PC only)

| Run | What happened |
|-----|---------------|
| Fake caster, NTRIP v1, 70 s, stream cut at 30 s, Wi-Fi off from 50 to 55 s | 83,873 bytes sent by the caster, passed on by the firmware and received by the fake LG290P: all three counts equal. 242 frames, 0 bad CRC. Fix went GPS, float, then RTK fixed. After the cut it reconnected 5 s later; after Wi-Fi came back it reconnected 1 s later. 2,100 sentences reached the fake phone in 1,400 notifications of at most 182 bytes (MTU 185), none lost or corrupt |
| Fake caster, NTRIP v2 | `HTTP/1.1 200 OK` with chunked transfer decoded; 59 frames, 0 bad CRC; position sent in the `Ntrip-GGA` header |
| Unknown mountpoint | Caster sent its sourcetable; firmware waits 2 minutes before trying again |
| Wrong login | `401 Unauthorized`; firmware waits 2 minutes |
| Caster not running | Tries at 1 s, 6 s, 16 s, 36 s and so on, each wait twice the last, up to one try every 5 minutes |
| Phone page over Wi-Fi (`--http`), in a browser | Page served gzipped from the build; "Connect WebSocket" showed RTK FIXED at 10 Hz with the rover's own corrections; "Start corrections" showed the rover's close reason; the setup page saved a new hotspot password, which appeared nowhere in the page or the log. Screenshot in [docs/wifi-protocol.md](../docs/wifi-protocol.md) |
| **RTK2go, mountpoint Dclt, 100 s, one connection** | `ICY 200 OK`. 155,322 bytes (1,553 bytes/s), 819 frames, 0 bad CRC, 0 stray bytes. Message types 1004, 1005, 1008, 1012, 1019, 1020, 1033, 1042, 1046, 1077, 1087, 1097, 1127, 1230. The fake receiver reached RTK fixed on these corrections. The email appeared nowhere in the logs |

## How it behaves

- **Reconnecting.** One connection at a time, never two tries within 5 s. A failed try (no route, no reply, closed, no data for 30 s) waits 5 s, doubling to 5 minutes. A refusal (wrong login, unknown mountpoint, any other refusal) waits 2 minutes, doubling to 30 minutes, because RTK2go bans addresses that keep asking for things it has refused. A stream that ran for a minute resets the wait. Changing the caster settings starts again, still no sooner than 5 s after the last try.
- **Wi-Fi drops.** The NTRIP connection is closed at once and opened again 1 s after Wi-Fi is back (or later, if a wait is still running).
- **Two sources of corrections.** While Wi-Fi corrections are flowing, corrections written over Bluetooth are not forwarded, so the two never mix on the UART. Five seconds after Wi-Fi corrections stop, Bluetooth ones are forwarded again.
- **Secrets.** The hotspot password, the caster user (email) and the caster password are never logged, never readable over Bluetooth or Wi-Fi and never in a notification. Settings replies name the key, never the value. Changing the caster or the hotspot (name or password) clears the saved user and caster password unless they are sent again in the same change, and changing the hotspot clears its password the same way. So nobody can send the saved email to a caster of their own, or route it through a hotspot of their own (NTRIP sends the login in plain text).
- **Wi-Fi.** Joins the hotspot. If none is saved, or it cannot join within a minute, it also starts the open network `PitchRTK-setup-XXXX` with a setup page at http://192.168.4.1/setup. It turns that off a minute after joining the hotspot. While a phone is on the setup network it stops looking for the hotspot (looking hops channels and can knock the phone off).
- **Phone too slow.** NMEA waiting for the phone is held in a 4 KB buffer (one for Bluetooth, one for the WebSocket). If it fills, whole sentences are dropped, never half of one. With no phone connected the buffer is emptied, as old positions are no use. A WebSocket client 16 KB behind is dropped.
- **MTU.** The rover asks for 517. Until the exchange it uses 20-byte notifications and reports 23 in Status.

## What still needs real hardware

- Flashing and running on an ESP32-S3 at all: boot, NimBLE advertising, notifications to Chrome on Android.
- Wi-Fi and Bluetooth together on the one radio for an hour, with the phone's hotspot and Chrome's Bluetooth connection both up, and what that costs in battery.
- Real MTU exchange with the phone, and notification throughput at 10 Hz.
- The LG290P: its UART at 460800 baud, its message output set to GGA, RMC and GST at 10 Hz, and that it takes the RTCM and reaches RTK fixed. The PC run used a fake receiver.
- The NVS (flash) save and load of settings, and the Settings characteristic from a real phone page.
- How the phone's hotspot behaves when the phone locks, changes mast, or drops mobile data.
- The Wi-Fi page on real phones: whether `http://rover.local/` works from a phone to a device on its own hotspot (iPhone and Android), the WebSocket at 10 Hz alongside Bluetooth and NTRIP, and free memory with several browser connections open (static RAM is 19.6% of 320 KB; the heap use needs measuring on the board).
- The setup network: that phones open the setup page by themselves (captive portal), that saving and then switching the hotspot on works on iPhone and Android, and that the setup network turns off afterwards.
- Pin choice for the final board, and battery measurement (Status reports 0 mV for now).
