// Pitch Marker RTK - rover enclosure (sketch, rev 2)
//
// Splash-proof, battery-powered box for the line marker. Holds the GNSS
// receiver, the ESP32-S3 Bluetooth bridge, one 18650 cell and a USB-C
// charge/boost board. The GNSS antenna sits on the lid and plugs into an
// SMA bulkhead connector, so nothing is left open.
//
// Sealing:
//   - lid seals on a 2 mm silicone cord (or the printed TPU "gasket" part)
//     in a groove on the body rim, plus a rain lip inside the walls
//   - M3 screws need sealing washers under the heads
//   - USB-C charge port closed with the printed TPU "port_plug"
//   - power switch is a 12 mm waterproof latching push button
//   - antenna through an SMA bulkhead with its O-ring
// Aim is splash-proof (rain, wet grass, hose spray), not submersion.
//
// The box straps to the line marker with two hose clips through channels
// in the base; a V-groove centres it on a round tube (about 20-50 mm).
//
// All part sizes marked MEASURE are PLACEHOLDERS until the parts arrive.
//
// Render a part:  openscad -D 'part="body"' -o rover_body.stl rover_enclosure.scad
// Parts: "body", "lid", "gasket", "port_plug", "assembly" (preview only)
//
// Print body and lid in PETG or ASA (PLA softens in the sun), gasket and
// port plug in TPU. Body open side up; lid is already flipped top down.

part = "assembly";

/* [Parts inside: MEASURE] */
gnss_board   = [60, 50];   // GNSS receiver PCB (x, y). MEASURE
gnss_height  = 14;         // tallest part on the GNSS board. MEASURE
esp_board    = [52, 18];   // ESP32-S3 board. MEASURE
esp_height   = 10;         // MEASURE
battery      = [77, 21, 21]; // 1x 18650 holder (x, y, z). MEASURE
charger      = [20, 25];   // USB-C charge/boost board, port on its x=0 edge. MEASURE
charger_port_z = 4;        // USB-C port centre above the charger PCB. MEASURE
pcb_standoff = 4;          // board standoff height above the floor

/* [Antenna: MEASURE] */
antenna_dia    = 62;       // base diameter of the antenna puck. MEASURE
guide_w        = 1;        // antenna outline groove on the lid top: narrow,
guide_d        = 0.6;      // so it prints face down without a wide bridge
sma_hole_d     = 6.6;      // SMA bulkhead (1/4"-36 thread)

/* [Box] */
wall     = 3.6;            // thick enough for the gasket groove
floor_t  = 2.4;
lid_t    = 4;
corner_r = 6;
gap      = 3;              // clearance around parts
end_zone = 24;             // space at the x=0 end for charger and switch
far_clear = 8;             // space at the far end, clear of the corner bosses
inner_h  = 30;

/* [Seal] */
groove_w = 2.2;            // for 2 mm silicone cord
groove_d = 1.5;            // cord stands 0.5 mm proud = 25% squeeze
lip_t    = 1.6;            // rain lip on the lid
lip_h    = 3;

/* [Fixings] */
screw_boss_d  = 8;
insert_hole_d = 4.2;       // M3 heat-set insert
insert_depth  = 6;         // insert pocket; the narrower screw hole below stops the insert
screw_len     = 10;        // M3 x 10 lid screws
screw_clear_d = 3.4;
screw_head_d  = 7.5;       // room for a sealing washer under the head
screw_head_h  = 3;

/* [Mounting] */
clip_w     = 14;           // hose clip band width + clearance
clip_h     = 3;
clip_pitch = 60;
vgroove_w  = 24;
base_pad_h = 8;

/* [Ports] */
usb_slot   = [12, 7];      // USB-C plug opening (w, h)
switch_d   = 12.2;         // 12 mm waterproof push switch
switch_nut = 17;           // clearance for its nut inside
plug_squeeze = 0.3;        // TPU port plug is this much bigger than the slot, so it grips and seals

$fn = 64;
eps = 0.01;

// ---- layout ----
main_w  = max(gnss_board[0], esp_board[0], battery[0]);
inner_x = end_zone + main_w + far_clear;
inner_y = gnss_board[1] + esp_board[1] + battery[1] + 4 * gap;
outer_x = inner_x + 2 * wall;
outer_y = inner_y + 2 * wall;
body_h  = base_pad_h + floor_t + inner_h;
floor_z = base_pad_h + floor_t;            // top of the inside floor
boss_inset = wall + screw_boss_d / 2 - 0.4;
// how far a lid screw reaches below the rim: head bottomed in the counterbore,
// no washer (the worst case). The screw hole runs 1 mm deeper than this.
screw_depth = screw_len - (lid_t - screw_head_h);

main_x0  = wall + end_zone;
gnss_at  = [main_x0, wall + gap];
esp_at   = [main_x0, gnss_at[1] + gnss_board[1] + gap];
batt_at  = [main_x0, esp_at[1] + esp_board[1] + gap];
// charger in the end zone, port against the x=0 wall, clear of the boss
charger_at = [wall + 0.5, boss_inset + screw_boss_d / 2 + 1];
port_y = charger_at[1] + charger[1] / 2;
port_z = floor_z + pcb_standoff + 1.6 + charger_port_z;
switch_y = charger_at[1] + charger[1] + gap + switch_nut / 2;
switch_z = floor_z + inner_h / 2;

