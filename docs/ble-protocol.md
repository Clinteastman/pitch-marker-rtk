# Rover Bluetooth protocol (version 2)

This is the contract between the rover box (ESP32-S3 bridge plus GNSS receiver) and the phone app. The real firmware must follow it, and the simulator in [`sim/`](../sim/) already does, so the app can be built and tested before the hardware arrives.

It is kept small on purpose. The ESP32 passes NMEA text from the receiver to the phone. Corrections (RTCM3) reach the receiver one of two ways:

- **Wi-Fi (option A, the plan).** The ESP32 joins the phone's hotspot and fetches corrections from the NTRIP caster itself. The phone only sets this up once, through the Settings characteristic.
- **Bluetooth (option B, the fallback).** The phone gets corrections from a relay and writes them to the Corrections characteristic.

```
  GNSS receiver  --UART NMEA-->   ESP32-S3  --BLE notify-->   phone
  GNSS receiver  <--UART RTCM3--  ESP32-S3  <--NTRIP over the phone's Wi-Fi hotspot-- caster
  GNSS receiver  <--UART RTCM3--  ESP32-S3  <--BLE write---   phone (relay fallback)
```

The firmware that follows this is in [`firmware/`](../firmware/).

## Advertising

- Device name: `PitchRTK-` plus 4 hex digits from the chip's MAC, for example `PitchRTK-3F9A`. The simulator uses `PitchRTK-SIM`.
- Advertise the service UUID below, so the app can filter on it in `navigator.bluetooth.requestDevice({filters: [{services: [SERVICE]}]})`.
- No pairing or bonding. Anyone in range can connect. The rover does store the hotspot password and the caster login (see Settings), but it never sends them back out. A stranger in Bluetooth range could overwrite the settings, but could not get the login out: pointing the rover at a different caster or a different hotspot (a new name, or a new password for the same name) clears the saved user and caster password unless they are sent again in the same change. So the rover never sends the saved email to someone else's caster, or across someone else's network (NTRIP sends the login in plain text). That is a nuisance, not a leak, and fine for a line marker.
- One phone at a time.

## Service and characteristics

All UUIDs share one random base. Only the second group changes.

| Name | UUID | Properties | Direction |
|------|------|-----------|-----------|
| Service | `7aa4c24e-0000-468a-ae24-e8dd6aa3ac72` | | |
| Position (NMEA) | `7aa4c24e-0001-468a-ae24-e8dd6aa3ac72` | notify | rover to phone |
| Corrections (RTCM3) | `7aa4c24e-0002-468a-ae24-e8dd6aa3ac72` | write, write without response | phone to rover |
| Status | `7aa4c24e-0003-468a-ae24-e8dd6aa3ac72` | read, notify | rover to phone |
| Settings | `7aa4c24e-0004-468a-ae24-e8dd6aa3ac72` | read, write, notify | both (version 2) |

## MTU (packet size): read this first

A Bluetooth LE packet starts small: 23 bytes, of which 20 carry data. Bigger packets need an "MTU exchange" when the phone connects.

- The firmware must ask for the largest MTU it can (517) as soon as a phone connects. ESP32 NimBLE and Android both support this.
- The firmware reports the MTU it ended up with in the Status characteristic (below). Web Bluetooth gives the page no other way to find it. Until the exchange it reports 23, never 0 (0 means "no limit" and is only for the WebSocket test version).
- **The phone must never write more than `MTU - 3` bytes in one write.** Android can cut a longer write short without an error, which would silently corrupt corrections.
- Until the phone has read Status, it uses 20-byte writes.

Why it matters: corrections run at about 1 to 1.5 KB per second (RTK2go lists 11,920 bit/s for the Kidderminster base). A page that waits for each write to finish gets roughly 30 to 100 writes a second. At 20 bytes a write that is too slow; at 180 or more it is easy. So in practice we need an MTU of at least 185, which every phone from the last few years supports.

## Position characteristic (NMEA out)

- Plain ASCII NMEA 0183 sentences, each ending `\r\n`, exactly as the receiver sends them.
- 10 updates a second. Each update is a GGA and an RMC sentence, and may also have a GST.
- A notification carries up to `MTU - 3` bytes. A sentence can be split across two notifications, and one notification can hold more than one sentence. **The phone must join the bytes and split on `\n`.** It must not assume one sentence per notification.
- The phone checks each sentence's checksum and drops any that fail.
- The phone must ignore sentence types it does not know (GSA, GSV, VTG and so on). The firmware may pass them through.
- Talker IDs vary (`GN`, `GP`, `GA`...). Match on the last three letters (`GGA`, `RMC`, `GST`).

### GGA (position and fix quality)

