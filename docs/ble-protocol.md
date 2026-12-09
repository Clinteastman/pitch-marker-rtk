# Rover Bluetooth protocol (version 1)

This is the contract between the rover box (ESP32-S3 bridge plus GNSS receiver) and the phone app. The real firmware must follow it, and the simulator in [`sim/`](../sim/) already does, so the app can be built and tested before the hardware arrives.

It is kept small on purpose. The ESP32 does almost nothing clever: it passes NMEA text from the receiver to the phone, and passes RTCM3 bytes from the phone to the receiver.

```
  GNSS receiver  --UART NMEA-->   ESP32-S3  --BLE notify-->   phone
  GNSS receiver  <--UART RTCM3--  ESP32-S3  <--BLE write---   phone (gets RTCM from the caster)
```

## Advertising

- Device name: `PitchRTK-` plus 4 hex digits from the chip's MAC, for example `PitchRTK-3F9A`. The simulator uses `PitchRTK-SIM`.
- Advertise the service UUID below, so the app can filter on it in `navigator.bluetooth.requestDevice({filters: [{services: [SERVICE]}]})`.
- No pairing or bonding. Anyone in range can connect. That is fine for a line marker; it holds no secrets.
- One phone at a time.

## Service and characteristics

All UUIDs share one random base. Only the second group changes.

| Name | UUID | Properties | Direction |
|------|------|-----------|-----------|
| Service | `7aa4c24e-0000-468a-ae24-e8dd6aa3ac72` | | |
| Position (NMEA) | `7aa4c24e-0001-468a-ae24-e8dd6aa3ac72` | notify | rover to phone |
| Corrections (RTCM3) | `7aa4c24e-0002-468a-ae24-e8dd6aa3ac72` | write, write without response | phone to rover |
| Status | `7aa4c24e-0003-468a-ae24-e8dd6aa3ac72` | read, notify | rover to phone |

## MTU (packet size): read this first

A Bluetooth LE packet starts small: 23 bytes, of which 20 carry data. Bigger packets need an "MTU exchange" when the phone connects.

- The firmware must ask for the largest MTU it can (517) as soon as a phone connects. ESP32 NimBLE and Android both support this.
- The firmware reports the MTU it ended up with in the Status characteristic (below). Web Bluetooth gives the page no other way to find it.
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

## Status characteristic (read and notify)

14 bytes, little-endian, sent once a second and on change. Fits a 20-byte packet, so it works before the MTU exchange.

| Offset | Size | Field | Notes |
|-------:|-----:|-------|-------|
| 0 | 1 | protocol version | `1` |
| 1 | 1 | fix quality | Same as GGA q, 0 to 5 |
| 2 | 1 | satellites used | |
| 3 | 1 | flags | bit 0: RTCM arrived in the last 2 s; bit 1: receiver UART alive |
| 4 | 2 | correction age | units of 0.1 s; `0xFFFF` = none yet |
| 6 | 4 | RTCM bytes received | total since power on, wraps |
| 10 | 2 | MTU | negotiated ATT MTU; `0` = no limit (WebSocket) |
| 12 | 2 | battery | millivolts; `0` = not measured |

A phone that sees a higher protocol version than it knows should warn but still try: fields will only ever be added at the end.

## WebSocket version (no Bluetooth, for testing)

The simulator also offers the same protocol over a WebSocket, so the app side can be tested without Bluetooth and on an iPhone. It is a test tool only. The real rover does not do this.

- URL: `ws://<pc address>:8765/rover`
- Text frame from rover: one or more NMEA sentences, same as the Position characteristic.
- Binary frame from rover: the 14-byte Status record.
- Binary frame from phone: RTCM3 bytes, same as the Corrections characteristic. The simulator can enforce a fake MTU (`--mtu`) and will reject writes that are too big, to catch chunking bugs.

## Changes

| Version | Change |
|--------:|--------|
| 1 | First version |
