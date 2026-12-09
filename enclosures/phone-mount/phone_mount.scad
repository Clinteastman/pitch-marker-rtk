// Pitch Marker RTK - phone mount for the line marker (sketch, rev 1)
//
// Holds the phone in portrait on the line marker's handlebar, tilted back
// towards the person walking behind, so they can see the live pitch map.
//
// How it works:
//   - A two-part clamp bolts round the handlebar tube with 2x M5 bolts.
//     A strip of rubber (bike inner tube) inside stops it turning.
//   - A serrated hinge (radial teeth, like a bike brake lever clamp) sets
//     the tilt. One M6 bolt and a printed knob lock it: the teeth cannot
//     slip over bumps the way a plain friction joint can.
//   - The phone sits on a back plate between two jaws that grip its top
//     and bottom ends. Each jaw has a 45 degree wedge lip that pushes the
//     phone back onto the plate as it tightens, so thin and thick phones
//     both sit firm, and the phone cannot tip forward out of the mount.
//   - The top jaw slides in a slot and locks with an M5 bolt and knob, so
//     one mount fits a range of phone lengths. Optional cheeks on the top
//     jaw hold the phone's top corners so it cannot slide sideways.
//   - The bottom jaw has a gap in the middle for the charging cable.
//     Nothing covers the sides of the screen or the side buttons.
//
// Values marked MEASURE are placeholders until they are measured.
//
// Render a part:  openscad -D 'part="cradle"' -o cradle.stl phone_mount.scad
// Parts: "clamp_base", "clamp_cap", "cradle", "hinge_block", "top_jaw",
//        "hinge_knob", "jaw_knob", "assembly" (preview only)
//
// Print everything in PETG or ASA (PLA softens in the sun). Each part is
// already turned to its print orientation and needs no supports.

part = "assembly";

/* [Handlebar: MEASURE] */
bar_d    = 25;     // handlebar tube outside diameter where the mount goes. MEASURE
liner_t  = 1;      // rubber liner inside the clamp (strip of bike inner tube)

/* [Phone, with its case: MEASURE] */
phone_h  = 160;    // length, top to bottom. MEASURE
phone_w  = 78;     // width. MEASURE
phone_t  = 10;     // thickness. MEASURE
button_from_top = 25; // distance from the top end to the nearest side button. MEASURE

/* [Viewing angle: MEASURE] */
view_tilt = 40;    // screen tilt back from upright, degrees. Assembly view only:
                   // the hinge sets it on the machine. MEASURE (see README)

/* [Phone range the cradle takes] */
phone_h_min = 140; // shortest phone the top jaw can reach
phone_h_max = 180; // longest
phone_t_min = 7;   // thinnest: sits right against the jaw wall
phone_t_max = 13;  // thickest: sits on the outer end of the wedge

/* [Cradle] */
plate_w   = 64;    // back plate width (narrower than the phone, so the side buttons stay clear)
plate_t   = 5;
jaw_w     = 64;    // width of the jaw lips
lip_t     = 3;     // lip thickness above the wedge
shelf_t   = 5;     // bottom jaw wall thickness
port_gap  = 30;    // gap in the bottom jaw for the charging cable plug
jaw_body  = 14;    // top jaw length along the phone, carries the bolt
side_cheeks = true;// top jaw hugs the phone's top corners (set from phone_w)
cheek_t   = 3;
cheek_len = 14;    // how far the cheeks reach down the phone's sides
cheek_clear = 0.6; // per side, between the cheek and the phone
slot_w    = 8.4;   // slot in the plate for the top jaw's key
key_w     = 8;
key_d     = 3;     // key depth into the slot

/* [Hinge] */
hinge_y   = 60;    // hinge position up the plate, from the phone's bottom end
rosette_d = 32;    // toothed face diameter
teeth     = 30;    // 30 teeth = 12 degree steps
face_gap  = 0.5;   // flat faces stand back this far, so only the teeth touch
ear_t     = 9;     // hinge fin thickness on the cradle side
pad_w     = 40;    // hinge block footprint on the back of the plate
pad_h     = 44;
pad_t     = 7;

