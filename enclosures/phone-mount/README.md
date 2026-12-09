# Phone mount (sketch, rev 1)

Holds the phone in portrait on the line marker's handlebar, tilted back towards the person walking behind, so they can see the live pitch map while they mark.

![Assembly, seen from the person marking](images/assembly.png)

**Status: sketch, not yet printed.** The handlebar size, the phone size and the viewing angle are placeholders. Measure them (list below), update the values marked `MEASURE` in [phone_mount.scad](phone_mount.scad), then print. The file checks that everything fits and stops with a message if it does not.

## How it works

- **Clamp:** two halves bolt round the handlebar tube with 2x M5 bolts. A strip of bike inner tube inside stops it turning or slipping. The tube size is a setting (`bar_d`), 15 to 40 mm.
- **Tilt:** a hinge with 30 radial teeth on each side, locked with one M6 bolt and a printed knob. The teeth cannot slip over bumps the way a plain friction joint can. It sets the angle in 12 degree steps; turn the whole clamp on the bar for anything in between.
- **Phone grip:** the phone lies on a back plate between two jaws that hold its top and bottom ends.
  - Each jaw has a 45 degree wedge lip. As the jaws close, the wedges push the phone back onto the plate, so it cannot rattle and cannot tip forward out of the mount. Phones from 7 to 13 mm thick (with case) fit.
  - The top jaw slides in a slot and locks with an M5 bolt and knob, so phones from 140 to 180 mm long fit.
  - Small cheeks on the top jaw hold the phone's top corners, so it cannot slide out sideways. They are sized from the phone's width; reprint the top jaw (a small part) for a different phone, or turn them off (`side_cheeks = false`) for a mount that takes any width.
- **Screen, buttons and charging port stay clear.** The lips only cover the very ends of the screen. The plate is narrower than the phone, so the side buttons are free. The bottom jaw has a 30 mm gap for the charging cable.
- **No supports needed.** Every part is drawn in its print orientation.

| Side view | From the front of the machine |
|---|---|
| ![Side](images/assembly-side.png) | ![Back](images/assembly-back.png) |

| Clamp top half (print orientation) | Hinge block | Cradle | Top jaw (print orientation) |
|---|---|---|---|
| ![Clamp](images/clamp-base.png) | ![Hinge block](images/hinge-block.png) | ![Cradle](images/cradle.png) | ![Top jaw](images/top-jaw.png) |

## To measure before printing

1. **Handlebar**, where the mount will go:
   - outside diameter, with callipers. Measure twice at right angles to check it is round. Oval or square tube needs a different clamp.
   - which way the tube runs. The hinge tilts the phone about the tube's own line, so it suits a cross bar that runs side to side (see Known gaps).
   - a clear straight length of at least 30 mm for the clamp, with no bends, welds or grip foam.
   - free space above it, clear of your hands: the phone sits about 30 mm to one side of the clamp and stands up to about 190 mm above the tube.
2. **Phone, in the case it will be used in:**
   - length, width and thickness (`phone_h`, `phone_w`, `phone_t`)
   - distance from the top end to the nearest side button (`button_from_top`), so the cheeks miss it
   - that the charging port is in the middle of the bottom end, and that the cable plug is less than 30 mm wide
3. **Viewing angle:**
   - height of the mount above the ground
   - eye height of the person marking
   - how far in front of their eyes the mount is when they walk, measured flat along the ground

   Tilt back from upright = atan((eye height - mount height) / distance). For example eyes at 1.6 m, mount at 1.0 m, 0.7 m in front: atan(0.6 / 0.7) = about 40 degrees. Put that in `view_tilt` to see it in the assembly view, and set the hinge to it on the machine. Try it in sunshine too: a few degrees either way can cut glare.

## Make the STL files

Needs [OpenSCAD](https://openscad.org/) 2021.01 or later.

```
openscad -D 'part="clamp_base"'  -o clamp_base.stl  phone_mount.scad
openscad -D 'part="clamp_cap"'   -o clamp_cap.stl   phone_mount.scad
openscad -D 'part="hinge_block"' -o hinge_block.stl phone_mount.scad
openscad -D 'part="cradle"'      -o cradle.stl      phone_mount.scad
openscad -D 'part="top_jaw"'     -o top_jaw.stl     phone_mount.scad
openscad -D 'part="hinge_knob"'  -o hinge_knob.stl  phone_mount.scad
openscad -D 'part="jaw_knob"'    -o jaw_knob.stl    phone_mount.scad
```

`part="assembly"` shows everything together on a stand-in bar with a stand-in phone. It is for checking fit only.

## Printing

- **PETG or ASA** for every part. PLA softens in summer sun.
- No supports. Each part comes out of OpenSCAD already turned the right way up.
- The clamp halves and the hinge block carry the load: use at least 4 walls and 40% infill.
- The cradle plate is 213 mm long with the default phone range. That fits a 220 mm bed. For a smaller printer, lower `phone_h_max`.
- **Hinge teeth:** the flat faces round the teeth stand 0.5 mm back (`face_gap`), so only the teeth touch. If the teeth do not seat fully, sand the tips lightly rather than changing the file.
- **Nuts** press into hex pockets. If they are loose, lower `nut_fit`; if they will not go in, raise it, or pull them in with the bolt.

## Hardware (not yet priced)

- 2x M5 x 20 socket cap screws and 2x M5 nuts (clamp; the nuts slide into slots in the top half)
- 1x M6 x 40 hex head bolt, 1x M6 nut, 1x M6 washer (hinge)
- 1x M5 x 30 hex head bolt, 1x M5 nut, 1x M5 penny washer (top jaw)
- 4x M3 heat-set inserts (4.2 mm hole, 5 mm long) and 4x M3 x 10 countersunk screws (hinge block to cradle)
- A strip of bike inner tube, about 20 x 90 mm, to line the clamp

## Putting it together

1. Press the M6 nut into the hinge knob and the M5 nut into the jaw knob. Melt the 4 inserts into the hinge block.
2. Screw the hinge block to the back of the cradle with the countersunk screws from the front. The heads must sit flush, as the phone lies on them.
3. Drop the M5 x 30 bolt head into the top jaw's hex pocket, fit the jaw's key into the slot, then the penny washer and the jaw knob on the back.
4. Slide the two M5 nuts into the ends of the clamp's top half. Wrap the inner tube strip round the bar, fit both halves and tighten the two M5 x 20 bolts from below, a little at a time each side.
5. Put the M6 bolt through the clamp's hex pocket, the hinge teeth and the block, then the washer and the hinge knob. Set the tilt and tighten hard.
6. To fit the phone: loosen the jaw knob, slide the top jaw up, rest the phone in the bottom jaw, push the top jaw down firmly and tighten.

## Known gaps

- Not printed or tested yet. The tooth fit and the nut pockets may need a small change after a test print.
- The hinge turns about the line of the tube. That is right for a cross bar that runs side to side. On a tube that runs front to back it would tilt the phone sideways, and needs a different clamp (not drawn).
- The phone sits about 30 mm to one side of the clamp, because the hinge is on the clamp's side face.
- The wedge lips are drawn for the phone sitting on bare plastic. Do not add foam to the plate without measuring `phone_t` with it.
- No sun or rain cover. A phone in full sun can get hot enough to dim its screen.
