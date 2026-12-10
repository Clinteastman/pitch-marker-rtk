/* Unit tests for web/guidance.js and web/pitch-layout.js. No browser.
   Run: node --test tests/js/   (pytest runs it too, in test_guidance_js.py) */
"use strict";
const test = require("node:test");
const assert = require("node:assert/strict");
const path = require("path");
const G = require(path.join(__dirname, "..", "..", "web", "guidance.js"));
const L = require(path.join(__dirname, "..", "..", "web", "pitch-layout.js"));

/* ---- helpers: a flat-earth stand-in for the receiver, and NMEA to feed the session ---- */
const O = {lat: 52, lon: -2, alt: 50};
function latlon(e, n) {   // inverse of toLocal at O, to well under a mm over a pitch
  const one = G.toLocal(O, {lat: O.lat + 1e-4, lon: O.lon + 1e-4});
  return {lat: O.lat + n / one[1] * 1e-4, lon: O.lon + e / one[0] * 1e-4};
}
function cs(body) { let x = 0; for (const c of body) x ^= c.charCodeAt(0); return x.toString(16).toUpperCase().padStart(2, "0"); }
function dm(v, digits) { const a = Math.abs(v), d = Math.floor(a), m = (a - d) * 60; return String(d).padStart(digits, "0") + m.toFixed(7).padStart(10, "0"); }
function gga(p, q) {
  const body = q ? `GNGGA,100000.00,${dm(p.lat, 2)},N,${dm(p.lon, 3)},${p.lon < 0 ? "W" : "E"},${q},28,0.6,50.00,M,48.50,M,1.0,0000`
                 : "GNGGA,100000.00,,,,,0,00,99.9,,M,,M,,";
  return `$${body}*${cs(body)}\r\n`;
}
function rmc(courseDeg, ms) {
  const body = `GNRMC,100000.00,A,5200.0000000,N,00200.0000000,W,${(ms * 1.943844).toFixed(2)},${courseDeg.toFixed(1)},091226,,,R,V`;
  return `$${body}*${cs(body)}\r\n`;
}
/* pitch faces compass bearing h: pitch (x, y) to east/north, as sim/pmsim/geo.py rotate() */
function enOf(x, y, h) { const r = h * Math.PI / 180; return [x * Math.cos(r) + y * Math.sin(r), -x * Math.sin(r) + y * Math.cos(r)]; }
function at(x, y, h) { const [e, n] = enOf(x, y, h); return latlon(e, n); }

function setUp(session, h, now, wid = 70) {
  let t = now;
  for (const [x, y] of [[0, 0], [wid, 0]]) {
    for (let i = 0; i < 20; i++) { session.feed(gga(at(x, y, h), 4), t); t += 100; }
    const r = session.record(t - 100);
    assert.equal(r.ok, true, r.msg);
  }
  return t;
}
/* the same with the paint wheel `off` m ahead of the antenna: push it onto each peg along the pitch x axis */
function setUpPushed(session, h, now, off, wid = 70) {
  let t = now;
  for (const [x, y] of [[0, 0], [wid, 0]]) {
    for (let d = 2; d > 0; d -= 0.1) { session.feed(gga(at(x - off - d, y, h), 4), t); t += 100; }
    for (let i = 0; i < 20; i++) { session.feed(gga(at(x - off, y, h), 4), t); t += 100; }
    const r = session.record(t - 100);
    assert.equal(r.ok, true, r.msg);
  }
  return t;
}

/* ---- the layout ---- */
test("layout has Ian's step shape and every line on the pitch", () => {
  const steps = L.rugbyUnion();
  const lines = steps.filter(s => s.kind === "line");
  assert.equal(lines.length, 18);
  assert.equal(steps.at(-1).kind, "done");
  for (const s of steps) {
    assert.ok(["peg", "line", "done"].includes(s.kind));
    assert.equal(typeof s.title, "string");
    if (s.kind === "peg") assert.ok(Array.isArray(s.pts));
  }
  for (const s of lines) {
    for (const p of [s.from, s.to]) assert.ok(p[0] >= 0 && p[0] <= 70 && p[1] >= -10 && p[1] <= 110);
    const g = G.lineGeom(s);
    for (const [a, b] of g.runs) assert.ok(a >= 0 && b <= g.len + 1e-9 && b > a);
  }
  const five = steps.find(s => s.title === "Near 5 m line");
  assert.deepEqual(five.dashes[0], [2.5, 7.5]);
  assert.equal(steps.filter(s => s.along).length, 4);
});

test("layout follows the entered size", () => {
  const steps = L.rugbyUnion({len: 94, wid: 68, goal: 8});
  const right = steps.find(s => s.title === "Right touchline");
  assert.deepEqual(right.from, [68, 102]);
  assert.deepEqual(L.defaultSetup({wid: 68})[1].pt, [68, 0]);
});

/* ---- maths ---- */
test("frame: two pegs give pitch metres at any heading", () => {
  for (const h of [0, 37, 90, 200, 333]) {
    const f = G.makeFrame(at(0, 0, h), at(70, 0, h), [0, 0], [70, 0]);
    assert.ok(Math.abs(f.diff) < 1e-3 && f.ok);
    assert.ok(Math.abs(((f.headingDeg - h) % 360 + 540) % 360 - 180) < 1e-3, `heading ${f.headingDeg} vs ${h}`);
    for (const [x, y] of [[35, 50], [70, 110], [0, -10], [5, 95]]) {
      const p = f.toPitch(at(x, y, h));
      assert.ok(Math.hypot(p[0] - x, p[1] - y) < 0.002, `${x},${y} at ${h}: ${p}`);
    }
  }
});