```
$GNGGA,124501.20,5200.0000108,N,00200.0001863,W,4,28,0.6,52.14,M,48.50,M,1.2,0000*7E
       time      lat           N  lon            W  q  sats hdop alt   M  sep   M  age refid
```

| Field | Meaning |
|-------|---------|
| time | UTC `hhmmss.ss` |
| lat | `ddmm.mmmmmmm` (degrees, then minutes to 7 decimal places, which is about 0.2 mm) |
| lon | `dddmm.mmmmmmm` |
| q | Fix quality, see below |
| sats | Satellites used |
| hdop | Horizontal dilution of precision |
| alt | Height above mean sea level, metres |
| sep | Geoid separation, metres |
| age | Age of the last corrections, seconds. Empty if none |
| refid | Base station ID. Empty if none |

Fix quality, the number the app cares about most:

| q | Meaning | What the app does |
|---|---------|-------------------|
| 0 | No fix | Show "No position". Lat and lon fields are empty |
| 1 | GPS only (metres off) | Show position, block marking |
| 2 | DGPS (about half a metre) | Block marking |
| 4 | **RTK fixed** (1 to 2 cm) | **Marking allowed** |
| 5 | RTK float (10 to 50 cm) | Block marking, show "waiting for fix" |

Only q = 4 is good enough to paint.

### RMC (speed and heading)

```
$GNRMC,124501.20,A,5200.0000108,N,00200.0001863,W,2.53,90.0,081226,,,R,V*38
```

Used for speed over ground (knots) and course (degrees true). The mode letter after the two empty fields is `R` for RTK fixed, `F` for float, `A` for GPS only, `D` for DGPS, `N` for no fix. Status `V` (second field) means no valid fix.

### GST (optional, accuracy estimate)

```
$GNGST,124501.20,0.012,0.012,0.010,0.0,0.012,0.010,0.020*49
```

Standard deviation of latitude, longitude and height in metres (fields 6, 7, 8). The LG290P can output it. If present, the app can show "about 1 cm" next to the fix.

## Corrections characteristic (RTCM3 in)

- The phone writes raw RTCM3 bytes, as they come from the caster, in chunks of at most `MTU - 3` bytes.
- Use **write without response** for speed. Wait for each write's promise before sending the next, or Chrome throws "GATT operation already in progress".
- Chunk edges do not matter. RTCM3 has its own framing (`0xD3` start byte, length, CRC). The firmware just copies bytes to the receiver's UART in the order they arrive. It does not need to parse them.
- The firmware may parse frames anyway, to count them for the Status characteristic. It must still forward every byte.
- **When the rover is getting corrections over Wi-Fi itself, it does not forward writes here.** Two streams mixed on one UART would cut each other's frames. Writes are still accepted (no error), just not passed on. Once Wi-Fi corrections have stopped for 5 seconds, writes here are forwarded again. Status flag bit 2 shows which source is in use.

## Status characteristic (read and notify)

Little-endian, sent once a second and when the fix changes. Version 1 was 14 bytes. Version 2 (the firmware) is 20 bytes: the same 14, then 6 more for Wi-Fi and NTRIP. Both fit a 20-byte packet, so Status works before the MTU exchange. The simulator still sends version 1.

| Offset | Size | Field | Notes |
|-------:|-----:|-------|-------|
| 0 | 1 | protocol version | `1` or `2` |
| 1 | 1 | fix quality | Same as GGA q, 0 to 5 |
| 2 | 1 | satellites used | |
| 3 | 1 | flags | bit 0: RTCM arrived in the last 2 s; bit 1: receiver UART alive; bit 2 (v2): the last corrections came over Wi-Fi, not Bluetooth |
| 4 | 2 | correction age | units of 0.1 s; `0xFFFF` = none yet |
| 6 | 4 | RTCM bytes received | total passed to the receiver since power on, wraps |
| 10 | 2 | MTU | negotiated ATT MTU; `0` = no limit (WebSocket only) |
| 12 | 2 | battery | millivolts; `0` = not measured |
| 14 | 1 | Wi-Fi (v2) | 0 not set up; 1 joining the hotspot; 2 connected |
| 15 | 1 | NTRIP (v2) | 0 caster not set up; 1 waiting (for Wi-Fi, or before the next try); 2 connecting; 3 receiving corrections |
| 16 | 1 | last NTRIP result (v2) | 0 none yet; 1 OK; 2 could not connect; 3 login refused; 4 mountpoint unknown or offline; 5 refused (other); 6 timed out; 7 caster closed the connection |
| 17 | 1 | NTRIP version (v2) | 1 or 2 as set; 0 if no caster is set |
| 18 | 2 | NTRIP tries (v2) | connection attempts since power on, wraps |

A phone that sees a higher protocol version than it knows should warn but still try: fields will only ever be added at the end. A phone must accept a record of 14 bytes or more, and read the version 2 fields only if byte 0 is 2 or more and the record is at least 20 bytes long.

