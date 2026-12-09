/* Runs the page's guidance (web/guidance.js) with no browser, for the headless run.

   python -m pmsim mark starts this with Node and talks to it in JSON lines,
   one request, one reply, in lock step with simulated time:

     {"op":"init","size":{"len":100,"wid":70,"goal":10},"auto":true,"wheelOffset":0,"wheelSide":0,
      "place":{"origin":{"lat","lon","alt"},"heading":<deg>,"dx":0,"dy":0,"turn":0}}   (place: optional)
         -> {"steps":[...], "geoms":{"<step>":{"len","runs","from","to"}}, "setup":[...], "placed":{...}|null}
        place sets the pitch up as if placed on a map, then moved dx, dy metres and turned
        `turn` degrees about the pitch centre: a made-up placing error, for testing.
     {"op":"tick","t":<ms>,"nmea":"<sentences>"}  -> {"screen":{...}, "marks":[{"key","target","measured"}]}
     {"op":"record","t":<ms>}                     -> {"ok","msg","frame":{"measured","expected","diff","ok"}|null}
     {"op":"next","step":<n>}                     -> {"step"}   (only moves on if still on step n)
     {"op":"snap","t":<ms>}                       -> moves a placed pitch so its nearest peg is at the wheel
     {"op":"calRecord","t":<ms>}                  -> offset calibration record 1 or 2 (see Session.calRecord)
*/
"use strict";
const path = require("path");
const readline = require("readline");
const G = require(path.join(__dirname, "..", "web", "guidance.js"));
const L = require(path.join(__dirname, "..", "web", "pitch-layout.js"));

let session = null;

function handle(msg) {
  if (msg.op === "init") {
    const steps = L.rugbyUnion(msg.size), setup = L.defaultSetup(msg.size);
    session = new G.Session({steps, setup, auto: !!msg.auto, wheelOffset: msg.wheelOffset || 0, wheelSide: msg.wheelSide || 0});
    const geoms = {};
    steps.forEach((s, i) => { if (s.kind === "line") { const g = G.lineGeom(s); geoms[i] = {len: g.len, runs: g.runs, from: g.a, to: g.b}; } });
    let placed = null;
    if (msg.place) {
      const c = msg.size || {len: 100, wid: 70};
      let pl = {origin: msg.place.origin, heading: msg.place.heading};
      pl = G.movePlacement(pl, msg.place.dx || 0, msg.place.dy || 0);
      pl = G.rotatePlacement(pl, msg.place.turn || 0, [(c.wid || 70) / 2, (c.len || 100) / 2]);
      session.usePlacement(pl);
      placed = session.placement();
    }
    return {steps, geoms, setup, placed};
  }
  if (msg.op === "tick") {
    if (msg.nmea) session.feed(msg.nmea, msg.t);
    const before = new Set(Object.keys(session.marked));
    const screen = session.screen(msg.t);
    const marks = Object.keys(session.marked).filter(k => !before.has(k)).map(k => {
      const [si, pi] = k.split(".").map(Number);
      return {key: k, step: si, target: session.steps[si].pts[pi][1], measured: session.marked[k].at};
    });
    return {screen, marks};
  }
  if (msg.op === "snap") return session.snapToNearest(msg.t);
  if (msg.op === "calRecord") return session.calRecord(msg.t);
  if (msg.op === "record") {
    const r = session.record(msg.t), f = session.frame;
    return Object.assign(r, {frame: f ? {measured: f.measured, expected: f.expected, diff: f.diff, ok: f.ok, headingDeg: f.headingDeg} : null});
  }
  // "next" for a step already left (hands-free moved on by itself) is ignored, so nothing is skipped
  if (msg.op === "next") { if (msg.step == null || msg.step === session.index) session.next(); return {step: session.index}; }
  throw new Error("unknown op " + msg.op);
}

const rl = readline.createInterface({input: process.stdin});
rl.on("line", line => {
  let out;
  try { out = handle(JSON.parse(line)); } catch (e) { out = {error: String(e && e.stack || e)}; }
  process.stdout.write(JSON.stringify(out) + "\n");
});