test("frame: pegs a few cm out of place give a warning", () => {
  const f = G.makeFrame(at(0, 0, 10), at(70.08, 0, 10), [0, 0], [70, 0]);
  assert.equal(f.ok, false);
  assert.ok(Math.abs(f.diff - 0.08) < 1e-3);
  const g = G.makeFrame(at(0, 0, 10), at(70.03, 0, 10), [0, 0], [70, 0]);
  assert.equal(g.ok, true);
});

test("frame: walking course turns into a pitch bearing", () => {
  const f = G.makeFrame(at(0, 0, 37), at(70, 0, 37), [0, 0], [70, 0]);
  assert.ok(Math.abs(f.bearing(37) - 0) < 1e-3);           // up the pitch
  assert.ok(Math.abs(f.bearing(127) - 90) < 1e-3);         // across, left to right
});

/* ---- guidance for one line ---- */
const UP = {kind: "line", from: [0, 0], to: [0, 10]};
test("line: left and right follow the way the person walks", () => {
  const g = G.lineGeom(UP);
  const a = G.guideLine(g, [0.05, 4], 0);      // right of the line walking up it
  assert.ok(a.off > 0.049 && !a.reversed);
  const b = G.guideLine(g, [0.05, 4], 180);    // same spot walking down: that is their left
  assert.ok(b.off < -0.049 && b.reversed);
  const c = G.guideLine(g, [-0.05, 4], null);  // no course yet: take the line's direction
  assert.ok(c.off < -0.049);
});

test("line: along, paint window and countdown for dashes both ways", () => {
  const cross = {kind: "line", from: [0, 5], to: [70, 5], dashes: [[2.5, 7.5], [12.5, 17.5]]};
  const g = G.lineGeom(cross);
  assert.deepEqual(g.runs, [[2.5, 7.5], [12.5, 17.5]]);
  let l = G.guideLine(g, [1, 5.02], 90);
  assert.equal(l.inside, false);
  assert.ok(Math.abs(l.nextChange - 1.5) < 1e-9);
  l = G.guideLine(g, [3, 5], 90);
  assert.ok(l.inside && Math.abs(l.nextChange - 4.5) < 1e-9);
  // the same dashes on a line walked right to left come out as distances from its own start
  const back = G.lineGeom({kind: "line", from: [70, 5], to: [0, 5], dashes: [[2.5, 7.5], [12.5, 17.5]]});
  assert.deepEqual(back.runs.map(r => r.map(v => +v.toFixed(6))), [[52.5, 57.5], [62.5, 67.5]]);
  // dashes up the pitch read as y
  const upd = G.lineGeom({kind: "line", from: [5, 0], to: [5, 100], dashes: [[5, 10]], along: true});
  assert.deepEqual(upd.runs, [[5, 10]]);
  assert.equal(G.guideLine(g, [3, 5.2], 90).near, false);   // 20 cm off: paint gate shuts
});

test("peg: distance and direction in the person's frame", () => {
  const p = G.guidePeg([1, 2], [0, 0], 0);
  assert.ok(Math.abs(p.ahead - 2) < 1e-9 && Math.abs(p.right - 1) < 1e-9);
  const q = G.guidePeg([1, 2], [0, 0], 90);   // facing +x: target is 1 m ahead, 2 m to the left
  assert.ok(Math.abs(q.ahead - 1) < 1e-9 && Math.abs(q.right + 2) < 1e-9);
  assert.equal(G.guidePeg([0, 0.01], [0, 0], null).on, true);
});

/* ---- NMEA ---- */
test("reader joins chunks and drops bad checksums", () => {
  const r = new G.NmeaReader();
  const s = gga(latlon(1, 2), 4);
  r.feed(s.slice(0, 20), 0);
  assert.equal(r.pos, null);
  r.feed(s.slice(20), 0);
  assert.equal(r.pos.q, 4);
  r.feed(s.replace("*", "0*"), 100);     // corrupted
  assert.equal(r.bad, 1);
  r.feed(rmc(45, 1.2), 100);
  assert.equal(r.course.deg, 45);
  r.feed(rmc(45, 0.05), 200);            // standing still: no course
  assert.equal(r.course, null);
});

/* ---- the session ---- */
function session() { return new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup()}); }

test("setup: needs an RTK fix and a steady rover", () => {
  const s = session();
  s.feed(gga(at(0, 0, 0), 5), 0);
  assert.equal(s.record(0).ok, false);                  // float
  s.feed(gga(at(0, 0, 0), 4), 100);
  assert.match(s.record(100).msg, /Hold still/);        // one sample is not enough
  let t = 200;
  for (let i = 0; i < 20; i++) { s.feed(gga(at(i * 0.01, 0, 0), 4), t); t += 100; }   // walking
  assert.match(s.record(t).msg, /Hold still/);
  assert.equal(s.screen(t).mode, "setup");
});

