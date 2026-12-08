# Rover enclosure (first sketch)

A box for the line marker that holds the GNSS receiver and the ESP32-S3, with the antenna sitting on the lid.

![Assembly](images/assembly.png)

**Status: sketch.** The board and antenna sizes are placeholders. Measure the real parts when they arrive, update the values marked `MEASURE` in [rover_enclosure.scad](rover_enclosure.scad), then print.

## Features

- **Antenna on top, centred.** A shallow recess locates the antenna puck. Mount the box so the antenna sits directly above the paint nozzle.
- **Fits any line marker.** Two hose clip (jubilee clip) channels run through the base, and a V-groove underneath centres the box on a round tube. Works on tubes from about 20 to 50 mm.
- **Rain lip** on the lid drops inside the walls. A drain hole in one corner lets out any water that gets in.
- **M3 screws into heat-set inserts** at the four corners.
- **USB-C opening** in the end wall for the power bank cable.
- Current size: about 71 x 82 x 44 mm, plus the antenna.

| Inside | Underside | Lid (print orientation) |
|---|---|---|
| ![Inside](images/body-inside.png) | ![Underside](images/body-underside.png) | ![Lid](images/lid-underside.png) |

## Make the STL files

Needs [OpenSCAD](https://openscad.org/) 2021.01 or later.

```
openscad -D 'part="body"' -o rover_body.stl rover_enclosure.scad
openscad -D 'part="lid"'  -o rover_lid.stl  rover_enclosure.scad
```

`part="assembly"` shows everything together with rough stand-ins for the boards and antenna. It is for checking fit only, not for printing.

## Printing

- **PETG or ASA.** PLA softens in summer sun.
- Body: open side up. Lid: already flipped top side down in the `lid` part.
- 3 walls, 20-25% infill is plenty.
- No supports needed except possibly the USB opening and clip channels (short bridges).

## Hardware

- 4x M3 heat-set inserts (4.2 mm hole, 6 mm deep)
- 4x M3 x 10 mm screws (cap or button head)
- 8x M2.5 self-tapping screws for the board standoffs
- 2x hose clips sized for the line marker tube
- Optional: a cable gland or a blob of sealant where the antenna cable goes through the lid

## To measure before printing

1. GNSS board: length, width, tallest component, and mounting hole positions.
2. ESP32-S3 board: the same, plus where its USB-C port is.
3. Antenna: base diameter, and the size of the plug on its cable (the cable hole must pass it).
4. Line marker: tube diameter where the box will sit, and the distance from there to the paint nozzle.

## Known gaps

- Board hole positions are guessed at 3.5 mm in from each corner.
- No phone holder yet (separate part).
- Patch antennas work better with a metal ground plate under them. If the antenna used needs one, the lid recess can be enlarged to take a thin steel or aluminium disc.