// SMA bulkhead: halfway between the antenna outline and the corner screw
// at (outer_x, 0), over the far end of the GNSS board
ant_c   = [outer_x / 2, outer_y / 2];
corner_screw = [outer_x - boss_inset, boss_inset];
to_screw = corner_screw - ant_c;
d_screw  = norm(to_screw);
sma_r    = (antenna_dia / 2 + d_screw - screw_head_d / 2) / 2;
sma_at   = ant_c + to_screw / d_screw * sma_r;

module rounded_box(size, r) {
    hull()
        for (x = [r, size[0] - r], y = [r, size[1] - r])
            translate([x, y, 0]) cylinder(r = r, h = size[2]);
}

// rounded box shrunk evenly by `inset` on every side
module inset_box(inset, h) {
    translate([inset, inset, 0])
        rounded_box([outer_x - 2 * inset, outer_y - 2 * inset, h],
                    max(corner_r - inset, 0.5));
}

module boss_positions() {
    for (x = [boss_inset, outer_x - boss_inset],
         y = [boss_inset, outer_y - boss_inset])
        translate([x, y, 0]) children();
}

// gasket path: a ring centred on the wall
module seal_ring(width, h) {
    difference() {
        inset_box((wall - width) / 2, h);
        translate([0, 0, -eps]) inset_box((wall + width) / 2, h + 2 * eps);
    }
}

// standoffs for a board with corner holes 3.5 mm in. MEASURE hole positions.
module standoffs(board, at) {
    for (x = [3.5, board[0] - 3.5], y = [3.5, board[1] - 3.5])
        translate([at[0] + x, at[1] + y, -0.5])
            difference() {
                cylinder(d = 6, h = pcb_standoff + 0.5);
                translate([0, 0, 0.5])
                    cylinder(d = 2.5, h = pcb_standoff + eps); // M2.5 self-tap
            }
}

module usb_slot_shape(size, h) {
    hull()
        for (s = [-1, 1])
            translate([0, s * (size[0] - size[1]) / 2, 0])
                cylinder(d = size[1], h = h);
}

module body() {
    difference() {
        union() {
            difference() {
                rounded_box([outer_x, outer_y, body_h], corner_r);
                translate([wall, wall, floor_z])
                    rounded_box([inner_x, inner_y, inner_h + eps],
                                max(corner_r - wall, 1));
            }
            // screw bosses (sunk 0.5 mm into the floor so they fuse)
            translate([0, 0, floor_z - 0.5])
                boss_positions()
                    cylinder(d = screw_boss_d, h = inner_h + 0.5);
            // board standoffs
            translate([0, 0, floor_z]) {
                standoffs(gnss_board, gnss_at);
                standoffs(esp_board, esp_at);
                standoffs(charger, charger_at);
            }
            // battery holder rails (holder sits between them)
            translate([0, 0, floor_z - 0.5])
                for (dy = [-2, battery[1]])
                    translate([batt_at[0], batt_at[1] + dy, 0])
                        cube([battery[0], 2, 4.5]);
        }

        // heat-set insert holes
        boss_positions()
            translate([0, 0, body_h - insert_depth])
                cylinder(d = insert_hole_d, h = insert_depth + eps);
        // run-out for the screw tip below the insert
        boss_positions()
            translate([0, 0, body_h - screw_depth - 1])
                cylinder(d = screw_clear_d, h = screw_depth + 1 + eps);

        // gasket groove in the top rim
        translate([0, 0, body_h - groove_d])
            seal_ring(groove_w, groove_d + eps);

        // hose clip channels, across the box (along y)
        for (s = [-1, 1])
            translate([outer_x / 2 + s * clip_pitch / 2 - clip_w / 2, -eps,
                       (base_pad_h - clip_h) / 2])
                cube([clip_w, outer_y + 2 * eps, clip_h]);

        // V-groove underneath, along x
        translate([-eps, outer_y / 2, 0])
            rotate([0, 90, 0])
                linear_extrude(outer_x + 2 * eps)
                    polygon([[0, -vgroove_w / 2], [0, vgroove_w / 2],
                             [-vgroove_w / 4, 0]]);

        // USB-C charge port in the x=0 wall
        translate([-eps, port_y, port_z])
            rotate([0, 90, 0])
                usb_slot_shape([usb_slot[0], usb_slot[1]], wall + 2 * eps);

        // power switch in the x=0 wall
        translate([-eps, switch_y, switch_z])
            rotate([0, 90, 0])
                cylinder(d = switch_d, h = wall + 2 * eps);
    }
}