test("setup: two pegs, then live position in pitch metres", () => {
  const s = session();
  let t = setUp(s, 37, 0);
  assert.ok(s.frame.ok && Math.abs(s.frame.diff) < 1e-3);
  s.feed(gga(at(12, 34, 37), 4), t);
  const sc = s.screen(t);
  assert.ok(Math.hypot(sc.pos[0] - 12, sc.pos[1] - 34) < 0.002);
  assert.equal(sc.mode, "peg");
});

test("setup: Record again starts the setup over", () => {
  const s = session();
  let t = setUp(s, 0, 0);
  for (let i = 0; i < 20; i++) { s.feed(gga(at(0, 0, 0), 4), t); t += 100; }
  assert.equal(s.record(t - 100).ok, true);
  assert.equal(s.frame, null);
  assert.equal(s.screen(t - 100).setupName, "C");
});

test("setup: warns when the pegs do not match the width", () => {
  const s = new G.Session({steps: L.rugbyUnion({wid: 69.9}), setup: L.defaultSetup({wid: 69.9})});
  setUp(s, 0, 0, 70);   // stood on pegs 70 m apart, plan says 69.9
  assert.equal(s.frame.ok, false);
  assert.ok(Math.abs(s.frame.diff - 0.1) < 1e-3);
  assert.equal(s.screen(10000).setupOk, false);
});

function toLine(s, title) { while (s.steps[s.index].title !== title) s.next(); }

test("paint only on an RTK fix, and only while fresh", () => {
  const s = session();
  let t = setUp(s, 0, 0);
  toLine(s, "Left touchline");
  const walk = (y, q) => { s.feed(rmc(0, 1.1) + gga(at(0, y, 0), q), t); const sc = s.screen(t); t += 100; return sc; };
  for (let y = -11.2; y < -10.5; y += 0.1) walk(y, 4);
  let sc = walk(5, 4);
  assert.equal(sc.phase, "mark");
  assert.equal(sc.paint, true);
  assert.equal(walk(5.1, 5).paint, false);              // float: paint off at once
  assert.equal(walk(5.2, 1).paint, false);              // GPS only
  assert.equal(walk(5.3, 0).paint, false);              // no fix
  sc = walk(5.4, 4);                                    // back to fixed, but it walked past the paint
  assert.equal(sc.phase, "back");
  assert.equal(sc.paint, false);
  assert.match(sc.say, /Back up 40 cm/);
  sc = walk(5.0, 4);
  assert.equal(sc.paint, true);                         // back where the paint stopped
  // stale: no new GGA for 0.6 s
  assert.equal(s.screen(t + 500).paint, false);
  assert.equal(s.screen(t + 500).ok, false);
});

test("a line walked past its end is done, and auto moves on", () => {
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), auto: true});
  let t = setUp(s, 0, 0);
  toLine(s, "Centre mark");
  const i = s.index;
  for (let y = 48.75; y < 50.6; y += 0.1) { s.feed(rmc(0, 1.1) + gga(at(35, y, 0), 4), t); s.screen(t); t += 100; }
  assert.equal(s.index, i + 1);
  assert.equal(s.screen(t).mode, "done");
});

test("pegs: auto marks the nearest peg once the rover stands on it", () => {
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), auto: true});
  let t = setUp(s, 0, 0);
  toLine(s, "Dead-ball pegs, near end");
  for (let i = 0; i < 12; i++) { s.feed(gga(at(70.01, -10, 0), 4), t); s.screen(t); t += 100; }
  assert.ok(s.marked[s.index + ".1"]);                  // F, the nearer one
  const sc = s.screen(t);
  assert.deepEqual(sc.target, [0, -10]);
  assert.ok(Math.abs(sc.dist - 70.01) < 0.01);
});

/* ---- the wheel cue, tipping, fix loss near dashes, heading and the wheel offset ---- */
function onLine(title, opts) {
  const s = new G.Session(Object.assign({steps: L.rugbyUnion(), setup: L.defaultSetup()}, opts || {}));
  const t = opts && opts.wheelOffset ? setUpPushed(s, 0, 0, opts.wheelOffset) : setUp(s, 0, 0);
  toLine(s, title);
  return {s, t};
}
/* walk along the Near 5 m line (y = 5, x from 0 to 70, dashes from 2.5 m) at 1.1 m/s */
function walker5(s, t0) {
  let t = t0;
  return (x, q = 4, y = 5) => { s.feed(rmc(90, 1.1) + gga(at(x, y, 0), q), t); const sc = s.screen(t); t += 100; return sc; };
}

test("cue: PUT DOWN in, PUT DOWN NOW, PAINTING, LIFT FRONT in, LIFT NOW", () => {
  const {s, t} = onLine("Near 5 m line");
  const w = walker5(s, t);
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  assert.equal(w(1.0).cue.text, "PUT DOWN in 1.5 m");
  assert.equal(w(2.2).cue.state, "down-now");            // 0.3 m to go at 1.1 m/s: inside the 0.44 m lead
  assert.equal(w(3.0).cue.text, "PAINTING");
  assert.match(w(5.5).cue.text, /^LIFT FRONT in 2(\.0)? m$/);
  assert.equal(w(7.2).cue.text, "LIFT NOW");
  const after = w(7.8);
  assert.equal(after.cue.state, "down-soon");
  assert.ok(G.WHEEL_DOWN.includes("painting") && !G.WHEEL_DOWN.includes("down-soon"));
});