/* [Clamp] */
clamp_w     = 20;  // clamp width along the bar
clamp_wall  = 5;
clamp_gap   = 2;   // gap between the halves, closes up as the bolts tighten
flange_t    = 8;   // flange thickness under the bolt head / above the nut

/* [Hardware] */
m5_clear   = 5.5;
m5_head_d  = 9.5;  // M5 socket or hex head, with room for a socket
m5_nut_af  = 8.0;  // across flats
m5_nut_h   = 4.0;
m6_clear   = 6.5;
m6_head_af = 10.0; // M6 hex head across flats (held so it cannot turn)
m6_head_h  = 4.0;
m6_nut_af  = 10.0;
m6_nut_h   = 5.0;
m3_insert_d     = 4.2; // M3 heat-set insert
m3_insert_depth = 5;
m3_clear   = 3.4;
m3_csk_d   = 6.4;  // M3 countersunk head
clamp_bolt_len = 20;   // M5 x 20
hinge_bolt_len = 40;   // M6 x 40
jaw_bolt_len   = 30;   // M5 x 30
pad_screw_len  = 10;   // M3 x 10 countersunk
washer_t   = 1.2;  // under the knobs

/* [Knobs] */
hinge_knob_d = 32;
hinge_knob_t = 12;
jaw_knob_d   = 26;
jaw_knob_t   = 10;
nut_fit      = 0.3; // extra across flats so the nuts press in

$fn = 64;
eps = 0.01;

// ---- derived sizes ----
ri        = bar_d / 2 + liner_t;                 // clamp bore radius
ro        = ri + clamp_wall;
bolt_y    = ri + 1.5 + m5_clear / 2;             // clamp bolt centres
flange_y  = bolt_y + m5_head_d / 2 + 1;          // clamp half width
flange_h  = flange_t;
nut_z0    = clamp_gap / 2 + 2.5;                 // clamp nut slot, bottom
cap_bottom = -clamp_gap / 2 - flange_t;
// clamp bolt tip with the gap still open, and with it squeezed shut
bolt_tip_open   = cap_bottom + clamp_bolt_len;
bolt_tip_closed = bolt_tip_open + clamp_gap;
bolt_hole_top   = bolt_tip_closed + 1;
rosette_r = rosette_d / 2;
tooth_h   = PI * rosette_d / teeth / 2;          // peak to valley at the rim (90 deg teeth)
h_axis    = ro + rosette_r - 2;                  // hinge axis height above the bar centre
joint_x   = clamp_w + face_gap;                  // where the teeth meet, clamp coords
// hinge axis distance behind the plate: far enough that the knob clears the
// block and the plate clears the clamp when the phone stands upright
pitch     = 360 / teeth;
hinge_off = max(max(hinge_knob_d, rosette_d) / 2 + 2 + pad_t, flange_y + 3);
wedge     = phone_t_max - phone_t_min;           // wedge length along the phone
jaw_h     = phone_t_max + lip_t;                 // jaw height above the plate
// cradle coords: x across the phone (0 = plate centre), y up the phone
// (0 = inside face of the bottom jaw), z out of the screen (0 = plate back)
joint_xc  = -pad_w / 2 - face_gap;               // the teeth, cradle coords
jw_min    = phone_h_min;                         // top jaw wall, nearest
jw_max    = phone_h_max + 2 * wedge;             // and furthest
plate_top = jw_max + jaw_body + 2;
plate_len = plate_top + shelf_t;
// where this phone sits
phone_y0  = max(0, phone_t - phone_t_min);       // bottom end, off the jaw wall
jaw_y     = phone_h + 2 * max(0, phone_t - phone_t_min); // top jaw wall
cheek_x   = phone_w / 2 + cheek_clear;           // cheek inside face
top_jaw_half_w = side_cheeks ? max(jaw_w / 2, cheek_x + cheek_t) : jaw_w / 2;

// ---- helpers ----