module lid() {
    difference() {
        union() {
            rounded_box([outer_x, outer_y, lid_t], corner_r);
            // rain lip, just inside the walls
            translate([0, 0, -lip_h])
                difference() {
                    inset_box(wall + 0.3, lip_h + eps);
                    translate([0, 0, -eps])
                        inset_box(wall + 0.3 + lip_t, lip_h + 3 * eps);
                }
        }
        // antenna outline: a shallow narrow groove, so the top stays flat on
        // the print bed (a full-width recess would need a 62 mm bridge)
        translate([ant_c[0], ant_c[1], lid_t - guide_d])
            difference() {
                cylinder(d = antenna_dia + 0.6 + 2 * guide_w, h = guide_d + eps);
                translate([0, 0, -eps])
                    cylinder(d = antenna_dia + 0.6, h = guide_d + 3 * eps);
            }
        // SMA bulkhead hole
        translate([sma_at[0], sma_at[1], -lip_h - eps])
            cylinder(d = sma_hole_d, h = lid_t + lip_h + 2 * eps);
        // notch the lip around the bosses
        boss_positions()
            translate([0, 0, -lip_h - eps])
                cylinder(d = screw_boss_d + 0.8, h = lip_h + eps);
        // screw holes with counterbores for sealing washers
        boss_positions() {
            translate([0, 0, -lip_h - eps])
                cylinder(d = screw_clear_d, h = lid_t + lip_h + 2 * eps);
            translate([0, 0, lid_t - screw_head_h])
                cylinder(d = screw_head_d, h = screw_head_h + eps);
        }
    }
}

// TPU gasket that drops into the groove (alternative to silicone cord)
module gasket() {
    seal_ring(groove_w - 0.3, groove_d + 0.5);
}

// TPU plug for the USB-C port: an oversized body that squeezes into the
// slot (the grip holds the flange against the wall), a lead-in at the tip,
// plus the flange and a pull tab
module port_plug() {
    plug_h = wall + 0.5;
    hull() {
        usb_slot_shape([usb_slot[0] + plug_squeeze, usb_slot[1] + plug_squeeze],
                       plug_h - 0.8);
        usb_slot_shape([usb_slot[0] - 0.4, usb_slot[1] - 0.4], plug_h);
    }
    translate([0, 0, -1.5]) {
        usb_slot_shape([usb_slot[0] + 6, usb_slot[1] + 6], 1.5);
        translate([0, usb_slot[0] / 2 + 2, 0]) cube([4, 10, 1.5], center = false);
    }
}

// stand-ins for the parts, for the assembly view only
module ghosts() {
    z0 = floor_z + pcb_standoff;
    color("green", 0.7) translate([gnss_at[0], gnss_at[1], z0])
        cube([gnss_board[0], gnss_board[1], 1.6 + gnss_height]);
    color("blue", 0.7) translate([esp_at[0], esp_at[1], z0])
        cube([esp_board[0], esp_board[1], 1.6 + esp_height]);
    color("red", 0.7) translate([charger_at[0], charger_at[1], z0])
        cube([charger[0], charger[1], 1.6 + charger_port_z + 2]);
    color("purple", 0.7) translate([batt_at[0], batt_at[1], floor_z])
        cube(battery);
    color("gray") translate([wall, switch_y, switch_z])
        rotate([0, 90, 0]) cylinder(d = switch_nut, h = 18);
    color("white", 0.9) translate([ant_c[0], ant_c[1], body_h + lid_t])
        cylinder(d = antenna_dia, h = 18);
    color("gold") translate([sma_at[0], sma_at[1], body_h - 8])
        cylinder(d = 8, h = 8 + lid_t + 4);
}

// ---- checks ----
top_clear = inner_h - lip_h;
assert(pcb_standoff + 1.6 + gnss_height < top_clear - 2, "GNSS board too tall");
assert(battery[2] < top_clear - 1, "Battery holder too tall");
assert(switch_z + switch_nut / 2 < floor_z + top_clear, "Switch hits the lid lip");
assert(switch_y + switch_nut / 2 < outer_y - boss_inset - screw_boss_d / 2,
       "Switch hits the corner boss");
assert(charger[0] < end_zone, "Charger wider than the end zone");
assert(screw_depth >= insert_depth, "Lid screws too short to go through the inserts");
assert(screw_depth + 1 < inner_h, "Lid screws too long for the bosses");
assert(plug_squeeze > 0, "Port plug must be bigger than the slot to grip");
assert(antenna_dia + 4 < min(outer_x, outer_y), "Antenna wider than the lid");
assert(sma_at[0] > gnss_at[0] + gnss_board[0] - 2 ||
       sma_at[1] > gnss_at[1] + gnss_board[1],
       "SMA bulkhead lands over the GNSS board, check clearance");

if (part == "body") {
    body();
} else if (part == "lid") {
    translate([0, 0, lid_t]) rotate([180, 0, 0]) translate([0, -outer_y, 0]) lid();
} else if (part == "gasket") {
    gasket();
} else if (part == "port_plug") {
    translate([0, 0, 1.5]) port_plug();
} else {
    color("orange") body();
    color("darkorange") translate([0, 0, body_h]) lid();
    ghosts();
}

echo(str("Outer size: ", outer_x, " x ", outer_y, " x ", body_h + lid_t,
         " mm (without antenna)"));
echo(str("SMA bulkhead at ", sma_at));
