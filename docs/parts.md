# Parts list

Prices checked 8 December 2026, in GBP including VAT unless noted. Prices move, so check before ordering. AliExpress prices are the default option on each listing: make sure the option you pick includes what you need (antenna, cable). Enclosures, brackets and the phone holder are 3D printed (see `enclosures/`), so they are not listed here.

## Which receiver chip?

The rover must give an RTK position at least 10 times a second, or steering lags at walking pace.

| Chip | RTK rate | Bands | Verdict |
|------|----------|-------|---------|
| Quectel **LG290P** | 10 Hz default, up to 20 Hz | L1/L2/L5/E6 | **Recommended.** Works as base or rover. Cheap. |
| Quectel LC29H(EA) | 10 Hz (5 Hz more stable in practice) | L1/L5 | Cheapest, but some sellers ship the 1 Hz DA version mislabelled as EA. |
| Quectel LC29H(DA) | **1 Hz only** | L1/L5 | Too slow for a rover. |
| Quectel LC29H(BS) | Base only | L1/L5 | Base only, no rover mode. |
| Unicore UM980 | up to 50 Hz | L1/L2/L5 | Excellent, about 2x the price of LG290P. |
| u-blox ZED-F9P | about 7-10 Hz | L1/L2 | The old reference. Dearer and slower than the above. |

Using the **same chip at both ends** (LG290P) keeps it simple: one chip to learn, full multi-band corrections.

## Stage 1: test kit (prove it works)

Two receivers and two Bluetooth bridges. The base sits on a tripod or post and pushes corrections to RTK2go over a phone hotspot. The rover gets them through the phone. This tests the real setup without any roof install.

| Item | Qty | Product | Price each | Total |
|------|-----|---------|-----------:|------:|
| LG290P receiver with antenna | 2 | [EM-290PD1 + antenna, AliExpress](https://www.aliexpress.com/item/1005008477446128.html) | £77.59 | £155.18 |
| ESP32-S3 (Bluetooth LE + WiFi) | 2 | [Baguette S3, The Pi Hut](https://thepihut.com/products/baguette-s3-esp32-s3-prototyping-board) | £9.90 | £19.80 |
| Delivery (Pi Hut) | 1 | | £3.99 | £3.99 |
| | | | **Total** | **about £179** |

Branded alternative for the receiver: [Waveshare LG290P, AliExpress](https://www.aliexpress.com/item/1005010589099378.html) at £109.19 each, which brings stage 1 to about £238. Also sold in the UK as the [SparkFun LG290P breakout, The Pi Hut](https://thepihut.com/products/sparkfun-quadband-gnss-rtk-breakout-lg290p-qwiic) at £173.70.

Assumed already owned: USB power banks (for the base on the test bench), USB cables, a phone.

The rover runs on its own 18650 battery inside a splash-proof printed box. The battery, charge board, switch, SMA bulkhead and seals add a few pounds each and are not priced yet. See [enclosures/rover](../enclosures/rover/README.md) for the list.

## Stage 4: permanent base (club funded, only after stages 1-3 pass)

Move one test receiver to the clubhouse roof and upgrade its antenna. The Pi lives indoors and only the antenna cable goes to the roof.

| Item | Product | Price |
|------|---------|------:|
| Survey-grade antenna with 10 m cable | [AK700 L1/L2/L5, AliExpress](https://www.aliexpress.com/item/1005010685927556.html) | £48.29 |
| Raspberry Pi Zero 2 W | [The Pi Hut](https://thepihut.com/products/raspberry-pi-zero-2) | £17.30 |
| Pi power supply | [The Pi Hut](https://thepihut.com/products/raspberry-pi-zero-uk-power-supply) | £7.70 |
| microSD card | any 16 GB+ | about £6 |
| Roof bracket with 5/8" stud | not yet priced | - |
| | **Total** | **about £80** |

The Pi runs `str2str` (RTKLIB) to stream the base's corrections to RTK2go. The test-kit ESP32 then moves to a spare rover or is kept as a backup.

## Whole kit

| | Cost |
|---|---:|
| Stage 1 test kit | about £179 |
| Stage 4 permanent base | about £80 |
| **Total** | **about £260** |

Compare: a robot marking service at about £200 a visit, or a commercial RTK kit at £500+.

## Reliable build (if the budget one disappoints)

ArduSimple simpleRTK3B Budget (UM980) at both ends with their survey antennas: about **£770** landed. Sold in euros from Spain, so add 20% UK import VAT and a DHL handling fee. [simpleRTK3B Budget](https://www.ardusimple.com/product/simplertk3b-budget/), [survey antenna](https://www.ardusimple.com/product/budget-survey-tripleband-gnss-antenna-ip66/). UM980 boards are also on AliExpress at about [£112 with antenna](https://www.aliexpress.com/item/1005009438235021.html).

## Things to know

- **Phone:** Web Bluetooth only works in Chrome on Android. iPhone Safari does not support it; an iPhone would need a browser such as Bluefy or a small native app.
- **Fix the base position once.** A quick survey-in can be off by a metre each time. Average it once, save the coordinates, then pitch layouts line up week to week.
- **The antenna matters more than the chip.** Mount the base antenna clear of roof edges, flues and metal. Keep cables short.
- **Power banks** can switch off when the load is small. Pick one with an always-on mode, or test it.
- **AliExpress:** for orders of £135 or less, VAT is collected at checkout, so the listed price should be final. Delivery is typically 1-2 weeks.

## Sources

- [Quectel LG290P](https://www.quectel.com/product/gnss-lg290p/)
- [Quectel LC29H](https://www.quectel.com/product/gnss-lc29h)
- [Quectel forum: LC29H(DA) is 1 Hz RTK](https://forums.quectel.com/t/lc29h-da-position-update-rate-configuration-1-hz-limit-pair050-pqtmcfgfixrate/59533)
- [ArduPilot forum: LC29H(EA) in practice](https://discuss.ardupilot.org/t/rtk-gps-on-a-budget-quectel-lc29hea/117606?page=7)
- [ArduSimple FAQ (VAT)](https://www.ardusimple.com/faq/)