// 2D (y, z) profile extruded along +x
module yz_extrude(h) {
    rotate([90, 0, 90]) linear_extrude(h) children();
}

module hex(af, h) {
    cylinder(d = af / cos(30), h = h, $fn = 6);
}

// Radial serrations on a disc, facing +z. The teeth meet the mating part at
// z = 0: peaks reach +h/2, valleys -h/2, all lines running through the
// centre, so two identical faces mesh along their whole flanks.
module serration(r, n, h, base) {
    m = 2 * n;
    top = [for (i = [0 : m - 1])
             [r * cos(i * 180 / n), r * sin(i * 180 / n),
              (i % 2 == 0 ? 1 : -1) * h / 2]];
    bot = [for (i = [0 : m - 1])
             [r * cos(i * 180 / n), r * sin(i * 180 / n), -h / 2 - base]];
    pts = concat([[0, 0, 0]], top, bot);
    faces = concat(
        [for (i = [0 : m - 1]) [0, 1 + (i + 1) % m, 1 + i]],
        [for (i = [0 : m - 1])
            [1 + i, 1 + (i + 1) % m, 1 + m + (i + 1) % m, 1 + m + i]],
        [[for (i = [0 : m - 1]) 1 + m + i]]);
    polyhedron(points = pts, faces = faces, convexity = 4);
}

// toothed hinge face on a part whose flat face is at z = -face_gap; the
// teeth meet the mating part at z = 0
module hinge_face() {
    difference() {
        children();
        translate([0, 0, -tooth_h / 2 - eps])
            cylinder(r = rosette_r + 0.5, h = 50);
    }
    serration(rosette_r, teeth, tooth_h, face_gap + 1);
}

// ---- clamp ----

// cross-section of the upper half (y, z), bar centre at the origin
module clamp_base_profile() {
    hull() {
        intersection() {
            circle(r = ro);
            translate([-ro, clamp_gap / 2]) square([2 * ro, ro]);
        }
        translate([-flange_y, clamp_gap / 2]) square([2 * flange_y, flange_h]);
        translate([0, h_axis]) circle(r = rosette_r);
    }
}

// at each clamp bolt, with +y pointing out to the flange end
module clamp_bolt_holes() {
    for (s = [-1, 1])
        mirror([0, s < 0 ? 1 : 0, 0]) translate([0, bolt_y, 0]) children();
}

// upper half with the hinge face on its +x side
module clamp_base() {
    // teeth face +x at joint_x
    difference() {
        union() {
            translate([joint_x, 0, h_axis]) rotate([0, 90, 0])
                hinge_face()
                    translate([0, 0, -face_gap - clamp_w])
                        rotate([0, -90, 0]) translate([0, 0, -h_axis])
                            yz_extrude(clamp_w) clamp_base_profile();
        }
        // bar bore
        translate([-eps, 0, 0]) rotate([0, 90, 0])
            cylinder(r = ri, h = clamp_w + 2 * eps);
        // clamp bolts: blind holes going up from below, nuts slide in
        // from the flange ends (a socket on top would cut into the hinge)
        translate([clamp_w / 2, 0, 0]) clamp_bolt_holes() {
            translate([0, 0, -eps])
                cylinder(d = m5_clear, h = bolt_hole_top + eps);
            translate([0, 0, nut_z0])
                hull()
                    for (dy = [0, flange_y])
                        translate([0, dy, 0]) rotate([0, 0, 30])
                            hex(m5_nut_af + nut_fit, m5_nut_h + 0.4);
        }
        // hinge bolt, head held in a hex pocket on the far side
        translate([-eps, 0, h_axis]) rotate([0, 90, 0]) {
            cylinder(d = m6_clear, h = 100);
            rotate([0, 0, 30]) hex(m6_head_af + nut_fit, m6_head_h + 0.5);
        }
    }
}