test("tipping back a few cm when the front lifts does not flicker the paint on", () => {
  const {s, t} = onLine("Near 5 m line");
  const w = walker5(s, t);
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  for (let x = 3; x < 7.55; x += 0.1) w(x);
  let sc = w(7.6);                                        // just past the dash end
  assert.equal(sc.paint, false);
  sc = w(7.54, 4, 5.02);                                  // antenna jumps back 6 cm and 2 cm sideways
  assert.equal(sc.paint, false);
  assert.notEqual(sc.cue.state, "painting");
  sc = w(7.2);                                            // a real step back of 40 cm does count
  assert.equal(sc.paint, true);
});

test("fix lost just before a dash: back up to before it, not skip its start (Codex P2)", () => {
  const {s, t} = onLine("Near 5 m line");
  const w = walker5(s, t);
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  for (let x = 0; x < 2.15; x += 0.1) w(x);               // up to 2.1 m, paint not yet due
  w(2.3, 5); w(2.5, 0);                                   // fix out while rolling into the dash
  const sc = w(2.9);                                      // back at 2.9 m: 40 cm of the dash went unpainted
  assert.equal(sc.phase, "back");
  assert.equal(sc.paint, false);
  assert.ok(Math.abs(sc.back - 0.8) < 0.02, sc.back);      // back to the last good place, 2.1 m, from 2.9 m
});

test("fix lost near the end: the tail is painted before Line done (Codex P2)", () => {
  const {s, t} = onLine("Near try line", {auto: true});   // solid, 0 to 70 m
  const i = s.index;
  let tt = t;
  const w = x => { s.feed(rmc(90, 1.1) + gga(at(x, 0, 0), 4), tt); const sc = s.screen(tt); tt += 100; return sc; };
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  for (let x = 68; x < 69.85; x += 0.1) w(x);
  s.feed(gga(at(69.9, 0, 0), 0), tt); s.screen(tt); tt += 100;
  const sc = w(70.4);                                     // past the end before the fix came back
  assert.equal(s.index, i);                               // not moved on
  assert.equal(sc.phase, "back");
});

test("fix lost while painting: LIFT NOW stays up for the whole outage (Codex P2)", () => {
  const {s, t} = onLine("Near 5 m line");
  const w = walker5(s, t);
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  for (let x = 3; x < 4.05; x += 0.1) w(x);
  assert.equal(w(4.1).cue.state, "painting");
  for (let i = 0; i < 5; i++) {                           // half a second with no fix
    const sc = w(4.2, 0);
    assert.equal(sc.cue.text, "LIFT NOW");
    assert.equal(sc.paint, false);
  }
  // the link itself dropping looks the same to the guidance: no position at all
  s.reader.pos = null;
  assert.equal(s.screen(t + 10000).cue.text, "LIFT NOW");
  assert.notEqual(w(4.3).cue.text, "LIFT NOW");           // fix back: guidance again
});

test("fix lost in a gap between dashes, nothing missed: carry on, no back up", () => {
  const {s, t} = onLine("Near 5 m line");
  const w = walker5(s, t);
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  for (let x = 8; x < 9.05; x += 0.1) w(x);
  w(9.2, 0);
  const sc = w(9.6);
  assert.equal(sc.phase, "mark");
  assert.equal(sc.cue.state, "down-soon");
});

test("heading from travel, held when stopped, no compass", () => {
  const s = session();
  let t = setUp(s, 30, 0);
  s.feed(rmc(30 + 90, 1.0) + gga(at(10, 10, 30), 4), t);     // moving across the pitch
  assert.ok(Math.abs(s.screen(t).heading - 90) < 0.01);
  t += 100;
  s.feed(rmc(30 + 200, 0.1) + gga(at(10, 10, 30), 4), t);    // stopped: course is noise
  assert.ok(Math.abs(s.screen(t).heading - 90) < 0.01);
  // no RMC at all: heading from successive fixes
  const r = session();
  let u = setUp(r, 0, 0);
  for (let y = 10; y < 12; y += 0.2) { r.feed(gga(at(5, y, 0), 4), u); r.screen(u); u += 100; }
  assert.ok(Math.abs(r.screen(u).heading) < 1);
});

test("wheel offset moves the paint point ahead of the antenna", () => {
  const {s, t} = onLine("Near try line", {wheelOffset: 0.4});
  let tt = t;
  s.feed(rmc(90, 1.1) + gga(at(-1, 0, 0), 4), tt);
  const sc = s.screen(tt);                                 // marking a line: faces along it
  assert.equal(sc.phase, "mark");
  assert.ok(Math.abs(sc.pos[0] - -0.6) < 0.002 && Math.abs(sc.pos[1]) < 0.002);
  assert.ok(Math.abs(sc.antennaPos[0] - -1) < 0.002);
});

test("wheel offset at setup: the wheel is on the peg, so the pegs are recorded ahead of the antenna", () => {
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelOffset: 0.3});
  // standing still from the start: no direction yet, so the offset has nowhere to go
  let t = 0;
  for (let i = 0; i < 20; i++) { s.feed(gga(at(-0.3, 0, 37), 4), t); t += 100; }
  assert.match(s.record(t - 100).msg, /Push the wheel onto the peg/);
  t = setUpPushed(s, 37, t, 0.3);
  assert.ok(s.frame.ok && Math.abs(s.frame.diff) < 0.003, "pegs " + s.frame.diff);
  s.feed(gga(at(12, 34, 37), 4), t);
  assert.ok(Math.hypot(s.screen(t).antennaPos[0] - 12, s.screen(t).antennaPos[1] - 34) < 0.005);
});

