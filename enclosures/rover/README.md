# Rover enclosure (sketch, rev 2)

A splash-proof, battery-powered box for the line marker. It holds the GNSS receiver, the ESP32-S3 Bluetooth bridge, an 18650 battery and a USB-C charge board. The antenna sits on the lid.

![Assembly](images/assembly.png)

**Status: sketch.** Part sizes are placeholders. Measure the real parts when they arrive, update the values marked `MEASURE` in [rover_enclosure.scad](rover_enclosure.scad), then print. The file checks that everything fits and stops with a message if it does not.

## Features

- **Splash-proof** (rain, wet grass, hose spray; not for dunking):
  - lid seals on a 2 mm silicone cord, or a printed TPU gasket, in a groove round the rim
  - rain lip on the lid drops inside the walls
  - sealing washers under the lid screws
  - USB-C charge port closed with a printed TPU plug
  - waterproof push switch for on / off
  - antenna connects through an SMA bulkhead, so there is no open cable hole
- **Battery powered:** one 18650 cell. The receiver and ESP32 together draw roughly 1 W, so a 3000 mAh cell should run about 10 hours (estimate, to be measured). Charge with any USB-C phone charger.
- **Antenna on top, centred.** A shallow groove on the lid marks where it goes; stick it down with an outdoor double-sided pad (such as 3M VHB). The top is flat so the lid prints face down without supports. Mount the box so the antenna sits directly above the paint nozzle.
- **Fits any line marker.** Two hose clip (jubilee clip) channels run through the base, and a V-groove underneath centres it on a round tube (about 20 to 50 mm).
- Size: about 116 x 108 x 44 mm, plus the antenna.

| Inside | Charge port and switch end | Underside | Lid (print orientation) |
|---|---|---|---|
| ![Inside](images/body-inside.png) | ![End](images/body-end.png) | ![Underside](images/body-underside.png) | ![Lid](images/lid-underside.png) |

## Make the STL files

Needs [OpenSCAD](https://openscad.org/) 2021.01 or later.

```
openscad -D 'part="body"'      -o rover_body.stl      rover_enclosure.scad
openscad -D 'part="lid"'       -o rover_lid.stl       rover_enclosure.scad
openscad -D 'part="gasket"'    -o rover_gasket.stl    rover_enclosure.scad
openscad -D 'part="port_plug"' -o rover_port_plug.stl rover_enclosure.scad
```

`part="assembly"` shows everything together with stand-ins for the parts inside. It is for checking fit only.

## Printing

- **Body and lid: PETG or ASA.** PLA softens in summer sun.
- **Gasket and port plug: TPU.**
- Body open side up. The lid part is already flipped top side down.
- For a watertight print use at least 4 walls (perimeters) and 4 top and bottom layers. PETG bonds its layers better than most.
- No supports needed, apart from possibly the short bridges over the ports and clip channels.
- **Port plug fit:** the plug is 0.3 mm bigger than the slot so the TPU squeezes in, grips and seals. Push it in and check it stays put. If it is too tight or too loose, change `plug_squeeze` and reprint the plug only.

## Hardware (not yet priced)

- 1x 18650 cell (a protected cell with a known brand)
- 1x single 18650 holder
- 1x USB-C 18650 charge and 5 V boost board
- 1x 12 mm waterproof latching push switch
- 1x SMA female bulkhead with O-ring, plus a short pigtail to suit the GNSS board's antenna connector
- About 40 cm of 2 mm silicone cord (or print the TPU gasket)
- 4x M3 heat-set inserts (4.2 mm hole, 6 mm deep, with a deeper 3.4 mm hole below for the screw tip)
- 4x M3 x 10 mm screws and 4x M3 bonded sealing washers
- M2.5 self-tapping screws for the board standoffs
- 2x hose clips sized for the line marker tube
- 1x outdoor double-sided pad (such as 3M VHB) for the antenna
- Optional: a small silica gel sachet inside to soak up condensation

## To measure before printing

1. GNSS board: length, width, tallest part, mounting hole positions, antenna connector type.
2. ESP32-S3 board: the same.
3. Charge board: size, mounting holes, and height of the USB-C port above the board.
4. Battery holder: length, width, height.
5. Antenna: base diameter, and its connector.
6. Line marker: tube diameter where the box will sit, and the distance from there to the paint nozzle.

## Known gaps

- Board mounting holes are guessed at 3.5 mm in from each corner.
- The phone holder is a separate part: see [../phone-mount/](../phone-mount/).
- No breather vent. If condensation turns out to be a problem, add a small vent plug.
- Patch antennas work better with a metal ground plate underneath. If the antenna used needs one, stick a thin steel or aluminium disc inside the groove and the antenna on top of it.