// lower half: the bolt heads go underneath
module clamp_cap() {
    difference() {
        yz_extrude(clamp_w)
            hull() {
                intersection() {
                    circle(r = ro);
                    translate([-ro, -ro]) square([2 * ro, ro - clamp_gap / 2]);
                }
                translate([-flange_y, -clamp_gap / 2 - flange_h])
                    square([2 * flange_y, flange_h]);
            }
        translate([-eps, 0, 0]) rotate([0, 90, 0])
            cylinder(r = ri, h = clamp_w + 2 * eps);
        translate([clamp_w / 2, 0, 0]) clamp_bolt_holes()
            cylinder(d = m5_clear, h = 100, center = true);
    }
}

// ---- cradle (back plate with the bottom jaw) ----

// wedge jaw profile (y, z) for a jaw whose wall faces +y at y = 0,
// sitting on the plate front at z = 0
module jaw_profile(depth) {
    polygon([[-depth, 0], [0, 0], [0, phone_t_min], [wedge, phone_t_max],
             [wedge, jaw_h], [-depth, jaw_h]]);
}

module pad_screws() {
    for (x = [-pad_w / 2 + 6, pad_w / 2 - 6], y = [-pad_h / 2 + 6, pad_h / 2 - 6])
        translate([x, hinge_y + y, 0]) children();
}

module cradle() {
    difference() {
        union() {
            translate([-plate_w / 2, -shelf_t, 0])
                cube([plate_w, plate_len, plate_t]);
            // bottom jaw
            translate([-jaw_w / 2, 0, plate_t - eps])
                yz_extrude(jaw_w) jaw_profile(shelf_t);
        }
        // gap for the charging cable
        translate([-port_gap / 2, -shelf_t - eps, plate_t])
            cube([port_gap, shelf_t + wedge + 2 * eps, jaw_h + eps]);
        // top jaw slot
        translate([-slot_w / 2, jw_min + 1 - 0.3, -eps])
            cube([slot_w, jw_max - jw_min + jaw_body - 2 + 0.6, plate_t + 2 * eps]);
        // countersunk screws into the hinge block
        pad_screws() {
            translate([0, 0, -eps]) cylinder(d = m3_clear, h = plate_t + 2 * eps);
            translate([0, 0, plate_t - m3_csk_d / 2 + eps])
                cylinder(d1 = 0, d2 = m3_csk_d + 2 * eps, h = m3_csk_d / 2);
        }
    }
}

// ---- hinge block (screws to the back of the plate) ----
// cradle coords; the plate back is z = 0, the block hangs below it

module hinge_block() {
    difference() {
        union() {
            // pad
            translate([joint_xc + face_gap, hinge_y - pad_h / 2, -pad_t])
                cube([pad_w, pad_h, pad_t]);
            // fin with the toothed face on its -x side
            translate([joint_xc, hinge_y, -hinge_off]) rotate([0, -90, 0])
                hinge_face()
                    translate([0, 0, -face_gap]) rotate([0, 90, 0])
                        translate([0, -hinge_y, hinge_off])
                            yz_extrude(ear_t)
                                hull() {
                                    translate([hinge_y, -hinge_off]) circle(r = rosette_r);
                                    translate([hinge_y - pad_h / 2, -pad_t])
                                        square([pad_h, pad_t]);
                                }
        }
        // hinge bolt
        translate([joint_xc - 5, hinge_y, -hinge_off]) rotate([0, 90, 0])
            cylinder(d = m6_clear, h = 100);
        // heat-set inserts, with room below for the screw tips
        pad_screws() {
            translate([0, 0, -m3_insert_depth]) cylinder(d = m3_insert_d, h = m3_insert_depth + eps);
            translate([0, 0, -(pad_screw_len - plate_t) - 1.5])
                cylinder(d = m3_clear - 0.6, h = pad_screw_len);
        }
    }
}

// ---- top jaw (slides in the slot) ----
// cradle coords with its wall at y = 0