/* ---- placing the pitch by hand (on a map) ---- */
const near = (a, b, tol) => Math.hypot(a[0] - b[0], a[1] - b[1]) < tol;

test("place: a placed pitch is the same frame as pegs on the same spot", () => {
  for (const h of [0, 37, 123.4, 271]) {
    const pegs = session();
    setUp(pegs, h, 0);                                     // pegs at pitch (0,0) and (70,0), pitch facing h
    const placed = G.placeFrame({origin: {lat: O.lat, lon: O.lon, alt: 50}, heading: h});
    for (const q of [[0, 0], [70, 0], [35, 50], [-3, 110], [70, 100]]) {
      assert.ok(near(placed.toPitch(at(q[0], q[1], h)), q, 0.002), "heading " + h + " point " + q);
      assert.ok(near(placed.toPitch(placed.toLL(q)), q, 1e-6));
    }
    // a peg setup turned into a placement gives back the same pitch
    const again = G.placeFrame(G.placementOf(pegs.frame));
    assert.ok(near(again.toPitch(at(35, 50, h)), pegs.frame.toPitch(at(35, 50, h)), 1e-4));
    assert.ok(Math.abs(again.headingDeg - pegs.frame.headingDeg) < 1e-9);
  }
});

test("place: nudge in cm along the pitch, and turn about a point that stays put", () => {
  const pl = {origin: {lat: O.lat, lon: O.lon, alt: 50}, heading: 37};
  const f0 = G.placeFrame(pl);
  const spot = f0.toLL([10, 20]);                         // a fixed spot on the grass
  const moved = G.placeFrame(G.movePlacement(pl, 0.03, -0.01));   // pitch 3 cm across, 1 cm back
  assert.ok(near(moved.toPitch(spot), [10 - 0.03, 20 + 0.01], 1e-4));
  const turned = G.rotatePlacement(pl, 0.5, [35, 50]);
  const f1 = G.placeFrame(turned);
  assert.ok(Math.abs(f1.headingDeg - 37.5) < 1e-9);
  assert.ok(near(f1.toPitch(f0.toLL([35, 50])), [35, 50], 0.001));   // the centre stays put
  // a far corner swings by about 69 m x 0.5 degrees = 60 cm
  const swing = Math.hypot(...[0, 1].map(k => f1.toPitch(f0.toLL([0, 0]))[k] - [0, 0][k]));
  assert.ok(Math.abs(swing - Math.hypot(35, 50) * 0.5 * Math.PI / 180) < 0.01, swing);
});

test("place: guidance runs from a placed pitch, saves, and snaps to a corner you stand on", () => {
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), auto: true});
  // placed 1.2 m out across and 0.4 m out up the pitch, from a satellite photo
  s.usePlacement(G.movePlacement({origin: {lat: O.lat, lon: O.lon, alt: 50}, heading: 0}, 1.2, 0.4));
  assert.ok(s.frame.ok);
  let t = 0;
  for (let i = 0; i < 5; i++) { s.feed(gga(at(0, 0, 0), 4), t); t += 100; }   // stood on the real corner A
  const sc = s.screen(t - 100);
  assert.equal(sc.mode, "peg");                          // straight into the job, no peg setup
  const n = s.nearestPoint(t - 100);
  assert.equal(n.name, "A");
  assert.ok(Math.abs(n.dist - Math.hypot(1.2, 0.4)) < 0.005, n.dist);
  const r = s.snapToNearest(t - 100);
  assert.ok(r.ok, r.msg);
  assert.ok(s.nearestPoint(t - 100).dist < 0.002);
  assert.ok(near(s.frame.toPitch(at(70, 100, 0)), [70, 100], 0.003));   // the far corner is right too
  // saved and used again next week
  const saved = JSON.parse(JSON.stringify({placed: s.placement()}));
  const s2 = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), frame: saved});
  assert.ok(near(s2.frame.toPitch(at(33, 44, 0)), [33, 44], 0.003));
  // too far from any planned peg: refuse rather than drag the pitch somewhere odd
  s.feed(gga(at(20, 30, 0), 4), t);
  assert.match(s.snapToNearest(t).msg, /No planned peg within 10 m/);
});

test("fix lost just after PUT DOWN NOW, before the paint starts: LIFT NOW, not WAIT (Codex P2)", () => {
  const {s, t} = onLine("Near 5 m line");
  const w = walker5(s, t);
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  for (let x = 1.0; x < 2.15; x += 0.1) w(x);
  const asked = w(2.2);
  assert.equal(asked.cue.state, "down-now");             // wheel asked down, paint not due till 2.5 m
  assert.equal(asked.paint, false);
  for (let i = 0; i < 4; i++) assert.equal(w(2.3, 0).cue.text, "LIFT NOW");   // the whole outage
  // fix lost while only PUT DOWN in 1.5 m was showing: the wheel is up, so WAIT is right
  const b = onLine("Near 5 m line"), wb = walker5(b.s, b.t);
  for (let x = -1.2; x < -0.95; x += 0.1) wb(x);
  assert.equal(wb(1.0).cue.state, "down-soon");
  assert.equal(wb(1.1, 0).cue.text, "WAIT FOR FIX");
});

