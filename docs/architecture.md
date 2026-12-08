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

### Rover (on the line marker)

- Dual-band GNSS receiver giving an RTK fix at **10 Hz or faster**. 1 Hz is too slow for steering at walking pace (you move about 1.3 m between readings).
- Antenna mounted **low and rigid, directly above the paint nozzle**. A tall pole adds error when the marker tilts: on a 1 m pole, a 5 degree lean puts the line about 9 cm off.
- Bluetooth link to the phone (ESP32 bridge, or a receiver board with Bluetooth built in).
- Battery (USB power bank).

### Phone app

- Connects to the caster over mobile data, receives corrections and forwards them to the rover over Bluetooth.
- Reads the rover's position back.
- Stores pitch layouts (rugby union, football, cricket and so on) anchored to corner points recorded on the first visit.
- Guidance screen: distance off the line, steer left / right, paint on / paint off.

## Enclosures and mounts

All enclosures and mounts are 3D printed, with the print files kept in this repo under `enclosures/` so anyone can print their own:

- Rover box with the antenna mount sitting directly above the paint nozzle.
- Clamp to fit the line marker's handle or frame, plus a phone holder.
- Weatherproof base station box and an antenna bracket for the roof or a pole. Outdoor parts should be printed in PETG or ASA, not PLA, which softens in sun.

## Open questions

- **iPhone or Android?** Android Chrome can talk to Bluetooth devices from a web page (Web Bluetooth). iPhone Safari cannot, so iPhone would need a small native app, or a receiver that appears as the phone's own GPS.
- **Which receiver?** See [parts.md](parts.md). The trade-off is price against update rate and reliability.
- **Base on the roof:** permission from the club, cable route, power and internet access point.
- **Pitch layouts:** confirm dimensions for each pitch type against the governing body rules.
