/* Pitch marking guidance: the logic between the rover's NMEA and the screen.

   No browser needed, so it is tested in Node (sim/tests/js/) and the headless
   run (python -m pmsim mark) drives it the same way the page does.

     reader   NMEA text in, latest GGA position and RMC course out
     frame    two setup pegs tie pitch metres to latitude and longitude
     guide    for one job step: how far off the line, paint on or off, where the next peg is
     Session  all of it together: feed(text), record(), next(), screen()

   The machine is a transfer-wheel line marker: it paints while its front
   wheel is down, and the person lifts the front (pushes the handle down) to
   stop. So the paint cue is "PUT DOWN in 1.5 m", "PAINTING", "LIFT FRONT in
   3.2 m", "LIFT NOW". The phone sits in a fixed mount, the antenna over the
   paint wheel (or a set distance from it, wheelOffset).

   Pitch metres follow Ian's app: x across from the left touchline, y up the
   pitch from the first try line. Bearings are degrees clockwise from +y.

   Works in a browser (window.PitchGuidance) and in Node (require). */
(function (root, factory) {
  if (typeof module === "object" && module.exports) module.exports = factory();
  else root.PitchGuidance = factory();
})(typeof self !== "undefined" ? self : this, function () {
  "use strict";

  const RTK_FIXED = 4;
  const DIRECTION_MSG = "Walk forward a few steps so it knows which way the wheel is";
  const STALE_MS = 500;        // no GGA for this long: treat the position as lost, paint off
  const SETUP_TOL = 0.05;      // warn if the setup pegs are further apart or closer than this, metres
  const PAINT_GATE = 0.10;     // paint off if more than this far off the line, metres
  const ON_LINE = 0.02;        // "On line" within this, metres
  const ON_PEG = 0.02;         // "On the spot" within this, metres
  const RUNUP = 1.0;           // start walking this far before the line starts, metres
  const LINE_DONE = 0.2;       // the line is finished once this far past its end, metres
  const RECORD_SAMPLES = 20;   // average this many fixed positions (2 s) to record a setup peg
  const RECORD_SPREAD = 0.03;  // and refuse if they wander more than this, metres
  const CUE_LEAD_S = 0.4;      // say "NOW" this long before the wheel should go down or lift (reaction time)
  const MIN_LEAD = 0.15;       // but never less than this far ahead, metres
  const TIP_SLACK = 0.15;      // lifting the front tips the antenna back a few cm: ignore backward jumps this small
  const HEADING_SPEED = 0.3;   // only trust the direction of travel above this speed, m/s (no compass: metal machine)
  const D2R = Math.PI / 180;

  /* ---- lat/lon to local metres ----
     WGS84 radii of curvature at the origin, the same maths as sim/pmsim/geo.py
     and sim/web/index.html. A round earth would be 6 cm out over 20 m at 52 N. */
  function toLocal(o, p) {
    const a = 6378137, e2 = 0.00669437999014, alt = o.alt || 0;
    const sin = Math.sin(o.lat * D2R), w = Math.sqrt(1 - e2 * sin * sin);
    const rNorth = a * (1 - e2) / (w * w * w), rEast = a / w;
    return [(p.lon - o.lon) * D2R * (rEast + alt) * Math.cos(o.lat * D2R), (p.lat - o.lat) * D2R * (rNorth + alt)];
  }
  /* the other way: p moved e metres east and n metres north (small moves only) */
  function offsetLL(p, e, n) {
    const a = 6378137, e2 = 0.00669437999014, alt = p.alt || 0;
    const sin = Math.sin(p.lat * D2R), w = Math.sqrt(1 - e2 * sin * sin);
    const rNorth = a * (1 - e2) / (w * w * w), rEast = a / w;
    return {lat: p.lat + n / (rNorth + alt) / D2R, lon: p.lon + e / ((rEast + alt) * Math.cos(p.lat * D2R)) / D2R, alt: p.alt};
  }

  /* ---- NMEA: join chunks, split on new lines, check checksums ---- */
  /* the antenna-to-wheel offset (fwd ahead, right to the right, metres) as east/north metres
     when the machine faces h (degrees, in whatever frame the answer is wanted) */
  function offsetVector(fwd, right, h) {
    const s = Math.sin(h * D2R), c = Math.cos(h * D2R);
    return [fwd * s + right * c, fwd * c - right * s];
  }

  /* The offset from two records of the antenna with the wheel on one peg, facing two ways:
     a1 + R(h1) o = a2 + R(h2) o, solved for o = (fwd, right). With the machine turned right round
     this is the same as "the wheel is half way between the two antenna positions"; solving it
     exactly also copes with a turn that is not quite 180 degrees. Records: {lat, lon, alt, course}. */
  function solveOffset(r1, r2) {
    const d = toLocal(r1, r2);   // a2 - a1, east/north metres
    const a = Math.sin(r1.course * D2R) - Math.sin(r2.course * D2R), b = Math.cos(r1.course * D2R) - Math.cos(r2.course * D2R);
    let turn = Math.abs(((r2.course - r1.course) % 360 + 540) % 360 - 180);   // 0..180
    const res = {turn: Math.round(turn * 10) / 10, problems: []};
    const k = a * a + b * b;
    if (turn < 30 || k < 1e-6) {
      res.problems.push("The machine was not turned round: only " + Math.round(turn) + " degrees between the two records");
      res.good = false;
      return res;
    }
    // (R1 - R2) o = d, with R(h) = [[sin h, cos h], [cos h, -sin h]], so R1 - R2 = [[a, b], [b, -a]]
    // and (R1 - R2)^-1 = [[a, b], [b, -a]] / (a^2 + b^2)
    res.fwd = (a * d[0] + b * d[1]) / k;
    res.right = (b * d[0] - a * d[1]) / k;
    res.apart = Math.hypot(d[0], d[1]);
    res.spread = Math.max(r1.spread || 0, r2.spread || 0);
    if (turn < 150) res.problems.push("Turn it further round: the two records are " + Math.round(turn) + " degrees apart, aim for about 180");
    if (Math.hypot(res.fwd, res.right) > 1.5) res.problems.push("Over 1.5 m: check the wheel was on the same peg both times");
    res.good = res.problems.length === 0;
    return res;
  }

  function checksumOk(line) {
    const star = line.lastIndexOf("*");
    if (line[0] !== "$" || star < 0) return false;
    let x = 0;
    for (let i = 1; i < star; i++) x ^= line.charCodeAt(i);
    return x.toString(16).toUpperCase().padStart(2, "0") === line.slice(star + 1).toUpperCase();
  }
  function degMin(v, h) {
    if (!v) return null;
    const dot = v.indexOf("."), deg = parseInt(v.slice(0, dot - 2), 10), min = parseFloat(v.slice(dot - 2));
    const d = deg + min / 60;
    return h === "S" || h === "W" ? -d : d;
  }
  class NmeaReader {
    constructor() { this.buf = ""; this.pos = null; this.course = null; this.speed = 0; this.bad = 0; this.onFix = null; }
    feed(text, now) {
      this.buf += text;
      const parts = this.buf.split("\n");
      this.buf = parts.pop();
      if (this.buf.length > 512) this.buf = "";   // never grow without end on junk
      for (const raw of parts) this.line(raw.trim(), now);
    }
    line(line, now) {
      if (!line) return;
      if (!checksumOk(line)) { this.bad++; return; }
      const f = line.slice(1, line.lastIndexOf("*")).split(",");
      const kind = f[0].slice(-3);
      if (kind === "GGA") {
        const q = parseInt(f[6] || "0", 10);
        this.pos = q ? {lat: degMin(f[2], f[3]), lon: degMin(f[4], f[5]), alt: parseFloat(f[9]) || 0, q, t: now} : {q: 0, t: now};
        if (this.onFix) this.onFix(this.pos);
      } else if (kind === "RMC") {
        const ms = parseFloat(f[7]) * 0.514444, c = parseFloat(f[8]);
        this.speed = f[2] === "A" && isFinite(ms) ? ms : 0;
        // travel direction, so left and right follow the way the person walks
        this.course = f[2] === "A" && ms > 0.2 && isFinite(c) ? {deg: c, t: now} : null;
      }
    }
  }

  /* ---- the two setup pegs ----
     p1, p2: recorded {lat, lon, alt}. pt1, pt2: where those pegs are in pitch metres.
     Turns lat/lon into pitch metres with peg 1 as the origin and the
     peg 1 to peg 2 direction matching the plan. Rotation only, no stretching:
     a distance that does not match the plan is reported, not hidden. */
  function makeFrame(p1, p2, pt1, pt2) {
    const m = toLocal(p1, p2);
    const ex = pt2[0] - pt1[0], ey = pt2[1] - pt1[1];
    const measured = Math.hypot(m[0], m[1]), expected = Math.hypot(ex, ey);
    const phi = Math.atan2(ey, ex) - Math.atan2(m[1], m[0]);
    const c = Math.cos(phi), s = Math.sin(phi);
    const headingDeg = ((phi / D2R) % 360 + 360) % 360;   // compass bearing of the pitch +y axis
    return {
      origin: {lat: p1.lat, lon: p1.lon, alt: p1.alt || 0}, pt1, pt2,
      measured, expected, diff: measured - expected, ok: Math.abs(measured - expected) <= SETUP_TOL,
      headingDeg,
      toPitch(p) { const l = toLocal(this.origin, p); return [pt1[0] + c * l[0] - s * l[1], pt1[1] + s * l[0] + c * l[1]]; },
      toLL(q) { const x = q[0] - pt1[0], y = q[1] - pt1[1]; return offsetLL(this.origin, c * x + s * y, -s * x + c * y); },
      bearing(courseDeg) { return ((courseDeg - headingDeg) % 360 + 360) % 360; },
    };
  }

  /* ---- a pitch placed by hand (on a map), not from pegs ----
     A placement is {origin: {lat, lon, alt}, heading}: where pitch (0, 0) is, and the
     compass bearing of the pitch +y axis (up the pitch). The shape is always exact;
     only where it sits depends on how well it was placed. */
  function placeFrame(pl) {
    const h = pl.heading * D2R, ex = [Math.sin(h + Math.PI / 2), Math.cos(h + Math.PI / 2)];
    // a frame "measured" from two made-up pegs 100 m apart along the pitch x axis: same maths as the pegs
    const p2 = offsetLL(pl.origin, 100 * ex[0], 100 * ex[1]);
    const f = makeFrame(Object.assign({alt: 0}, pl.origin), Object.assign(p2, {alt: pl.origin.alt || 0}), [0, 0], [100, 0]);
    f.measured = f.expected = null; f.diff = 0; f.ok = true;
    f.headingDeg = ((pl.heading % 360) + 360) % 360;
    f.placed = {origin: {lat: pl.origin.lat, lon: pl.origin.lon, alt: pl.origin.alt || 0}, heading: f.headingDeg};
    return f;
  }
  /* any frame as a placement, so a peg setup can be saved, nudged and turned the same way */
  function placementOf(frame) {
    if (frame.placed) return {origin: Object.assign({}, frame.placed.origin), heading: frame.placed.heading};
    return {origin: frame.toLL([0, 0]), heading: frame.headingDeg};
  }
  /* move the whole pitch dx across and dy up the pitch, metres */
  function movePlacement(pl, dx, dy) {
    const h = pl.heading * D2R, c = Math.cos(h), s = Math.sin(h);
    return {origin: offsetLL(pl.origin, c * dx + s * dy, -s * dx + c * dy), heading: pl.heading};
  }
  /* turn the pitch by d degrees (clockwise) about one of its own points, which stays put */
  function rotatePlacement(pl, d, pivot) {
    const before = placeFrame(pl).toLL(pivot);
    const turned = {origin: pl.origin, heading: ((pl.heading + d) % 360 + 360) % 360};
    const after = placeFrame(turned).toLL(pivot);
    const back = toLocal(after, before);
    return {origin: offsetLL(pl.origin, back[0], back[1]), heading: turned.heading};
  }

  /* ---- one line step ---- */
  function lineGeom(step) {
    const a = step.from, b = step.to;
    const len = Math.hypot(b[0] - a[0], b[1] - a[1]), ux = (b[0] - a[0]) / len, uy = (b[1] - a[1]) / len;
    const alongOf = q => (q[0] - a[0]) * ux + (q[1] - a[1]) * uy;
    const dashPoint = d => step.along ? [a[0], d] : [d, a[1]];   // as Ian's diagram reads a dash value
    let runs = step.dashes
      ? step.dashes.map(([d0, d1]) => { const s0 = alongOf(dashPoint(d0)), s1 = alongOf(dashPoint(d1)); return [Math.max(0, Math.min(s0, s1)), Math.min(len, Math.max(s0, s1))]; })
      : [[0, len]];
    runs = runs.filter(r => r[1] > r[0]).sort((p, q) => p[0] - q[0]);
    return {a, b, len, ux, uy, runs, alongOf, bearing: (Math.atan2(ux, uy) / D2R + 360) % 360};
  }

  /* which dash `along` is in, and how far on the paint should go on or off (walking forwards) */
  function paintWindow(g, along) {
    const run = g.runs.findIndex(r => along >= r[0] && along <= r[1]);
    let nextChange = null;
    if (run >= 0) nextChange = g.runs[run][1] - along;
    else { const r = g.runs.find(r => r[0] > along); if (r) nextChange = r[0] - along; }
    return {run, inside: run >= 0, nextChange};
  }

  /* p: position in pitch metres. bearing: way the person walks (pitch degrees) or null. */
  function guideLine(g, p, bearing) {
    const dx = p[0] - g.a[0], dy = p[1] - g.a[1];
    const along = dx * g.ux + dy * g.uy;
    const offLine = dx * g.uy - dy * g.ux;   // + = right of the line looking from `from` to `to`
    const reversed = bearing != null && Math.cos((bearing - g.bearing) * D2R) < 0;
    const off = reversed ? -offLine : offLine;   // + = to the person's right
    const w = paintWindow(g, along);
    const near = Math.abs(offLine) <= PAINT_GATE;
    const nextChange = !reversed && near ? w.nextChange : null;   // metres to walk until paint should go on or off
    return {along, off, offLine, reversed, inside: w.inside, run: w.run, near, nextChange, complete: along > g.len + LINE_DONE};
  }

  /* The one big cue for the wheel. l: guideLine result (with the tip-proof along), speed m/s.
     state: painting | lift-now | down-soon | down-now | front-up | off-line */
  function wheelCue(l, speed) {
    const lead = Math.max(MIN_LEAD, speed * CUE_LEAD_S);
    if (l.inside && !l.near) return {state: "off-line", text: "LIFT FRONT", sub: "too far off the line: " + cm(l.offLine)};
    if (l.inside) {
      if (l.nextChange != null && l.nextChange <= lead) return {state: "lift-now", text: "LIFT NOW", sub: ""};
      if (l.nextChange != null && l.nextChange < 3) return {state: "painting", text: "LIFT FRONT in " + metres(l.nextChange), sub: "painting", dist: l.nextChange};
      return {state: "painting", text: "PAINTING", sub: l.nextChange != null ? "lift front in " + metres(l.nextChange) : "", dist: l.nextChange};
    }
    if (l.nextChange != null) {
      if (l.nextChange <= lead) return {state: "down-now", text: "PUT DOWN NOW", sub: ""};
      return {state: "down-soon", text: "PUT DOWN in " + metres(l.nextChange), sub: "front up", dist: l.nextChange};
    }
    return {state: "front-up", text: "FRONT UP", sub: "no more paint on this line"};
  }
  const WHEEL_DOWN = ["painting", "down-now"];   // cue states that mean the wheel should be on the grass

  /* where a target is from p, and in the person's frame if we know which way they face */
  function guidePeg(target, p, bearing) {
    const dx = target[0] - p[0], dy = target[1] - p[1], dist = Math.hypot(dx, dy);
    let ahead = null, right = null;
    if (bearing != null) {
      const hx = Math.sin(bearing * D2R), hy = Math.cos(bearing * D2R);
      ahead = dx * hx + dy * hy;
      right = dx * hy - dy * hx;
    }
    return {dx, dy, dist, ahead, right, on: dist <= ON_PEG};
  }

  function cm(m) { return Math.round(Math.abs(m) * 100) + " cm"; }
  function metres(m) { return Math.abs(m) < 1 ? cm(m) : Math.abs(m).toFixed(1) + " m"; }

  /* ---- the whole job ---- */
  class Session {
    constructor(opts) {
      this.steps = opts.steps;
      this.setup = opts.setup;                 // [{name, pt}, {name, pt}]
      this.auto = !!opts.auto;                 // hands-free: mark pegs and move on to the next line by itself
      this.wheelOffset = opts.wheelOffset || 0;   // paint wheel this far ahead of the antenna, metres
      this.wheelSide = opts.wheelSide || 0;       // and this far to its right, metres
      this.cal = [];                           // calibrating the offset on a peg: the records so far
      this.heading = null;                     // last known direction of travel, pitch degrees, held when stopped
      this.anchor = null;                      // for heading from successive fixes when there is no RMC course
      this.reader = new NmeaReader();
      this.recent = [];                        // recent fixed positions, for averaging and "standing still"
      this.course = null;                      // last direction of travel, true degrees, for the wheel offset at setup
      this.courseAnchor = null;
      this.reader.onFix = pos => {
        if (pos.q === RTK_FIXED) {
          this.recent.push(pos); if (this.recent.length > 40) this.recent.shift();
          this.trackCourse(pos);
        } else this.recent.length = 0;
      };
      this.recorded = [];                      // setup pegs recorded: [{lat, lon, alt}]
      this.frame = null;
      this.index = 0;
      this.marked = {};                        // "step.point" -> {at:[x,y] measured, err}
      this.trail = [];                         // [x, y, step] where paint was called for
      this.enterStep();
      if (opts.frame) this.useFrame(opts.frame);
    }

    feed(text, now) { this.reader.feed(text, now); }

    /* direction of travel in true degrees, held when stopped (no frame needed, so setup can use it) */
    trackCourse(pos) {
      const c = this.reader.course;
      if (c && pos.t - c.t <= STALE_MS && this.reader.speed >= HEADING_SPEED) { this.course = c.deg; this.courseAnchor = pos; return; }
      if (!this.courseAnchor) { this.courseAnchor = pos; return; }
      const l = toLocal(this.courseAnchor, pos);
      if (Math.hypot(l[0], l[1]) >= 0.5) { this.course = (Math.atan2(l[0], l[1]) / D2R + 360) % 360; this.courseAnchor = pos; }
    }

    /* true if the last GGA is RTK fixed and fresh */
    fixed(now) { const p = this.reader.pos; return !!(p && p.q === RTK_FIXED && p.lat != null && now - p.t <= STALE_MS); }

    stillFor(n) {   // the last n fixed positions all within 2 cm of each other
      if (this.recent.length < n) return false;
      const r = this.recent.slice(-n), o = r[0];
      return r.every(p => { const l = toLocal(o, p); return Math.hypot(l[0], l[1]) < 0.02; });
    }

    /* record the setup peg the rover is stood on now */
    record(now) {
      if (this.frame) { this.recorded = []; this.setFrame(null); }   // start the setup again: back to setup mode
      if (!this.fixed(now)) return {ok: false, msg: "Wait for RTK fix"};
      const r = this.recent.slice(-RECORD_SAMPLES);
      if (r.length < RECORD_SAMPLES / 2) return {ok: false, msg: "Hold still on the peg"};
      const mean = {lat: avg(r, "lat"), lon: avg(r, "lon"), alt: avg(r, "alt")};
      const spread = Math.max(...r.map(p => { const l = toLocal(mean, p); return Math.hypot(l[0], l[1]); }));
      if (spread > RECORD_SPREAD) return {ok: false, msg: "Hold still on the peg"};
      // the wheel is on the peg, not the antenna: move along the way the machine was pushed onto it
      if (this.hasOffset()) {
        if (this.course == null) return {ok: false, msg: "Push the wheel onto the peg, then Record"};
        const d = offsetVector(this.wheelOffset, this.wheelSide, this.course);
        Object.assign(mean, offsetLL(mean, d[0], d[1]));
      }
      this.recorded.push(mean);
      if (this.recorded.length === 2) {
        const f = makeFrame(this.recorded[0], this.recorded[1], this.setup[0].pt, this.setup[1].pt);
        f.pegs = this.recorded.slice();
        this.setFrame(f);
      }
      return {ok: true, msg: "Recorded " + this.setup[this.recorded.length - 1].name};
    }

    /* reuse a saved setup (same base, same pegs): {pegs:[p1, p2]}, or a placed pitch: {placed:{origin, heading}} */
    useFrame(saved) {
      if (saved.placed) { this.usePlacement(saved.placed); return; }
      this.recorded = saved.pegs.slice(0, 2);
      const f = makeFrame(this.recorded[0], this.recorded[1], this.setup[0].pt, this.setup[1].pt);
      f.pegs = this.recorded.slice();
      this.setFrame(f);
    }
    resetSetup() { this.recorded = []; this.setFrame(null); }

    /* Every change of frame (pegs recorded, saved setup, placed, nudged, snapped) comes through here.
       Anything kept in pitch metres was in the old frame, so it is carried over through lat/lon (paint
       already on the grass, pegs already in) or worked out again (the heading, from the true course),
       or started afresh (the anchor for heading from fixes, and progress along the current line). */
    setFrame(f) {
      const old = this.frame;
      this.frame = f;
      if (old && f) {
        const move = q => f.toPitch(old.toLL(q));
        this.trail = this.trail.map(t => { const q = move(t); return [q[0], q[1], t[2]]; });
        for (const k of Object.keys(this.marked)) this.marked[k].at = move(this.marked[k].at);
      }
      this.heading = f && this.course != null ? f.bearing(this.course) : null;
      this.anchor = null;
      this.enterStep();
    }
    /* carry what is known about the machine over from an earlier session (the page makes a new one
       when the pitch size changes): its direction of travel, so the wheel offset is not lost */
    carryFrom(other) {
      this.course = other.course; this.courseAnchor = other.courseAnchor;
      if (this.frame) this.heading = this.course != null ? this.frame.bearing(this.course) : null;
    }

    /* set the pitch up from a placement (map, or saved) instead of two pegs */
    usePlacement(pl) { this.recorded = []; this.setFrame(placeFrame(pl)); }
    placement() { return this.frame ? placementOf(this.frame) : null; }

    /* the wheel in pitch metres of any frame, say a placement still being edited. The direction comes
       from the true course (not this.heading, which is in the current frame), turned into that frame.
       With a wheel offset and no known direction yet it refuses rather than guess. */
    wheelIn(frame, now) {
      if (!this.fixed(now)) return {msg: "Wait for RTK fix"};
      const p = this.wheel(frame.toPitch(this.reader.pos), this.course == null ? null : frame.bearing(this.course));
      return p ? {p} : {msg: "Push the machine a step onto the peg, so it knows which way the wheel is"};
    }
    /* the planned peg nearest the wheel, for placement pl: how far off a placed pitch is on the ground */
    checkPlacement(pl, now) {
      const w = this.wheelIn(placeFrame(pl), now);
      return w.p ? {ok: true, nearest: nearestPeg(this.steps, this.setup, w.p)} : {ok: false, msg: w.msg};
    }
    /* placement pl moved so its nearest planned peg is exactly where the wheel is (keeps the angle) */
    snapPlacement(pl, now) {
      const c = this.checkPlacement(pl, now);
      if (!c.ok) return c;
      const n = c.nearest;
      if (n.dist > 10) return {ok: false, msg: "No planned peg within 10 m"};
      return {ok: true, placement: movePlacement(pl, n.dx, n.dy), moved: n.dist, name: n.name,
              msg: "Moved the pitch " + metres(n.dist) + ": " + (n.name ? "peg " + n.name : "that peg") + " is where you stand"};
    }
    nearestPoint(now) {
      if (!this.frame) return null;
      const c = this.checkPlacement(this.placement(), now);
      return c.ok ? c.nearest : null;
    }
    snapToNearest(now) {
      if (!this.frame) return {ok: false, msg: "Set the pitch up first"};
      const r = this.snapPlacement(this.placement(), now);
      if (r.ok) this.usePlacement(r.placement);
      return r;
    }

    /* Where the job is, for the page to keep on the phone: if the page reloads mid-job (phones reload
       pages they put to sleep) resume() picks it up at the same step, with the pegs already in, and
       on a line from where the paint stopped, so nothing is skipped or painted twice. */
    progress() {
      let along = null;
      if (this.steps[this.index].kind === "line" && (this.phase === "mark" || this.phase === "back"))
        along = this.resumeAt != null ? this.resumeAt : this.painting ? this.paintAlong : this.peak;
      return {index: this.index, marked: this.marked, along};
    }
    resume(p) {
      this.index = Math.max(0, Math.min(this.steps.length - 1, p.index | 0));
      this.enterStep();
      this.marked = Object.assign({}, p.marked || {});
      // mid-line: carry on from where the paint stopped. The person is stood about there (the screen
      // went blank), so the usual BACK UP check takes them back if they rolled on past planned paint.
      if (p.along != null && isFinite(p.along) && this.steps[this.index].kind === "line") {
        this.phase = "mark"; this.resumeAt = p.along; this.peak = p.along;
      }
    }

    enterStep() { this.liftNeeded = false; this.wheelAsked = false; this.phase = "approach"; this.painting = false; this.paintAlong = null; this.resumeAt = null; this.peak = null; }
    next() { if (this.index < this.steps.length - 1) { this.index++; this.enterStep(); } }
    prev() { if (this.index > 0) { this.index--; this.enterStep(); } }

    /* antenna in pitch metres, or null without a fresh RTK fix */
    antenna(now) {
      if (!this.frame || !this.fixed(now)) return null;
      return this.frame.toPitch(this.reader.pos);
    }
    /* direction of travel from RMC course, or from successive fixes, only when moving; held when stopped */
    track(a, now) {
      if (!a) return;
      const c = this.reader.course;
      if (c && now - c.t <= STALE_MS && this.reader.speed >= HEADING_SPEED) { this.heading = this.frame.bearing(c.deg); this.anchor = a; return; }
      if (!this.anchor) { this.anchor = a; return; }
      const dx = a[0] - this.anchor[0], dy = a[1] - this.anchor[1];
      if (Math.hypot(dx, dy) >= 0.5) { this.heading = (Math.atan2(dx, dy) / D2R + 360) % 360; this.anchor = a; }
    }
    /* The paint wheel: the antenna moved wheelOffset along heading h. The one place a wheel position
       is made: with an offset set and no direction known yet (a saved setup or placement loaded with
       the machine standing still) there is no wheel position, rather than the antenna's. */
    wheel(a, h) {
      if (!a || !this.hasOffset()) return a;
      if (h == null) return null;
      const d = offsetVector(this.wheelOffset, this.wheelSide, h);
      return [a[0] + d[0], a[1] + d[1]];
    }
    hasOffset() { return !!(this.wheelOffset || this.wheelSide); }
    needsDirection(now) { return !!(this.frame && this.hasOffset() && this.heading == null && this.fixed(now)); }

    /* Calibrate the offset on a peg: wheel on the peg, walked straight on, Record 1; turn the machine
       right round (walk off, loop back, come on the other way), wheel on the same peg, Record 2.
       Each record is a few seconds of fixes averaged, with the direction the machine came on. */
    calReset() { this.cal = []; }
    calRecord(now) {
      if (this.cal.length >= 2) this.cal = [];
      if (!this.fixed(now)) return {ok: false, msg: "Wait for RTK fix"};
      const r = this.recent.slice(-RECORD_SAMPLES);
      if (r.length < RECORD_SAMPLES / 2) return {ok: false, msg: "Hold still on the peg"};
      const mean = {lat: avg(r, "lat"), lon: avg(r, "lon"), alt: avg(r, "alt")};
      const spread = Math.max(...r.map(p => { const l = toLocal(mean, p); return Math.hypot(l[0], l[1]); }));
      if (spread > RECORD_SPREAD) return {ok: false, msg: "Hold still on the peg"};
      if (this.course == null) return {ok: false, msg: "Walk the wheel straight onto the peg, then Record"};
      this.cal.push(Object.assign(mean, {course: this.course, spread}));
      if (this.cal.length === 1) return {ok: true, n: 1, msg: "Recorded 1. Now turn the machine right round, wheel back on the same peg, and Record 2"};
      const res = solveOffset(this.cal[0], this.cal[1]);
      return Object.assign({ok: true, n: 2}, res);
    }
    position(now) { return this.wheel(this.antenna(now), this.heading); }
    walkBearing(now) {
      const c = this.reader.course;
      return this.frame && c && now - c.t <= STALE_MS ? this.frame.bearing(c.deg) : null;
    }

    /* pegs in this step not yet marked, by index */
    openPoints(step) { return (step.pts || []).map((p, i) => i).filter(i => !this.marked[this.index + "." + i]); }

    /* mark the nearest open peg of a peg step here */
    markPeg(now) {
      const step = this.steps[this.index], p = this.position(now);
      if (!p && this.needsDirection(now)) return {ok: false, msg: DIRECTION_MSG};
      if (!p || step.kind !== "peg") return {ok: false, msg: "Wait for RTK fix"};
      const open = this.openPoints(step);
      if (!open.length) return {ok: false, msg: "All pegs in this step are in"};
      const i = nearest(open, step.pts, p);
      const t = step.pts[i][1];
      this.marked[this.index + "." + i] = {at: p, err: Math.hypot(p[0] - t[0], p[1] - t[1])};
      return {ok: true, msg: "Peg in"};
    }

    /* everything the screen (or the simulated walker) needs, now */
    screen(now) {
      const step = this.steps[this.index], ok = this.fixed(now), q = this.reader.pos ? this.reader.pos.q : 0;
      const base = {step: this.index, steps: this.steps.length, title: step.title, kind: step.kind, ok, q,
                    fresh: !!(this.reader.pos && now - this.reader.pos.t <= STALE_MS)};
      if (!this.frame) {
        const k = this.recorded.length, s = this.setup[k];
        return Object.assign(base, {mode: "setup", setupIdx: k, setupName: s.name, setupPt: s.pt, paint: false,
          say: ok ? "Stand on peg " + s.name + " and press Record" : "Wait for RTK fix",
          cue: ok ? {state: "setup", text: "SETUP: PEG " + s.name, sub: "wheel on peg " + s.name + ", then Record"} : {state: "no-fix", text: "WAIT FOR FIX", sub: "setup"}});
      }
      const a = this.antenna(now), bearing = this.walkBearing(now);
      this.track(a, now);
      // on a line the machine faces along it (it may be pulled back a bit, which flips the course)
      const g = step.kind === "line" ? lineGeom(step) : null;
      const heading = g && this.phase !== "approach" ? g.bearing : this.heading;
      const p = this.wheel(a, heading);
      Object.assign(base, {pos: p, antennaPos: a, heading, speed: this.reader.speed, bearing, setupDiff: this.frame.diff, setupOk: this.frame.ok});
      // a fix but no wheel position (offset set, direction not known yet): no guidance, no pegs marked
      if (a && !p && (step.kind === "line" || step.kind === "peg"))
        return Object.assign(base, {mode: "direction", paint: false, say: DIRECTION_MSG,
                                    cue: {state: "direction", text: "WALK A FEW STEPS", sub: "so it knows where the wheel is"}});
      if (step.kind === "line") return Object.assign(base, this.lineScreen(step, p, bearing, now, g));
      if (step.kind === "peg" && step.pts && step.pts.length) return Object.assign(base, this.pegScreen(step, p, bearing, now));
      if (step.kind === "done") return Object.assign(base, {mode: "done", paint: false, say: "Pitch finished", cue: {state: "done", text: "PITCH DONE", sub: ""}});
      if (this.auto) this.next();   // nothing to do here with the rover (say "Check it is square")
      return Object.assign(base, {mode: "info", paint: false, say: step.text, cue: {state: "info", text: step.title.toUpperCase(), sub: "press Next"}});
    }

    pegScreen(step, p, bearing, now) {
      const open = this.openPoints(step);
      if (!open.length) {
        const cue = {state: "info", text: "PEGS DONE", sub: this.auto ? "" : "press Next"};
        if (this.auto) { this.next(); return {mode: "peg", paint: false, complete: true, say: "Pegs done", cue}; }
        return {mode: "peg", paint: false, complete: true, say: "All pegs in. Press Next", cue};
      }
      // with no position, keep pointing at the first open peg rather than guessing
      const i = p ? nearest(open, step.pts, p) : open[0];
      const target = step.pts[i][1];
      if (!p) return {mode: "peg", paint: false, target, left: open.length, say: "Wait for RTK fix",
                      cue: {state: "no-fix", text: "WAIT FOR FIX", sub: ""}};
      const g = guidePeg(target, p, bearing);
      if (this.auto && g.on && this.stillFor(10)) this.markPeg(now);
      let say;
      if (g.on) say = "On the spot. Put the peg in";
      else if (g.ahead != null && g.dist < 5) say = metres(g.ahead) + (g.ahead >= 0 ? " ahead, " : " back, ") + metres(g.right) + (g.right >= 0 ? " right" : " left");
      else say = metres(g.dist) + " to go";
      const cue = g.on ? {state: "peg-here", text: "PEG HERE", sub: "stop and put the peg in"}
        : {state: "peg", text: "PEG in " + metres(g.dist), sub: open.length + " to go in this step"};
      return {mode: "peg", paint: false, target, toTarget: [g.dx, g.dy], dist: g.dist, ahead: g.ahead, right: g.right,
              onTarget: g.on, left: open.length, say, cue};
    }

    lineScreen(step, p, bearing, now, g) {
      const start = [g.a[0] - g.ux * RUNUP, g.a[1] - g.uy * RUNUP];
      const info = {mode: "line", from: g.a, to: g.b, len: g.len, dir: [g.ux, g.uy], runs: g.runs, start};
      if (!p) {
        // fix lost while marking: the person stops a little way on, maybe past paint that never went
        // down (mid-dash, or just before one). Remember the last good place to come back to.
        const wasPainting = this.painting;
        if (this.phase === "mark" && this.resumeAt == null && this.peak != null) this.resumeAt = wasPainting ? this.paintAlong : this.peak;
        this.painting = false;
        // keep saying LIFT NOW for the whole outage if the wheel was down, or had just been asked to go
        // down (PUT DOWN NOW shows a little before the paint starts), when it started
        if (wasPainting || this.wheelAsked) this.liftNeeded = true;
        this.wheelAsked = false;
        const cue = this.liftNeeded ? {state: "no-fix", text: "LIFT NOW", sub: "no RTK fix"} : {state: "no-fix", text: "WAIT FOR FIX", sub: "front up"};
        return Object.assign(info, {phase: this.phase, paint: false, cue, say: "Wait for RTK fix"});
      }
      this.liftNeeded = false;
      this.wheelAsked = false;
      let l = guideLine(g, p, bearing);
      if (this.resumeAt != null) {
        if (this.phase === "mark") {
          // back up only if planned paint was passed while the fix was out, and only to just before it.
          // This comes before the "line done" check, so a tail missed at the end is still painted.
          const missed = g.runs.find(r => Math.min(r[1], l.along) - Math.max(r[0], this.resumeAt) > 0.05);
          if (missed && l.along > this.resumeAt + 0.05) { this.phase = "back"; this.resumeAt = Math.max(this.resumeAt, missed[0] - 0.5); }
        }
        if (this.phase === "back") {
          // stepping backwards flips the walking direction: keep left and right as faced along the line
          l = guideLine(g, p, null);
          const back = l.along - this.resumeAt;
          if (back > 0.02) return Object.assign(info, {phase: "back", paint: false, along: l.along, off: l.off, offLine: l.offLine,
            back, say: "Back up " + metres(back) + " to where the paint stopped",
            cue: {state: "back", text: "BACK UP " + metres(back), sub: "front up, to where the paint stopped"}});
          this.phase = "mark";
          this.peak = l.along;
        }
        this.resumeAt = null;
      }
      if (this.phase === "approach") {
        const toStart = guidePeg(start, p, bearing);
        // at the start point, or already on the line just before it and walking the right way: walk it
        const linedUp = Math.abs(l.offLine) < 0.05 && l.along > -RUNUP - 0.5 && l.along < 0 && bearing != null && !l.reversed;
        if (toStart.dist < 0.1 || linedUp) this.phase = "mark";
        else return Object.assign(info, {phase: "approach", paint: false, target: start, toTarget: [toStart.dx, toStart.dy],
          dist: toStart.dist, along: l.along, say: "Go to the start: " + metres(toStart.dist),
          cue: {state: "go", text: "GO TO START", sub: metres(toStart.dist) + " to go, front up"}});
      }
      if (l.complete) {
        this.painting = false;
        if (this.auto) this.next();
        return Object.assign(info, {phase: "mark", paint: false, along: l.along, off: l.off, complete: true, say: "Line done",
          cue: {state: "done", text: "LINE DONE", sub: "front up"}});
      }
      // lifting the front tips the machine back, so the antenna jumps back a few cm: a small backward
      // jump must not turn the paint back on (that would flicker). Only a real step back counts.
      if (this.peak == null || l.along > this.peak) this.peak = l.along;
      if (l.along > this.peak - TIP_SLACK && l.along < this.peak) {
        const w = paintWindow(g, this.peak);
        l = Object.assign({}, l, {along: this.peak, inside: w.inside, run: w.run, nextChange: !l.reversed && l.near ? w.nextChange : null});
      }
      const paint = l.inside && l.near;
      const cue = wheelCue(l, this.reader.speed);
      this.painting = paint;
      this.wheelAsked = WHEEL_DOWN.includes(cue.state);   // the wheel may be on the grass, painting or not
      if (paint) { this.paintAlong = l.along; this.trail.push([p[0], p[1], this.index]); }
      if (this.trail.length > 20000) this.trail.splice(0, 5000);
      let say = !l.near ? "Too far off: " + (l.off > 0 ? "go left " : "go right ") + cm(l.off)
        : Math.abs(l.off) <= ON_LINE ? "On line" : (l.off > 0 ? "Steer left " : "Steer right ") + cm(l.off);
      return Object.assign(info, {phase: "mark", paint, along: l.along, off: l.off, offLine: l.offLine, reversed: l.reversed,
        nextChange: l.nextChange, run: l.run, say, cue});
    }
  }

  /* the planned peg (setup pegs and every peg step) nearest pitch point p, and the offset to it */
  function nearestPeg(steps, setup, p) {
    let best = null;
    const pts = setup.map(s => [s.name, s.pt]);
    for (const st of steps) for (const q of st.pts || []) pts.push(q);
    for (const [name, pt] of pts) {
      const d = Math.hypot(pt[0] - p[0], pt[1] - p[1]);
      if (!best || d < best.dist) best = {name, pt, dist: d, dx: p[0] - pt[0], dy: p[1] - pt[1]};
    }
    return best;
  }

  function avg(r, k) { return r.reduce((s, p) => s + p[k], 0) / r.length; }
  function nearest(open, pts, p) {
    let best = open[0], bd = Infinity;
    for (const i of open) { const t = pts[i][1], d = Math.hypot(t[0] - p[0], t[1] - p[1]); if (d < bd) { bd = d; best = i; } }
    return best;
  }

  return {RTK_FIXED, STALE_MS, SETUP_TOL, PAINT_GATE, ON_LINE, ON_PEG, RUNUP, LINE_DONE, CUE_LEAD_S, TIP_SLACK, HEADING_SPEED,
          WHEEL_DOWN, toLocal, offsetLL, offsetVector, solveOffset, checksumOk, NmeaReader, makeFrame, placeFrame, placementOf, movePlacement, rotatePlacement, nearestPeg, lineGeom, paintWindow, guideLine, wheelCue, guidePeg, Session};
});