test("placement check with a wheel offset uses the true course, in the pitch being placed (Codex P2)", () => {
  // the real pitch faces 90 (up the pitch is east); the phone's current setup thinks 0
  const truth = {origin: {lat: O.lat, lon: O.lon, alt: 50}, heading: 90};
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelOffset: 0.3});
  s.usePlacement({origin: truth.origin, heading: 0});
  // the candidate on the map is turned right but 1 m and 0.5 m out
  const cand = G.movePlacement(truth, 1.0, 0.5);
  // with no direction yet, an offset cannot be placed: refuse, do not ignore it
  let t = 0;
  for (let i = 0; i < 5; i++) { s.feed(gga(at(0.3, 0, 90), 4), t); t += 100; }
  assert.match(s.snapPlacement(cand, t - 100).msg, /which way the wheel is/);
  // push the machine along the pitch x axis (south here) onto real peg A: antenna ends 0.3 m short
  const r = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelOffset: 0.3});
  r.usePlacement({origin: truth.origin, heading: 0});
  t = 0;
  for (let d = 2; d > 0; d -= 0.1) { r.feed(gga(at(-0.3 - d, 0, 90), 4), t); r.screen(t); t += 100; }
  for (let i = 0; i < 5; i++) { r.feed(gga(at(-0.3, 0, 90), 4), t); r.screen(t); t += 100; }
  const c = r.checkPlacement(cand, t - 100);
  assert.ok(c.ok, c.msg);
  assert.equal(c.nearest.name, "A");
  assert.ok(Math.abs(c.nearest.dist - Math.hypot(1.0, 0.5)) < 0.005, c.nearest.dist);
  const snapped = r.snapPlacement(cand, t - 100);
  assert.ok(snapped.ok, snapped.msg);
  const f = G.placeFrame(snapped.placement);
  assert.ok(near(f.toPitch(at(0, 0, 90)), [0, 0], 0.003), JSON.stringify(f.toPitch(at(0, 0, 90))));
  assert.ok(near(f.toPitch(at(70, 100, 90)), [70, 100], 0.005));
});

/* every frame change must move what is kept in pitch metres into the new frame (Codex P2 on 6563379) */
function rmcStill(courseDeg) { return rmc(courseDeg, 0.0); }

test("new placement while stopped: heading and wheel follow the new frame (Codex P2)", () => {
  const O50 = {lat: O.lat, lon: O.lon, alt: 50};
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelOffset: 0.3});
  s.usePlacement({origin: O50, heading: 0});
  let t = 0;
  // walking east along pitch y = 10 to the antenna at (10, 10), then stopped, holding course east
  for (let x = 8; x <= 10.001; x += 0.1) { s.feed(rmc(90, 1.0) + gga(at(x, 10, 0), 4), t); s.screen(t); t += 100; }
  for (let i = 0; i < 5; i++) { s.feed(rmcStill(90) + gga(at(10, 10, 0), 4), t); s.screen(t); t += 100; }
  assert.ok(Math.abs(s.screen(t - 100).heading - 90) < 0.5);
  // the pitch turned 90 degrees in the editor and applied, machine still stopped
  const pl = G.rotatePlacement(s.placement(), 90, [35, 50]);
  s.usePlacement(pl);
  const f = G.placeFrame(pl), ant = f.toPitch(at(10, 10, 0)), h = f.bearing(90);
  assert.ok(Math.abs(s.heading - h) < 1e-6, s.heading + " vs " + h);   // worked out again at once
  for (let i = 0; i < 5; i++) { s.feed(rmcStill(90) + gga(at(10, 10, 0), 4), t); t += 100; }
  const sc = s.screen(t - 100);
  const want = [ant[0] + 0.3 * Math.sin(h * Math.PI / 180), ant[1] + 0.3 * Math.cos(h * Math.PI / 180)];
  assert.ok(near(sc.pos, want, 0.003), JSON.stringify(sc.pos) + " vs " + JSON.stringify(want));
});

test("every way the frame changes keeps the heading, the paint trail and the pegs in the right place", () => {
  const O50 = {lat: O.lat, lon: O.lon, alt: 50};
  // two-peg setup with an offset: the heading is known the moment the second peg goes in
  const a = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelOffset: 0.3});
  setUpPushed(a, 0, 0, 0.3);
  assert.ok(a.heading != null && Math.abs(a.heading - 90) < 1, a.heading);   // pushed along +x onto peg C
  // paint and a peg in pitch metres, then the pitch is snapped 1 m: both stay on the same grass
  const b = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), auto: true});
  b.usePlacement(G.movePlacement({origin: O50, heading: 0}, 1.0, 0));
  b.trail.push([5, 5, 3]);
  b.marked["0.0"] = {at: [2, 3], err: 0.01};
  const grassTrail = b.frame.toLL([5, 5]), grassPeg = b.frame.toLL([2, 3]);
  let t = 0;
  for (let i = 0; i < 5; i++) { b.feed(gga(at(0, 0, 0), 4), t); t += 100; }   // stood on real corner A
  assert.ok(b.snapToNearest(t - 100).ok);
  assert.ok(near(b.frame.toPitch(grassTrail), b.trail[0], 1e-6));
  assert.ok(near(b.frame.toPitch(grassPeg), b.marked["0.0"].at, 1e-6));
  assert.equal(b.trail[0][2], 3);
  // a saved setup used again: the heading comes from the course, not a stale one
  const c = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup()});
  for (let x = 0; x < 2; x += 0.1) { c.feed(gga(at(x, 0, 30), 4), t); t += 100; }   // walking along pitch x
  c.useFrame({placed: {origin: O50, heading: 30}});
  assert.ok(Math.abs(c.heading - 90) < 1, c.heading);
  assert.equal(c.anchor, null);
  // a new session for a new pitch size keeps the direction of travel
  const d = new G.Session({steps: L.rugbyUnion({wid: 68}), setup: L.defaultSetup({wid: 68}), frame: {placed: c.placement()}});
  assert.equal(d.heading, null);
  d.carryFrom(c);
  assert.ok(Math.abs(d.heading - c.heading) < 1e-9);
  // Redo setup: no frame, no heading
  c.resetSetup();
  assert.equal(c.heading, null);
});