module top_jaw() {
    difference() {
        union() {
            // wedge lip faces -y (down the phone); body runs up from y = 0
            translate([-jaw_w / 2, 0, plate_t])
                mirror([0, 1, 0]) yz_extrude(jaw_w) jaw_profile(1);
            translate([-top_jaw_half_w, 0, plate_t])
                cube([2 * top_jaw_half_w, jaw_body, jaw_h]);
            // key into the slot
            translate([-key_w / 2, 1, plate_t - key_d])
                cube([key_w, jaw_body - 2, key_d + eps]);
            if (side_cheeks)
                for (s = [-1, 1])
                    translate([s > 0 ? cheek_x : -cheek_x - cheek_t, -cheek_len, plate_t])
                        cube([cheek_t, cheek_len + eps, jaw_h]);
        }
        // bolt, head in a hex pocket on the front
        translate([0, jaw_body / 2, 0]) {
            cylinder(d = m5_clear, h = 100);
            translate([0, 0, plate_t + jaw_h - m5_nut_h])
                hex(m5_nut_af + nut_fit, 10); // M5 hex head is 8 mm across flats
        }
    }
}

// ---- knobs (nut pressed into a hex pocket on the outer face) ----

module knob(d, t, af, nut_h, bolt_d) {
    difference() {
        cylinder(d = d, h = t);
        for (i = [0 : 7])
            rotate([0, 0, i * 45]) translate([d / 2 + 1.5, 0, -eps])
                cylinder(d = 7, h = t + 2 * eps);
        translate([0, 0, -eps]) cylinder(d = bolt_d, h = t + 2 * eps);
        translate([0, 0, t - nut_h - 0.5]) hex(af + nut_fit, nut_h + 0.5 + eps);
        // chamfer the outer edge
        translate([0, 0, t - 1])
            difference() {
                cylinder(d = d + 2, h = 1 + eps);
                cylinder(d1 = d, d2 = d - 2, h = 1 + eps);
            }
    }
}

// ---- assembly ----

module bolt_ghost(d, len) {
    color("silver") cylinder(d = d, h = len);
}

module cradle_assembly() {
    color("orange") cradle();
    color("darkorange") hinge_block();
    color("darkorange") translate([0, jaw_y, 0]) top_jaw();
    color("dimgray", 0.9)
        translate([-phone_w / 2, phone_y0, plate_t])
            cube([phone_w, phone_h, phone_t]);
    color("black", 0.9)
        translate([-phone_w / 2 + 3, phone_y0 + 8, plate_t + phone_t])
            cube([phone_w - 6, phone_h - 16, 0.2]);
    color("gray") translate([0, jaw_y + jaw_body / 2, -washer_t]) mirror([0, 0, 1])
        knob(jaw_knob_d, jaw_knob_t, m5_nut_af, m5_nut_h, m5_clear);
    color("gray")
        translate([joint_xc + face_gap + ear_t + washer_t, hinge_y, -hinge_off])
            rotate([0, 90, 0])
                knob(hinge_knob_d, hinge_knob_t, m6_nut_af, m6_nut_h, m6_clear);
}

// the hinge only locks where the teeth mesh, every `pitch` degrees
tilt_base  = 270 - pitch / 2;
tilt_shown = tilt_base + round((view_tilt - tilt_base) / pitch) * pitch;

module assembly() {
    color("lightgray") translate([-60, 0, 0]) rotate([0, 90, 0])
        cylinder(d = bar_d, h = 160);
    color("orange") clamp_base();
    color("darkorange") clamp_cap();
    translate([joint_x, 0, h_axis]) rotate([90 - tilt_shown, 0, 0])
        translate([-joint_xc, -hinge_y, hinge_off]) cradle_assembly();
}

// ---- checks ----
hinge_reach = clamp_w - (m6_head_h + 0.5) + 2 * face_gap + ear_t + washer_t
              + hinge_knob_t - 0.5;   // from under the bolt head to the far side of the nut
