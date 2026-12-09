"""Mark a whole rugby pitch with no browser, then score the paint.

Faster than real time, in lock step at 10 Hz:

    rover (fix mode, noise) --NMEA--> guidance.js in Node --screen--> walker --> rover ...

The guidance is the same file the page uses (web/guidance.js), fed the
rover's real NMEA text. The walker only sees the screen. Scoring uses the
walker's true position, which only the simulator knows.
"""

import json
import math
import shutil
import subprocess
from datetime import datetime, timedelta, timezone
from pathlib import Path

from . import rtcm
from .engine import Rover
from .geo import Origin
from .scoring import score_line
from .walker import WHEEL_DOWN, Walker

SIM_DIR = Path(__file__).resolve().parents[1]
GUIDE_JS = SIM_DIR / "headless" / "guide-stdio.js"

# realistic mode: the phone's corrections stop for a while, as a hotspot might.
# Times are after the pegs are in (about 16 min), so they land mid-line.
OUTAGES = ((1100.0, 1112.0), (1700.0, 1725.0), (2300.0, 2312.0))


class GuideError(RuntimeError):
    pass


class NodeGuide:
    """web/guidance.js running in Node, one JSON line each way."""

    def __init__(self):
        node = shutil.which("node")
        if not node:
            raise GuideError("needs Node.js on the PATH to run web/guidance.js")
        self.proc = subprocess.Popen([node, str(GUIDE_JS)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     text=True, encoding="utf-8", bufsize=1)

    def call(self, **msg):
        self.proc.stdin.write(json.dumps(msg) + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise GuideError("guidance process ended")
        out = json.loads(line)
        if "error" in out:
            raise GuideError(out["error"])
        return out

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=5)


def run_job(mode="fixed", seed=1, size=None, heading=37.0, origin=Origin(52.0, -2.0, 50.0),
            limit_s=4 * 3600, dt=0.1, outages=OUTAGES, walker=None, wheel_offset=0.0, tip=True, place=None,
            wheel_side=0.0):
    """Mark the pitch once. Returns a result dict (see score()).

    place: set the pitch up as if placed on a map instead of two pegs. A dict of
    dx, dy (metres across and up the pitch) and turn (degrees): how far the placing was off.
    {} is a perfect placing. With "snap": True the walker starts stood on peg A, the
    guidance moves the pitch so its nearest peg is there (the on-screen check), then marks.
    wheel_offset, wheel_side: the paint wheel is this far ahead of and right of the antenna,
    on the simulated machine and in the guidance's settings.
    """
    size = size or {"len": 100, "wid": 70, "goal": 10}
    snap = bool(place and place.get("snap"))
    walker = walker or Walker(seed=seed, antenna_offset=wheel_offset, antenna_side=wheel_side, tip=tip,
                              **({"start": (0.0, 0.0)} if snap else {}))
    rover = Rover(walker, origin=origin, heading=heading, mode=mode, mtu=0, seed=seed + 1000)
    guide = NodeGuide()
    wall0 = datetime(2026, 12, 9, 10, 0, tzinfo=timezone.utc)
    try:
        place_msg = None
        if place is not None:
            place_msg = {"origin": {"lat": origin.lat, "lon": origin.lon, "alt": origin.alt}, "heading": heading,
                         "dx": place.get("dx", 0.0), "dy": place.get("dy", 0.0), "turn": place.get("turn", 0.0)}
        init = guide.call(op="init", size=size, auto=True, wheelOffset=wheel_offset, wheelSide=wheel_side, place=place_msg)
        steps = init["steps"]
        geoms = {int(k): v for k, v in init["geoms"].items()}
        strokes = {}          # step -> [stroke], stroke = [(x, y, fixed)]
        stroke = None
        pegs, frame = [], None
        if init.get("placed"):
            frame = {"ok": True, "diff": 0.0, "placed": init["placed"]}
        bad_paint = 0         # screens that said paint, or wheel down, without an RTK fix: must stay 0
        walked = 0.0
        last_xy, last_ok = (walker.x, walker.y), False
        sent = -1
        t, done = 0.0, False
        while t < limit_s:
            if mode == "realistic" and not any(a <= t < b for a, b in outages) and int(t) != sent:
                sent = int(t)
                rover.receive_rtcm(rtcm.fake_epoch(sent), now=t)
            text, _ = rover.step(t, wall=wall0 + timedelta(seconds=t), now=t)
            r = guide.call(op="tick", t=round(t * 1000), nmea=text or "")
            if snap and t >= 0.5:
                snapped = guide.call(op="snap", t=round(t * 1000))
                if snapped["ok"]:
                    frame["snapped_cm"] = round(snapped["moved"] * 100, 1)
                    snap = False
                r = guide.call(op="tick", t=round(t * 1000), nmea="")
            s = r["screen"]
            wheel_down = (s.get("cue") or {}).get("state") in WHEEL_DOWN
            if (s.get("paint") or wheel_down) and not (s["ok"] and s["q"] == 4):
                bad_paint += 1
            for m in r["marks"]:
                tx, ty = m["target"]
                pegs.append({"step": m["step"], "title": steps[m["step"]]["title"], "target": m["target"],
                             "err_cm": round(math.hypot(walker.x - tx, walker.y - ty) * 100, 1)})
            walker.see(s, t)
            if walker.intent == "record":
                rr = guide.call(op="record", t=round(t * 1000))
                if not rr["ok"]:
                    walker.failed("record")
                elif rr["frame"]:
                    frame = rr["frame"]
            elif walker.intent == "next":
                guide.call(op="next", step=walker.intent_step)

            walked += math.dist(last_xy, (walker.x, walker.y))
            stroke = paint_tick(strokes, stroke, walker.paint and walker.paint_step in geoms, walker.paint_step,
                                last_xy, last_ok, (walker.x, walker.y), bool(s["ok"]))
            last_xy, last_ok = (walker.x, walker.y), bool(s["ok"])
            if s.get("mode") == "done":
                done = True
                break
            t += dt
    finally:
        rover.close()
        guide.close()

    lines = []
    for i, g in sorted(geoms.items()):
        res = score_line(g, strokes.get(i, []))
        res.update(step=i, title=steps[i]["title"])
        lines.append(res)
    return {"mode": mode, "seed": seed, "heading": heading, "done": done, "minutes": round(t / 60, 1),
            "walked_m": round(walked), "bad_paint": bad_paint, "frame": frame, "lines": lines, "pegs": pegs,
            "summary": summarise(lines, pegs)}


def run_calibration(fwd, side, seed=1, heading=37.0, origin=Origin(52.0, -2.0, 50.0), dt=0.1, limit_s=300.0,
                    turn_back=True):
    """The settings' "calibrate on a peg", walked by the simulated person with the wheel fwd ahead
    of and side right of the antenna: walk onto a peg at (0, 0) heading up the pitch, Record 1,
    walk on, come back the other way onto the same peg, Record 2. Returns the page's answer.
    turn_back=False comes back on from the side instead (a bad turn, for the check)."""
    walker = Walker(seed=seed, antenna_offset=fwd, antenna_side=side, start=(0.0, -6.0))
    rover = Rover(walker, origin=origin, heading=heading, mode="fixed", mtu=0, seed=seed + 1000)
    guide = NodeGuide()
    wall0 = datetime(2026, 12, 9, 10, 0, tzinfo=timezone.utc)
    route = [((0.0, -3.0), False), ((0.0, 0.0), True), ((0.0, 3.0), False),
             ((0.0, 0.0), True)] if turn_back else [((0.0, -3.0), False), ((0.0, 0.0), True),
                                                     ((-3.0, 0.0), False), ((0.0, 0.0), True)]
    out = {"fwd_true": fwd, "side_true": side, "records": []}
    try:
        guide.call(op="init", size={"len": 100, "wid": 70, "goal": 10}, auto=True, wheelOffset=0, wheelSide=0)
        t, i = 0.0, 0
        while t < limit_s and i < len(route):
            text, _ = rover.step(t, wall=wall0 + timedelta(seconds=t), now=t)
            r = guide.call(op="tick", t=round(t * 1000), nmea=text or "")
            pt, rec = route[i]
            walker.see({"mode": "setup", "setupPt": list(pt), "setupIdx": i, "ok": r["screen"]["ok"], "step": 0}, t)
            if math.dist((walker.x, walker.y), pt) < 0.01 and walker.still > (2.5 if rec else 0.3):
                if rec:
                    res = guide.call(op="calRecord", t=round(t * 1000))
                    out["records"].append(res)
                    if not res["ok"]:
                        break
                    out["result"] = res
                i += 1
            t += dt
    finally:
        rover.close()
        guide.close()
    return out


def paint_tick(strokes, stroke, painting, step, prev, prev_ok, cur, ok):
    """Add one tick of paint. The walker puts the wheel down before it moves in a tick
    (Walker.advance), so the tick's whole move is painted: a new stroke starts at the
    position before the move, not after it. Returns the open stroke, or None."""
    if not painting:
        return None
    if stroke is None:
        stroke = [(prev[0], prev[1], prev_ok)]
        strokes.setdefault(step, []).append(stroke)
    stroke.append((cur[0], cur[1], ok))
    return stroke


def summarise(lines, pegs):
    pts = sum(ln["points"] for ln in lines)
    return {
        "max_cm": max((ln["max_cm"] or 0) for ln in lines),
        "mean_cm": round(sum((ln["mean_cm"] or 0) * ln["points"] for ln in lines) / pts, 1) if pts else None,
        "gaps": sum(ln["gaps"] for ln in lines), "gap_cm": sum(ln["gap_cm"] for ln in lines),
        "over_cm": sum(ln["over_cm"] for ln in lines),
        "dashes": sum(ln["dashes"] for ln in lines), "missed": sum(ln["missed"] for ln in lines),
        "nofix_cm": sum(ln["nofix_cm"] for ln in lines),
        "nofix_max_cm": max(ln["nofix_max_cm"] for ln in lines),
        "ends_max_cm": max((ln["ends_max_cm"] or 0) for ln in lines),
        "ends_mean_cm": _wmean(lines, "ends_mean_cm", "n_ends"),
        "start_bias_cm": _wmean(lines, "start_bias_cm", "n_ends"),
        "end_bias_cm": _wmean(lines, "end_bias_cm", "n_ends"),
        "unpainted_lines": sum(1 for ln in lines if not ln["points"]),
        "pegs": len(pegs), "peg_max_cm": max((p["err_cm"] for p in pegs), default=None),
    }


def _wmean(lines, key, weight):
    w = sum(ln[weight] for ln in lines if ln[key] is not None)
    return round(sum(ln[key] * ln[weight] for ln in lines if ln[key] is not None) / w, 1) if w else None


# ---- reports ----

def _f(v):
    return "-" if v is None else f"{v:g}"


def table(results):
    """Markdown: one row per line, max / mean cm for each mode; then a totals table."""
    modes = [r["mode"] for r in results]
    out = ["| Line | " + " | ".join(f"{m} max / mean cm" for m in modes) + " |",
           "|---|" + "---|" * len(modes)]
    for i, ln in enumerate(results[0]["lines"]):
        cells = [f"{_f(r['lines'][i]['max_cm'])} / {_f(r['lines'][i]['mean_cm'])}" for r in results]
        out.append(f"| {ln['title']} | " + " | ".join(cells) + " |")
    out += ["", "| Mode | Max cm | Mean cm | Dash ends max / mean cm | Put down / lift bias cm | Gaps (total cm)"
                " | Overspray cm | Missed dashes | Paint with no fix cm (longest) | Paint called with no fix"
                " | Pegs (worst cm) | Time min | Walked m | Setup pegs off by cm |",
            "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in results:
        s = r["summary"]
        setup = f"{r['frame']['diff'] * 100:+.1f}" if r["frame"] else "-"
        out.append(f"| {r['mode']} | {_f(s['max_cm'])} | {_f(s['mean_cm'])} | {_f(s['ends_max_cm'])} / {_f(s['ends_mean_cm'])}"
                   f" | {_f(s['start_bias_cm'])} / {_f(s['end_bias_cm'])} | {s['gaps']} ({s['gap_cm']}) | {s['over_cm']}"
                   f" | {s['missed']} of {s['dashes']} | {s['nofix_cm']} ({s['nofix_max_cm']}) | {r['bad_paint']} | {s['pegs']} ({_f(s['peg_max_cm'])})"
                   f" | {r['minutes']} | {r['walked_m']} | {setup} |")
    return "\n".join(out)


def main(args):
    results = []
    for mode in args.modes.split(","):
        res = run_job(mode=mode.strip(), seed=args.seed, heading=args.heading, wheel_offset=args.wheel_offset,
                      wheel_side=args.wheel_side, tip=not args.no_tip,
                      size={"len": args.length, "wid": args.width, "goal": args.in_goal})
        results.append(res)
        s = res["summary"]
        print(f"{mode}: {'finished' if res['done'] else 'NOT FINISHED'} in {res['minutes']} min simulated,"
              f" max {s['max_cm']} cm, mean {s['mean_cm']} cm, gaps {s['gaps']}, missed dashes {s['missed']},"
              f" paint with no fix {s['nofix_cm']} cm, paint called with no fix {res['bad_paint']}", flush=True)
    print()
    print(table(results))
    if args.json:
        Path(args.json).write_text(json.dumps(results, indent=1), encoding="utf-8")
    ok = all(r["done"] and r["bad_paint"] == 0 for r in results)
    return 0 if ok else 1