test("offset set, no direction yet: no wheel position, no peg guidance or marking until it moves (Codex P2)", () => {
  const O50 = {lat: O.lat, lon: O.lon, alt: 50};
  for (const load of [s => s.usePlacement({origin: O50, heading: 0}), s => s.useFrame({placed: {origin: O50, heading: 0}})]) {
    const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), auto: true, wheelOffset: 0.3});
    load(s);
    while (s.steps[s.index].kind !== "peg") s.next();
    const step = s.index;
    // standing still with the antenna right on peg A: the wheel is 30 cm off somewhere, so say nothing
    let t = 0, sc;
    for (let i = 0; i < 30; i++) { s.feed(gga(at(0, 0, 0), 4), t); sc = s.screen(t); t += 100; }
    assert.equal(sc.mode, "direction");
    assert.equal(sc.pos, null);
    assert.equal(sc.cue.text, "WALK A FEW STEPS");
    assert.equal(sc.paint, false);
    assert.equal(Object.keys(s.marked).length, 0, "marked a peg with no wheel position");
    assert.match(s.markPeg(t - 100).msg, /Walk forward/);
    assert.equal(s.index, step);
    // walk 1 m north (pitch +y): now the wheel is 30 cm ahead of the antenna and guidance comes back
    for (let y = 0.1; y <= 1.001; y += 0.1) { s.feed(gga(at(0, y, 0), 4), t); sc = s.screen(t); t += 100; }
    assert.equal(sc.mode, "peg");
    assert.ok(near(sc.pos, [0, 1.3], 0.01), JSON.stringify(sc.pos));
  }
  // with no offset the antenna is the wheel: guidance from the first fix, as before
  const z = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), auto: true});
  z.usePlacement({origin: O50, heading: 0});
  while (z.steps[z.index].kind !== "peg") z.next();
  z.feed(gga(at(0, 0, 0), 4), 0);
  assert.equal(z.screen(0).mode, "peg");
});

/* ---- the antenna-to-wheel offset in two parts, and calibrating it on a peg ---- */
function antennaFor(wheelEN, fwd, right, h) { const d = G.offsetVector(fwd, right, h); return [wheelEN[0] - d[0], wheelEN[1] - d[1]]; }

test("offset ahead and to the side: the wheel is where it should be, every way the machine faces", () => {
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelOffset: 0.3, wheelSide: 0.1});
  assert.ok(near(s.wheel([0, 0], 0), [0.1, 0.3], 1e-9));     // facing +y: right is +x
  assert.ok(near(s.wheel([0, 0], 90), [0.3, -0.1], 1e-9));   // facing +x: right is -y
  assert.ok(near(s.wheel([0, 0], 180), [-0.1, -0.3], 1e-9));
  assert.equal(s.wheel([0, 0], null), null);                  // no direction, no wheel
  const side = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelSide: -0.05});
  assert.equal(side.hasOffset(), true);
  assert.equal(side.wheel([1, 1], null), null);
  // setup pegs pushed on along +x with the wheel 0.3 ahead and 0.1 right: the frame lands on the wheel
  const t = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelOffset: 0.3, wheelSide: 0.1});
  let now = 0;
  for (const [x, y] of [[0, 0], [70, 0]]) {
    const ant = antennaFor([x, y], 0.3, 0.1, 90);
    for (let d = 2; d > 0; d -= 0.1) { t.feed(gga(at(ant[0] - d, ant[1], 0), 4), now); now += 100; }
    for (let i = 0; i < 20; i++) { t.feed(gga(at(ant[0], ant[1], 0), 4), now); now += 100; }
    assert.equal(t.record(now - 100).ok, true);
  }
  assert.ok(Math.abs(t.frame.diff) < 0.005, t.frame.diff);
  assert.ok(near(t.frame.toPitch(at(0, 0, 0)), [0, 0], 0.005), JSON.stringify(t.frame.toPitch(at(0, 0, 0))));
});

test("solveOffset: a known offset comes back, turned right round or not quite", () => {
  for (const [fwd, right] of [[0.3, 0], [0.12, -0.04], [-0.2, 0.15]]) {
    for (const [h1, h2] of [[0, 180], [37, 217], [90, 262]]) {
      const a1 = antennaFor([0, 0], fwd, right, h1), a2 = antennaFor([0, 0], fwd, right, h2);
      const r1 = Object.assign(latlon(a1[0], a1[1]), {course: h1}), r2 = Object.assign(latlon(a2[0], a2[1]), {course: h2});
      const res = G.solveOffset(r1, r2);
      assert.ok(Math.abs(res.fwd - fwd) < 0.001 && Math.abs(res.right - right) < 0.001, JSON.stringify(res));
      assert.equal(res.good, true, res.problems.join());
    }
  }
});