jaw_reach   = jaw_h - m5_nut_h + plate_t + washer_t + jaw_knob_t - 0.5;
assert(bar_d >= 15 && bar_d <= 40, "Bar size outside what this clamp is drawn for (15 to 40 mm)");
assert(clamp_w >= m5_nut_af + 6, "Clamp too narrow for the nut slots");
assert(bolt_tip_open >= nut_z0 + m5_nut_h, "Clamp bolts too short to go through the nuts");
assert(bolt_hole_top < h_axis - rosette_r - 1, "Clamp bolt holes run into the hinge");
assert(nut_z0 + m5_nut_h + 0.4 < clamp_gap / 2 + flange_t, "Clamp nut slot breaks out of the flange");
assert(hinge_bolt_len >= hinge_reach && hinge_bolt_len <= hinge_reach + 8,
       "Hinge bolt too short to go through the knob nut, or far too long");
assert(jaw_bolt_len >= jaw_reach && jaw_bolt_len <= jaw_reach + 8,
       "Top jaw bolt too short to go through the knob nut, or far too long");
assert(pad_screw_len - plate_t >= m3_insert_depth - 1, "Hinge block screws too short for the inserts");
assert(pad_screw_len - plate_t + 1.5 < pad_t, "Hinge block screws poke out of the block");
assert(phone_h >= phone_h_min && phone_h <= phone_h_max,
       "Phone length outside the top jaw's range: change phone_h_min / phone_h_max");
assert(phone_t >= phone_t_min && phone_t <= phone_t_max,
       "Phone thickness outside the wedge range: change phone_t_min / phone_t_max");
assert(port_gap <= jaw_w - 2 * 10, "Charging gap leaves less than 10 mm of bottom jaw each side");
assert(jaw_w <= phone_w, "Jaw lips wider than the phone");
assert(!side_cheeks || cheek_len - (phone_t - phone_t_min) >= 6,
       "Top jaw cheeks too short to hold the phone's corners");
assert(!side_cheeks || cheek_len - (phone_t - phone_t_min) < button_from_top - 2,
       "Top jaw cheeks reach the phone's side buttons: shorten cheek_len or turn side_cheeks off");
assert(jw_min + jaw_body / 2 - jaw_knob_d / 2 > hinge_y + pad_h / 2 + 2,
       "Top jaw knob would hit the hinge block at its lowest position");
assert(hinge_y - pad_h / 2 >= 0, "Hinge block hangs below the plate");
assert(hinge_off - pad_t >= hinge_knob_d / 2 + 1, "Hinge knob hits the hinge block");
assert(hinge_off - pad_t >= rosette_r + 1, "Clamp hinge face hits the hinge block");
assert(hinge_off >= flange_y + 2, "Plate hits the clamp when the phone stands upright");
assert(ear_t + washer_t + hinge_knob_t <= pad_w, "Hinge knob sticks out past the hinge block");
assert(h_axis - rosette_r > ri, "Hinge face overlaps the bar");
assert(teeth >= 12 && tooth_h >= 1, "Hinge teeth too fine to print");

// ---- output, each part turned to its print orientation ----
if (part == "clamp_base") {
    rotate([0, -90, 0]) clamp_base();       // far face down, teeth up
} else if (part == "clamp_cap") {
    rotate([0, -90, 0]) clamp_cap();
} else if (part == "cradle") {
    cradle();                               // back down
} else if (part == "hinge_block") {
    rotate([180, 0, 0]) hinge_block();      // plate face down, fin up
} else if (part == "top_jaw") {
    translate([0, 0, plate_t + jaw_h]) rotate([0, 180, 0]) top_jaw(); // front face down
} else if (part == "hinge_knob") {
    knob(hinge_knob_d, hinge_knob_t, m6_nut_af, m6_nut_h, m6_clear);
} else if (part == "jaw_knob") {
    knob(jaw_knob_d, jaw_knob_t, m5_nut_af, m5_nut_h, m5_clear);
} else {
    assembly();
}

echo(str("Cradle plate: ", plate_w, " x ", plate_len, " mm"));
echo(str("Hinge axis ", h_axis, " mm above the bar centre, ", hinge_off,
         " mm behind the plate"));
echo(str("Hinge teeth: ", teeth, " (", 360 / teeth, " degree steps), ",
         tooth_h, " mm tall at the rim"));
