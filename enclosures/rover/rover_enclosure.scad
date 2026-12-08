// Pitch Marker RTK - rover enclosure (first sketch)
//
// A box that holds the GNSS receiver board and the ESP32-S3 Bluetooth
// bridge, with the GNSS antenna seated on the lid. The box straps to the
// line marker with two hose clips (jubilee clips) through channels in the
// base, so it fits any tube from about 20 to 50 mm without a custom clamp.
//
// All board sizes below are PLACEHOLDERS until the parts arrive. Measure
// them and update the values marked "MEASURE".
//
// Render a part:   openscad -D 'part="body"' -o body.stl rover_enclosure.scad
// Parts: "body", "lid", "assembly" (preview only, not for printing)
//
// Print in PETG or ASA (PLA softens in the sun). Print the body open side
// up and the lid top side down; the "lid" part is already flipped for that.

part = "assembly";

/* [Boards: MEASURE] */
gnss_board  = [60, 50];   // GNSS receiver PCB footprint (x, y). MEASURE
gnss_height = 14;         // tallest part on the GNSS board above the PCB. MEASURE
esp_board   = [52, 18];   // ESP32-S3 board footprint. MEASURE
esp_height  = 10;         // tallest part on the ESP32 board. MEASURE
pcb_standoff = 4;         // height of board standoffs above the floor

/* [Antenna: MEASURE] */
antenna_dia    = 62;      // base diameter of the antenna puck. MEASURE
antenna_seat_h = 1.5;     // depth of the locating recess for the antenna
cable_hole_dia = 7;       // antenna cable pass-through (fits SMA plug? MEASURE)

/* [Box] */
wall   = 2.4;
floor_t = 2.4;
lid_t  = 4;
corner_r = 5;
gap    = 3;               // clearance around boards
inner_h = 30;             // inside height of the body

/* [Fixings] */
screw_boss_d   = 8;
insert_hole_d  = 4.2;     // M3 heat-set insert
insert_depth   = 6;
screw_clear_d  = 3.4;     // M3 clearance in the lid
screw_head_d   = 6.2;
screw_head_h   = 3;

/* [Mounting] */
clip_w     = 14;          // hose clip band width + clearance
clip_h     = 3;           // hose clip band thickness + clearance
clip_pitch = 60;          // distance between the two clip channels
vgroove_w  = 24;          // V-groove under the base to sit the box on a tube
base_pad_h = 8;           // extra solid under the floor for the clip channels

/* [Ports] */
usb_w = 13;               // USB-C cable boot opening
usb_h = 8;
usb_z = 8;                // height of USB opening centre above the floor

$fn = 64;
eps = 0.01;

// ---- derived sizes ----
inner_x = max(gnss_board[0], esp_board[0]) + 2 * gap;
inner_y = gnss_board[1] + esp_board[1] + 3 * gap;
outer_x = inner_x + 2 * wall;
outer_y = inner_y + 2 * wall;
body_h  = base_pad_h + floor_t + inner_h;
boss_inset = wall + screw_boss_d / 2 - 1;

module rounded_box(size, r) {
    hull()
        for (x = [r, size[0] - r], y = [r, size[1] - r])
            translate([x, y, 0]) cylinder(r = r, h = size[2]);
}

module boss_positions() {
    for (x = [boss_inset, outer_x - boss_inset],
         y = [boss_inset, outer_y - boss_inset])
        translate([x, y, 0]) children();
}

// Standoffs for a board with corner holes. Hole positions are a guess
// (3.5 mm in from each corner). MEASURE.
module standoffs(board, at) {
    for (x = [3.5, board[0] - 3.5], y = [3.5, board[1] - 3.5])
        translate([at[0] + x, at[1] + y, 0])
            difference() {
                cylinder(d = 6, h = pcb_standoff + 0.5);
                translate([0, 0, 0.5])
                    cylinder(d = 2.5, h = pcb_standoff + eps); // self-tap M2.5
            }
}

gnss_at = [wall + gap, wall + gap];
esp_at  = [wall + gap, wall + 2 * gap + gnss_board[1]];

module body() {
    difference() {
        rounded_box([outer_x, outer_y, body_h], corner_r);

        // cavity
        translate([wall, wall, base_pad_h + floor_t])
            rounded_box([inner_x, inner_y, inner_h + eps], max(corner_r - wall, 1));

        // hose clip channels, running across the box (along y)
        for (s = [-1, 1])
            translate([outer_x / 2 + s * clip_pitch / 2 - clip_w / 2, -eps,
                       (base_pad_h - clip_h) / 2])
                cube([clip_w, outer_y + 2 * eps, clip_h]);

        // V-groove underneath, along x, so the box self-centres on a tube
        translate([-eps, outer_y / 2, 0])
            rotate([0, 90, 0])
                linear_extrude(outer_x + 2 * eps)
                    polygon([[0, -vgroove_w / 2], [0, vgroove_w / 2],
                             [-vgroove_w / 2 * 0.5, 0]]);

        // USB-C opening on the end wall, next to the ESP32
        translate([-eps, esp_at[1] + esp_board[1] / 2 - usb_w / 2,
                   base_pad_h + floor_t + usb_z - usb_h / 2])
            cube([wall + 2 * eps, usb_w, usb_h]);

        // drain hole in the lowest corner of the floor
        translate([outer_x - wall - 4, wall + 4, base_pad_h - eps])
            cylinder(d = 3, h = floor_t + 2 * eps);
        // carry the drain through the base pad
        translate([outer_x - wall - 4, wall + 4, -eps])
            cylinder(d = 3, h = base_pad_h + 2 * eps);
    }

