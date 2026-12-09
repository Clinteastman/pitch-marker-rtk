/* Pitch marking guidance: the logic between the rover's NMEA and the screen.

   No browser needed, so it is tested in Node (sim/tests/js/) and the headless
   run (python -m pmsim mark) drives it the same way the page does.

     reader   NMEA text in, latest GGA position and RMC course out
     frame    two setup pegs tie pitch metres to latitude and longitude
     guide    for one job step: how far off the line, paint on or off, where the next peg is
     Session  all of it together: feed(text), record(), next(), screen()

   Pitch metres follow Ian's app: x across from the left touchline, y up the
   pitch from the first try line. Bearings are degrees clockwise from +y.

   Works in a browser (window.PitchGuidance) and in Node (require). */
(function (root, factory) {
  if (typeof module === "object" && module.exports) module.exports = factory();
  else root.PitchGuidance = factory();
})(typeof self !== "undefined" ? self : this, function () {
  "use strict";

  const RTK_FIXED = 4;
  const STALE_MS = 500;        // no GGA for this long: treat the position as lost, paint off
  const SETUP_TOL = 0.05;      // warn if the setup pegs are further apart or closer than this, metres
  const PAINT_GATE = 0.10;     // paint off if more than this far off the line, metres
  const ON_LINE = 0.02;        // "On line" within this, metres
  const ON_PEG = 0.02;         // "On the spot" within this, metres
  const RUNUP = 1.0;           // start walking this far before the line starts, metres
  const LINE_DONE = 0.2;       // the line is finished once this far past its end, metres
  const RECORD_SAMPLES = 20;   // average this many fixed positions (2 s) to record a setup peg
  const RECORD_SPREAD = 0.03;  // and refuse if they wander more than this, metres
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

  /* ---- NMEA: join chunks, split on new lines, check checksums ---- */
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
      bearing(courseDeg) { return ((courseDeg - headingDeg) % 360 + 360) % 360; },
    };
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

  /* p: position in pitch metres. bearing: way the person walks (pitch degrees) or null. */
  function guideLine(g, p, bearing) {
    const dx = p[0] - g.a[0], dy = p[1] - g.a[1];
    const along = dx * g.ux + dy * g.uy;
    const offLine = dx * g.uy - dy * g.ux;   // + = right of the line looking from `from` to `to`
    const reversed = bearing != null && Math.cos((bearing - g.bearing) * D2R) < 0;
    const off = reversed ? -offLine : offLine;   // + = to the person's right
    const run = g.runs.findIndex(r => along >= r[0] && along <= r[1]);
    const inside = run >= 0;
    const near = Math.abs(offLine) <= PAINT_GATE;
    let nextChange = null;   // metres to walk until paint should go on or off
    if (!reversed && near) {
      if (inside) nextChange = g.runs[run][1] - along;
      else { const r = g.runs.find(r => r[0] > along); if (r) nextChange = r[0] - along; }
    }
    return {along, off, offLine, reversed, inside, run, near, nextChange, complete: along > g.len + LINE_DONE};
  }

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
      this.auto = !!opts.auto;                 // mark pegs and move on by itself (simulator runs)
      this.reader = new NmeaReader();
      this.recent = [];                        // recent fixed positions, for averaging and "standing still"
      this.reader.onFix = pos => {
        if (pos.q === RTK_FIXED) { this.recent.push(pos); if (this.recent.length > 40) this.recent.shift(); }
        else this.recent.length = 0;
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

    /* true if the last GGA is RTK fixed and fresh */
    fixed(now) { const p = this.reader.pos; return !!(p && p.q === RTK_FIXED && p.lat != null && now - p.t <= STALE_MS); }

    stillFor(n) {   // the last n fixed positions all within 2 cm of each other
      if (this.recent.length < n) return false;
      const r = this.recent.slice(-n), o = r[0];
      return r.every(p => { const l = toLocal(o, p); return Math.hypot(l[0], l[1]) < 0.02; });
    }

    /* record the setup peg the rover is stood on now */
    record(now) {
      if (this.frame) { this.recorded = []; this.frame = null; }   // start the setup again: back to setup mode
      if (!this.fixed(now)) return {ok: false, msg: "Wait for RTK fix"};
      const r = this.recent.slice(-RECORD_SAMPLES);
      if (r.length < RECORD_SAMPLES / 2) return {ok: false, msg: "Hold still on the peg"};
      const mean = {lat: avg(r, "lat"), lon: avg(r, "lon"), alt: avg(r, "alt")};
      const spread = Math.max(...r.map(p => { const l = toLocal(mean, p); return Math.hypot(l[0], l[1]); }));
      if (spread > RECORD_SPREAD) return {ok: false, msg: "Hold still on the peg"};
      this.recorded.push(mean);
      if (this.recorded.length === 2) {
        this.frame = makeFrame(this.recorded[0], this.recorded[1], this.setup[0].pt, this.setup[1].pt);
        this.frame.pegs = this.recorded.slice();
      }
      return {ok: true, msg: "Recorded " + this.setup[this.recorded.length - 1].name};
    }

    /* reuse a saved setup (same base, same pegs): {pegs:[p1, p2]} */
    useFrame(saved) {
      this.recorded = saved.pegs.slice(0, 2);
      this.frame = makeFrame(this.recorded[0], this.recorded[1], this.setup[0].pt, this.setup[1].pt);
      this.frame.pegs = this.recorded.slice();
    }
    resetSetup() { this.recorded = []; this.frame = null; }

    enterStep() { this.phase = "approach"; this.painting = false; this.paintAlong = null; this.resumeAt = null; }
    next() { if (this.index < this.steps.length - 1) { this.index++; this.enterStep(); } }
    prev() { if (this.index > 0) { this.index--; this.enterStep(); } }

    position(now) {
      if (!this.frame || !this.fixed(now)) return null;
      return this.frame.toPitch(this.reader.pos);
    }
    walkBearing(now) {
      const c = this.reader.course;
      return this.frame && c && now - c.t <= STALE_MS ? this.frame.bearing(c.deg) : null;
    }

    /* pegs in this step not yet marked, by index */
    openPoints(step) { return (step.pts || []).map((p, i) => i).filter(i => !this.marked[this.index + "." + i]); }

    /* mark the nearest open peg of a peg step here */
    markPeg(now) {
      const step = this.steps[this.index], p = this.position(now);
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
          say: ok ? "Stand on peg " + s.name + " and press Record" : "Wait for RTK fix"});
      }
      const p = this.position(now), bearing = this.walkBearing(now);
      Object.assign(base, {pos: p, bearing, setupDiff: this.frame.diff, setupOk: this.frame.ok});
      if (step.kind === "line") return Object.assign(base, this.lineScreen(step, p, bearing, now));
      if (step.kind === "peg" && step.pts && step.pts.length) return Object.assign(base, this.pegScreen(step, p, bearing, now));
      if (step.kind === "done") return Object.assign(base, {mode: "done", paint: false, say: "Pitch finished"});
      return Object.assign(base, {mode: "info", paint: false, say: step.text});
    }

    pegScreen(step, p, bearing, now) {
      const open = this.openPoints(step);
      if (!open.length) {
        if (this.auto) { this.next(); return {mode: "peg", paint: false, complete: true, say: "Pegs done"}; }
        return {mode: "peg", paint: false, complete: true, say: "All pegs in. Press Next"};
      }
      // with no position, keep pointing at the first open peg rather than guessing
      const i = p ? nearest(open, step.pts, p) : open[0];
      const target = step.pts[i][1];
      if (!p) return {mode: "peg", paint: false, target, left: open.length, say: "Wait for RTK fix"};
      const g = guidePeg(target, p, bearing);
      if (this.auto && g.on && this.stillFor(10)) this.markPeg(now);
      let say;
      if (g.on) say = "On the spot. Put the peg in";
      else if (g.ahead != null && g.dist < 5) say = metres(g.ahead) + (g.ahead >= 0 ? " ahead, " : " back, ") + metres(g.right) + (g.right >= 0 ? " right" : " left");
      else say = metres(g.dist) + " to go";
      return {mode: "peg", paint: false, target, toTarget: [g.dx, g.dy], dist: g.dist, ahead: g.ahead, right: g.right,
              onTarget: g.on, left: open.length, say};
    }

    lineScreen(step, p, bearing, now) {
      const g = lineGeom(step);
      const start = [g.a[0] - g.ux * RUNUP, g.a[1] - g.uy * RUNUP];
      const info = {mode: "line", from: g.a, to: g.b, len: g.len, dir: [g.ux, g.uy], runs: g.runs, start};
      if (!p) {
        // fix lost mid-paint: the person stops a little way on, so send them back to where paint stopped
        if (this.painting) { this.resumeAt = this.paintAlong; this.painting = false; }
        return Object.assign(info, {phase: this.phase, paint: false, say: "Wait for RTK fix"});
      }
      let l = guideLine(g, p, bearing);
      if (this.resumeAt != null) {
        if (this.phase === "mark" && l.along > this.resumeAt + 0.05 && !l.complete) this.phase = "back";
        if (this.phase === "back") {
          // stepping backwards flips the walking direction: keep left and right as faced along the line
          l = guideLine(g, p, null);
          const back = l.along - this.resumeAt;
          if (back > 0.02) return Object.assign(info, {phase: "back", paint: false, along: l.along, off: l.off, offLine: l.offLine,
            back, say: "Back up " + metres(back) + " to where the paint stopped"});
          this.phase = "mark";
        }
        this.resumeAt = null;
      }
      if (this.phase === "approach") {
        const toStart = guidePeg(start, p, bearing);
        // at the start point, or already on the line just before it and walking the right way: walk it
        const linedUp = Math.abs(l.offLine) < 0.05 && l.along > -RUNUP - 0.5 && l.along < 0 && bearing != null && !l.reversed;
        if (toStart.dist < 0.1 || linedUp) this.phase = "mark";
        else return Object.assign(info, {phase: "approach", paint: false, target: start, toTarget: [toStart.dx, toStart.dy],
          dist: toStart.dist, along: l.along, say: "Go to the start: " + metres(toStart.dist)});
      }
      if (l.complete) {
        this.painting = false;
        if (this.auto) this.next();
        return Object.assign(info, {phase: "mark", paint: false, along: l.along, off: l.off, complete: true, say: "Line done"});
      }
      const paint = l.inside && l.near;
      this.painting = paint;
      if (paint) { this.paintAlong = l.along; this.trail.push([p[0], p[1], this.index]); }
      if (this.trail.length > 20000) this.trail.splice(0, 5000);
      let say = !l.near ? "Too far off: " + (l.off > 0 ? "go left " : "go right ") + cm(l.off)
        : Math.abs(l.off) <= ON_LINE ? "On line" : (l.off > 0 ? "Steer left " : "Steer right ") + cm(l.off);
      return Object.assign(info, {phase: "mark", paint, along: l.along, off: l.off, offLine: l.offLine, reversed: l.reversed,
        nextChange: l.nextChange, run: l.run, say});
    }
  }

  function avg(r, k) { return r.reduce((s, p) => s + p[k], 0) / r.length; }
  function nearest(open, pts, p) {
    let best = open[0], bd = Infinity;
    for (const i of open) { const t = pts[i][1], d = Math.hypot(t[0] - p[0], t[1] - p[1]); if (d < bd) { bd = d; best = i; } }
    return best;
  }

  return {RTK_FIXED, STALE_MS, SETUP_TOL, PAINT_GATE, ON_LINE, ON_PEG, RUNUP, LINE_DONE,
          toLocal, checksumOk, NmeaReader, makeFrame, lineGeom, guideLine, guidePeg, Session};
});