test("solveOffset: a bad turn is called out", () => {
  const rec = (h) => { const a = antennaFor([0, 0], 0.3, 0.1, h); return Object.assign(latlon(a[0], a[1]), {course: h}); };
  const quarter = G.solveOffset(rec(0), rec(90));
  assert.equal(quarter.good, false);
  assert.match(quarter.problems[0], /further round/);
  assert.ok(Math.abs(quarter.fwd - 0.3) < 0.001);              // still solvable, but noise matters more: not saved
  const none = G.solveOffset(rec(0), rec(10));
  assert.equal(none.good, false);
  assert.equal(none.fwd, undefined);
  assert.match(none.problems[0], /not turned round/);
});

test("calibrate on a peg, round trip: two records, then the saved offset puts the wheel on the peg", () => {
  const fwd = 0.25, right = -0.08, peg = [3, 4];
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup()});
  let t = 0;
  // Record 1: walked north onto the peg; Record 2: walked south onto it
  for (const [h, dir] of [[0, [0, 1]], [180, [0, -1]]]) {
    const a = antennaFor(peg, fwd, right, h);
    for (let d = 2; d > 0; d -= 0.1) { s.feed(gga(at(a[0] - dir[0] * d, a[1] - dir[1] * d, 0), 4), t); t += 100; }
    for (let i = 0; i < 20; i++) { s.feed(gga(at(a[0], a[1], 0), 4), t); t += 100; }
    const r = s.calRecord(t - 100);
    assert.equal(r.ok, true, r.msg);
    if (h === 180) {
      assert.equal(r.good, true, r.problems.join());
      assert.ok(Math.abs(r.fwd - fwd) < 0.005 && Math.abs(r.right - right) < 0.005, JSON.stringify(r));
      assert.ok(Math.abs(r.turn - 180) < 1);
      // use it: standing as for Record 2, the wheel is on the peg
      const u = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), wheelOffset: r.fwd, wheelSide: r.right});
      assert.ok(near(u.wheel(a, 180), peg, 0.005));
    }
  }
  // no direction yet: Record 1 refuses rather than guess
  const still = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup()});
  for (let i = 0; i < 20; i++) still.feed(gga(at(0, 0, 0), 4), i * 100);
  assert.match(still.calRecord(1900).msg, /Walk the wheel straight onto the peg/);
});

/* ---- picking the job up again after the page reloads (dress rehearsal finding) ---- */
function reloaded(s) {
  // what the page keeps on the phone, through JSON as localStorage does, into a brand new session
  const saved = JSON.parse(JSON.stringify(Object.assign(s.progress(), {frame: {pegs: s.frame.pegs}})));
  const n = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup()});
  n.useFrame(saved.frame);
  n.resume(saved);
  return n;
}

test("reload mid-dash: same line, carries on from where the paint stopped, nothing painted twice", () => {
  const {s, t} = onLine("Near 5 m line");
  const w = walker5(s, t);
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  for (let x = 0; x < 4.05; x += 0.1) w(x);
  assert.equal(w(4.1).paint, true);
  const n = reloaded(s);
  assert.equal(n.index, s.index);
  assert.ok(Math.abs(n.progress().along - 4.1) < 0.02, n.progress().along);
  const w2 = walker5(n, t + 60000);
  const sc = w2(4.1);                                     // stood where it stopped: paint on at once
  assert.equal(sc.phase, "mark");
  assert.equal(sc.paint, true);
  assert.equal(sc.cue.state, "painting");
});

test("reload mid-dash after rolling on: BACK UP to where the paint stopped", () => {
  const {s, t} = onLine("Near 5 m line");
  const w = walker5(s, t);
  for (let x = -1.2; x < -0.95; x += 0.1) w(x);
  for (let x = 0; x < 4.05; x += 0.1) w(x);
  const n = reloaded(s);
  const w2 = walker5(n, t + 60000);
  const sc = w2(4.6);                                     // rolled 60 cm on (from 4.0 m) while the page was blank
  assert.equal(sc.phase, "back");
  assert.equal(sc.paint, false);
  assert.match(sc.say, /Back up 60 cm/);
  assert.equal(w2(4.0).paint, true);
});

test("reload in the pegs: same step, pegs already in stay in", () => {
  const s = new G.Session({steps: L.rugbyUnion(), setup: L.defaultSetup(), auto: true});
  let t = setUp(s, 0, 0);
  toLine(s, "Dead-ball pegs, near end");
  for (let i = 0; i < 12; i++) { s.feed(gga(at(70.01, -10, 0), 4), t); s.screen(t); t += 100; }
  assert.ok(s.marked[s.index + ".1"]);
  const n = reloaded(s);
  assert.equal(n.index, s.index);
  assert.ok(n.marked[n.index + ".1"]);
  n.feed(gga(at(70.01, -10, 0), 4), t);
  assert.deepEqual(n.screen(t).target, [0, -10]);         // goes on to E, not back to F
  assert.equal(n.progress().along, null);
});