    // screw bosses with heat-set insert holes
    // (sunk 0.5 mm into the floor so they fuse with it)
    translate([0, 0, base_pad_h + floor_t - 0.5])
        boss_positions()
            difference() {
                cylinder(d = screw_boss_d, h = inner_h + 0.5);
                translate([0, 0, inner_h + 0.5 - insert_depth])
                    cylinder(d = insert_hole_d, h = insert_depth + eps);
            }

    // board standoffs
    translate([0, 0, base_pad_h + floor_t - 0.5]) {
        standoffs(gnss_board, gnss_at);
        standoffs(esp_board, esp_at);
    }
}

module lid() {
    lip = 1.6;     // lip that drops inside the body to keep rain out
    lip_h = 3;
    difference() {
        union() {
            rounded_box([outer_x, outer_y, lid_t], corner_r);
            // inner lip
            translate([wall + 0.3, wall + 0.3, -lip_h])
                difference() {
                    rounded_box([inner_x - 0.6, inner_y - 0.6, lip_h + eps],
                                max(corner_r - wall, 1));
                    translate([lip, lip, -eps])
                        rounded_box([inner_x - 0.6 - 2 * lip,
                                     inner_y - 0.6 - 2 * lip, lip_h + 3 * eps],
                                    max(corner_r - wall - lip, 0.5));
                }
        }
        // antenna locating recess in the top, centred on the lid.
        // A recess (not a raised ring) keeps the top flat so the lid
        // prints top side down.
        translate([outer_x / 2, outer_y / 2, lid_t - antenna_seat_h])
            cylinder(d = antenna_dia + 0.6, h = antenna_seat_h + eps);
        // notch the lip around the corner screw bosses
        boss_positions()
            translate([0, 0, -lip_h - eps])
                cylinder(d = screw_boss_d + 0.8, h = lip_h + eps);
        // screw holes with counterbores
        boss_positions() {
            translate([0, 0, -lip_h - eps])
                cylinder(d = screw_clear_d, h = lid_t + lip_h + 2 * eps);
            translate([0, 0, lid_t - screw_head_h])
                cylinder(d = screw_head_d, h = screw_head_h + eps);
        }
        // antenna cable hole, just inside the antenna ring edge
        translate([outer_x / 2 + antenna_dia / 2 - cable_hole_dia / 2 - 1,
                   outer_y / 2, -lip_h - eps])
            cylinder(d = cable_hole_dia, h = lid_t + lip_h + 2 * eps);
    }
}

// Rough stand-ins for the boards and antenna, for the assembly view only
module ghosts() {
    z0 = base_pad_h + floor_t + pcb_standoff;
    color("green", 0.6) translate([gnss_at[0], gnss_at[1], z0])
        cube([gnss_board[0], gnss_board[1], 1.6]);
    color("darkgreen", 0.4) translate([gnss_at[0] + 10, gnss_at[1] + 10, z0 + 1.6])
        cube([gnss_board[0] - 20, gnss_board[1] - 20, gnss_height]);
    color("blue", 0.6) translate([esp_at[0], esp_at[1], z0])
        cube([esp_board[0], esp_board[1], 1.6]);
    color("white", 0.9) translate([outer_x / 2, outer_y / 2, body_h + lid_t])
        translate([0, 0, -antenna_seat_h]) cylinder(d = antenna_dia, h = 18);
}

// Checks: boards must fit under the lid lip
assert(pcb_standoff + 1.6 + gnss_height + 3 + 2 < inner_h,
       "GNSS board too tall for inner_h");
assert(antenna_dia + 4 < min(outer_x, outer_y),
       "Antenna wider than the lid");

if (part == "body") {
    body();
} else if (part == "lid") {
    // flipped so the flat top prints on the bed
    translate([0, 0, lid_t]) rotate([180, 0, 0]) translate([0, -outer_y, 0]) lid();
} else {
    color("orange") body();
    color("darkorange") translate([0, 0, body_h]) lid();
    ghosts();
}

echo(str("Outer size: ", outer_x, " x ", outer_y, " x ", body_h + lid_t, " mm (without antenna)"));
