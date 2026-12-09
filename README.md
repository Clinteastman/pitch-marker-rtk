# Pitch Marker RTK

Open-source, low-cost RTK GPS guidance for marking out sports pitches.

Mount a small receiver on a push-along line marker, open the app on your phone, and it tells you which way to steer and where each line starts and stops. Accuracy is 1-2 cm, so you can mark a pitch without string lines and tape measures.

Commercial line-marking robots and survey kits cost thousands, or around £200 a visit to hire. The goal here is a kit a volunteer groundsman can build for a few hundred pounds and that anyone at the club can use.

## How it works

```
  [Base station on clubhouse roof]            [Line marker]
   GNSS receiver + antenna                     GNSS receiver + antenna
   pushes corrections over club internet       10 Hz RTK position
            |                                        ^
            v                                        | Bluetooth
   [NTRIP caster, e.g. RTK2go]  ---- phone data ---> [Phone running the app]
                                                     shows steer left / right,
                                                     paint on / paint off
```

1. A **base station** sits still on a roof near the pitches and sends GNSS corrections to the internet.
2. The **rover** on the line marker gets those corrections through the phone and works out its position to within a couple of centimetres, ten times a second.
3. The **app** knows the pitch layout (rugby, football, cricket and so on) and guides you along each line.

See [docs/architecture.md](docs/architecture.md) for the detail and [docs/parts.md](docs/parts.md) for the priced parts list.

## Status

Early planning. No hardware is built yet. A software simulator of the rover is in [sim/](sim/), so the phone side can be tested first; the Bluetooth contract it follows is in [docs/ble-protocol.md](docs/ble-protocol.md). The rover firmware for the ESP32-S3 is in [firmware/](firmware/); so far it is tested on a PC only.

The plan is to prove it works in small, cheap stages before asking a club to fund anything. See [docs/test-plan.md](docs/test-plan.md) for the pass / fail checks at each stage.

- [x] Pick the approach (own base station plus network RTK)
- [ ] Price parts
- [ ] Stage 1: bench test, rover gets a stable 2 cm fix
- [ ] Stage 2: phone guidance, mark a test rectangle
- [ ] Stage 3: mark a full pitch
- [ ] Stage 4: permanent base on the clubhouse roof

## Why a local base station?

RTK needs a base station within about 10-20 km. Free community bases (RTK2go) are patchy in the UK, so a base on your own clubhouse roof gives the best accuracy and costs about the same as one receiver. If you are close to a good free base, you can skip it and use that instead.

## Contributing

Ideas, parts suggestions and pull requests are welcome. If you build one, please share what worked and what it cost.

## Licence

MIT. See [LICENSE](LICENSE).
