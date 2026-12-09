# Notes on the phone app

Ian's app: <https://gogzee.github.io/pitch-marker/> (source: [Gogzee/pitch-marker](https://github.com/Gogzee/pitch-marker)). Read on 8 December 2026 to see what it would need to use the rover. These are notes for a conversation with Ian, not changes to his repo.

## What it does today

- One page (`index.html`, about 35 KB) plus a service worker, so it works offline once loaded. It keeps the screen awake while you work.
- Pitch types: rugby union, touch, football, kids' football by age group, cricket and American football. Sizes are editable and saved on the phone (`localStorage`).
- It walks you through marking by hand, one step at a time: place pegs at measured distances, then paint lines between them, with a pitch diagram showing where you are in the job.
- **It does not use position at all.** No Geolocation, no Bluetooth. Everything is tape and pegs.

The good news is that every step is already described in pitch coordinates, in metres: `x` across from the left touchline, `y` up from the first try line (or goal line). Lines have a `from` and `to` point, dashed lines have their dash ranges, pegs have named points. That is exactly what live guidance needs.

## What it would need to use the rover

1. **A "Connect rover" button.** Web Bluetooth, filtering on the service in [ble-protocol.md](ble-protocol.md). Only Android Chrome has it, so hide the button where `navigator.bluetooth` is missing (iPhone users could try the Bluefy browser).
2. **Read the position.** Join notification chunks, split on new lines, check checksums, read GGA. [`sim/web/index.html`](../sim/web/index.html) has a working example of all of this in about 60 lines.
3. **Only paint on an RTK fix.** Fix quality 4 means marking is allowed. Anything else shows "Wait for fix" and turns guidance grey.
4. **Tie the pitch to the ground.** Stand the rover on two known pegs, for example both ends of the first try line, and record them. Those two points fix where the pitch sits and which way it faces. Save them with the pitch so next week's lines land on this week's (the base station never moves, so this works). Check that the distance between them matches the width entered, and warn if it is more than a few cm out.
5. **Convert live position to pitch metres.** Latitude and longitude to local metres around the first peg, then rotate so the try line is the x axis. About 15 lines of maths.
6. **Guidance for each step type:**
   - line: distance off the line (steer left or right), distance along it, paint on between `from` and `to`, and for dashed lines on and off at each dash.
   - peg: distance and direction to the next peg ("1.2 m ahead, 30 cm left"). This could replace most of the tape work.
   - path (curves such as arcs): distance to the nearest point on the curve.
7. **Show a live dot on the pitch diagram.** The existing drawing code already maps pitch metres to the screen, so this is small.
8. **Steer the right way.** "Left" and "right" should be relative to the way the person is walking, not the pitch. The simulator test page does this.

It can stay offline-first: Bluetooth and the guidance work with no signal. Only the corrections need mobile data, and see [architecture.md](architecture.md) for why a web page cannot fetch those itself.

## How to try it without hardware

Run the simulator (see [`sim/README.md`](../sim/README.md)). Its WebSocket mode speaks the same protocol, so an app can be developed against it on a PC, or on any phone on the same Wi-Fi.