## Settings characteristic (version 2)

How the phone tells the rover which hotspot to join and which caster to use. Saved in the ESP32's flash, so it is done once.

**Writing.** Plain text lines, `key=value`, each ending in `\n`. Lines can be split across writes and one write can hold several lines: the rover joins the bytes and acts on each `\n`. Nothing is used until an `apply` line, so a half-finished change never reaches the caster.

| Key | Value | Notes |
|-----|-------|-------|
| `ssid` | hotspot name, 1 to 32 bytes | |
| `pass` | hotspot password, 8 to 63 characters, or empty for an open hotspot | secret |
| `host` | caster, for example `rtk2go.com` | letters, digits, dots and dashes |
| `port` | 1 to 65535 | default `2101` |
| `mount` | mountpoint, for example `Dclt` | letters, digits, `.`, `-`, `_` |
| `user` | caster user name. RTK2go wants an email address | secret. No spaces or `:` |
| `ntrippass` | caster password | secret. Default `none` (RTK2go ignores it) |
| `ntrip` | `1` or `2` | NTRIP version. Default `1`, which RTK2go answers with `ICY 200 OK` |
| `gga` | `0` or `1` | Send our position to the caster. Default `0`. Only turn on for mountpoints whose sourcetable says they need it (network or "nearest base" mountpoints) |

| Command line | Does |
|--------------|------|
| `apply` | Save the changes to flash and use them (rejoin Wi-Fi if the hotspot changed, reconnect to the caster if it changed) |
| `cancel` | Throw away changes not yet applied |
| `forget` | Clear every setting (still needs `apply`) |

Example, as one write after the MTU exchange:

```
ssid=Chris phone
pass=hotspot-password
host=rtk2go.com
port=2101
mount=Dclt
user=someone@example.com
apply
```

**Replies.** Every line gets a short notification: `ok <key>`, `ok apply`, or `err <key>: <reason>`, for example `err port: 1 to 65535`. Before `ok apply` there can be `note` lines: `note user cleared: the caster changed, send user again` (or `the hotspot changed`) when the caster or the hotspot changed without a new user, the same for `ntrippass reset`, and `note pass cleared: the hotspot changed, send pass again` when the hotspot changed without a new password. A reply never contains a value, so a password can never come back out. Unknown keys get `err unknown key` and lines without `=` that are not a command get `err unknown command`, again without repeating what was sent. Lines over 200 bytes get `err line too long`.

**Reading** gives the saved settings as the same `key=value` lines, except the secrets, which read `set` or `unset`:

```
ssid=Chris phone
pass=set
host=rtk2go.com
port=2101
mount=Dclt
user=set
ntrippass=set
ntrip=1
gga=0
ip=172.20.10.2
```

The `ip=` line is only there while the rover is on the hotspot. It is the address of the rover's own page (see [wifi-protocol.md](wifi-protocol.md)).

The firmware never logs, reads back or notifies the hotspot password, the caster user (email) or the caster password.

**Being kind to the caster.** RTK2go bans addresses that send it requests it does not like, so the firmware checks every value before saving it and is careful about reconnecting: one connection at a time, never two tries within 5 s, failed tries wait 5 s doubling to 5 minutes, and a refusal (wrong login, unknown mountpoint) waits 2 minutes doubling to 30 minutes. A stream that ran for a minute or more resets the wait.

## WebSocket version (no Bluetooth)

The simulator also offers the same protocol over a WebSocket, so the app side can be tested without Bluetooth and on an iPhone. The real rover offers the same WebSocket on the phone's hotspot, at `ws://rover.local/rover`, and serves the page too: see [wifi-protocol.md](wifi-protocol.md).

- URL: `ws://<pc address>:8765/rover`
- Text frame from rover: one or more NMEA sentences, same as the Position characteristic.
- Binary frame from rover: the Status record (14 bytes from the simulator, 20 bytes, version 2, from the rover). The MTU field is `0`: no limit.
- Binary frame from phone: RTCM3 bytes, same as the Corrections characteristic. The simulator can enforce a fake MTU (`--mtu`) and will reject writes that are too big, to catch chunking bugs.

## Changes

| Version | Change |
|--------:|--------|
| 1 | First version |
| 2 | Settings characteristic. Status grows to 20 bytes with Wi-Fi and NTRIP fields and flag bit 2. Corrections written over Bluetooth are not forwarded while Wi-Fi corrections are flowing. MTU reads 23, never 0, before the exchange. A new caster or hotspot clears the saved login unless it is sent again (`note` replies). Settings read adds `ip=`. The rover serves the page and the WebSocket itself ([wifi-protocol.md](wifi-protocol.md)) |
