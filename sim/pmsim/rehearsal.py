"""Dress rehearsal: every real software part of the rover chained together on one PC.

    fake LG290P (pmsim receiver, carried by the simulated walker)
        <-- UART over TCP -->  firmware core (firmware/host pmrover_host)  <-- NTRIP -->  RTK2go or pmsim caster
                                     |  serves the pitch page and /rover over "Wi-Fi" (HTTP on localhost)
                                     v
                     Chrome, phone sized, running sim/web/pitch.html
                                     |  side channel ?sim=ws://.../sim (simulator only)
                                     v
                         the walker sees the screen, presses buttons

The corrections really travel caster -> firmware NTRIP client -> UART -> fake
receiver, and the receiver only reaches RTK fixed while they keep arriving
(realistic mode). Paint is scored against the plan from the walker's true
position, which only the simulator knows.

Faults (--faults) are set off by what the page shows, so they land mid-line:
caster-drop, corr-stall, fix-loss, ws-drop, ws-freeze, reload. See docs/dress-rehearsal.md.
"""

import asyncio
import json
import logging
import math
import os
import socket
import sys
import time
from pathlib import Path

from aiohttp import web

from . import nmea, ntrip
from .caster import FakeCaster, serve as serve_caster
from .engine import Rover
from .geo import Origin
from .markrun import paint_tick, summarise, table
from .receiver import FakeReceiver, WalkerLink, serve as serve_receiver
from .scoring import LATERAL_TOL, score_line
from .walker import WHEEL_DOWN, Walker

log = logging.getLogger("pmsim")
SIM_DIR = Path(__file__).resolve().parents[1]
REPO = SIM_DIR.parent
EXE = Path(os.environ.get("PMSIM_FIRMWARE_HOST") or   # another build of the firmware host, if set
           REPO / "firmware" / "host" / "build" / ("pmrover_host.exe" if sys.platform == "win32" else "pmrover_host"))
FAULTS = ("caster-drop", "corr-stall", "fix-loss", "ws-drop", "ws-freeze", "reload")
CAL_PEG = (-3.0, -8.0)      # a spare peg off the pitch, for calibrating the wheel offset


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class CutProxy:
    """A TCP relay between the browser and the firmware's web server: the phone's Wi-Fi.
    cut(seconds) drops every connection at once and refuses new ones for a while.
    freeze(seconds) goes quiet instead, as Wi-Fi that vanishes without a word: nothing
    gets through either way and nothing is closed; new connections hang until it ends,
    and the ones open when it started stay dead (as after a phone rejoins its hotspot)."""

    def __init__(self, target_port):
        self.target_port = target_port
        self.conns = set()
        self.down_until = 0.0
        self.frozen_until = 0.0
        self.dead = set()
        self.cuts = 0

    def frozen(self):
        return time.monotonic() < self.frozen_until

    async def handle(self, reader, writer):
        if time.monotonic() < self.down_until:
            writer.transport.abort()
            return
        while self.frozen():
            await asyncio.sleep(0.1)
        try:
            ur, uw = await asyncio.open_connection("127.0.0.1", self.target_port)
        except OSError:
            writer.transport.abort()
            return
        pair = (writer, uw)
        self.conns.add(pair)

        async def pipe(a, b):
            try:
                while True:
                    data = await a.read(65536)
                    if not data:
                        break
                    if self.frozen() or pair in self.dead:
                        continue          # lost in the air
                    b.write(data)
                    await b.drain()
            except (ConnectionError, OSError):
                pass
            finally:
                b.close()

        try:
            await asyncio.gather(pipe(reader, uw), pipe(ur, writer))
        finally:
            self.conns.discard(pair)
            self.dead.discard(pair)

    def freeze(self, seconds):
        self.frozen_until = time.monotonic() + seconds
        self.dead |= self.conns

    def cut(self, seconds):
        self.cuts += 1
        self.down_until = time.monotonic() + seconds
        for a, b in list(self.conns):
            a.transport.abort()
            b.transport.abort()
        self.conns.clear()


class Truth:
    """What really happened, from the simulator's side: paint strokes at the walker's true
    position, pegs, steps in order, and anything the screen got wrong."""

    def __init__(self, receiver, link):
        self.walker = link.walker
        self.rover = receiver.rover
        self.link = link
        self.geoms = {}
        self.strokes = {}
        self.stroke = None
        self.last_xy = (self.walker.x, self.walker.y)
        self.last_ok = False
        self.walked = 0.0
        self.bad_paint = 0         # screens calling for paint, or the wheel down, without RTK fixed
        self.pegs = []
        self.steps = []            # (t, step) each time the page's step changes
        self.prev = None
        self.events = []           # (t, text)
        self.cues = {}             # cue state -> first time seen
        self.fault_watch = None    # a fault in progress: notes when paint stops and guidance comes back
        receiver.on_tick.append(self.tick)
        link.listeners.append(self.screen)

    def note(self, text):
        t = round(self.link.t, 1)
        self.events.append((t, text))
        log.info("[%7.1f s] %s", t, text)

    def tick(self, t):
        w, s = self.walker, self.link.screen
        ok = bool(s and s.get("ok"))
        painting = bool(w.paint and w.paint_step in self.geoms)
        self.stroke = paint_tick(self.strokes, self.stroke, painting, w.paint_step, self.last_xy, self.last_ok,
                                 (w.x, w.y), ok)
        self.walked += math.dist(self.last_xy, (w.x, w.y))
        self.last_xy, self.last_ok = (w.x, w.y), ok
        fw = self.fault_watch
        if fw:
            if fw.get("paint_off") is None and not w.paint:
                fw["paint_off"] = round(t - fw["t"], 2)
            if fw.get("back") is None and fw.get("lost") is not None and ok and s.get("mode") in ("line", "peg") \
                    and (s.get("cue") or {}).get("state") not in ("no-fix", None):
                fw["back"] = round(t - fw["t"], 2)

    def screen(self, s, t):
        cue = (s.get("cue") or {}).get("state")
        if (s.get("paint") or cue in WHEEL_DOWN) and not (s.get("ok") and s.get("q") == 4):
            self.bad_paint += 1
        if cue and cue not in self.cues:
            self.cues[cue] = t
        if s.get("mode") == "blank":   # the page went away (reloading): not a step, and no peg went in
            self.prev = None
            return
        if s.get("mode") != "setup" and (not self.steps or self.steps[-1][1] != s.get("step")):
            self.steps.append((round(t, 1), s.get("step")))
        p = self.prev
        if p and p.get("mode") == "peg" and p.get("target") and p.get("left") \
                and (s.get("step") != p.get("step") or (s.get("left") or 0) < p["left"]):
            tx, ty = p["target"]
            self.pegs.append({"step": p["step"], "title": p.get("title"), "target": p["target"],
                              "err_cm": round(math.hypot(self.walker.x - tx, self.walker.y - ty) * 100, 1)})
        fw = self.fault_watch
        if fw and fw.get("lost") is None and not s.get("ok"):
            fw["lost"] = round(t - fw["t"], 2)
            fw["cue"] = (s.get("cue") or {}).get("text")
        self.prev = s

    def twice(self, step):
        """Paint laid more than once along one line (cm): two strokes over the same stretch."""
        g = self.geoms[step]
        (ax, ay), (bx, by) = g["from"], g["to"]
        ux, uy = (bx - ax) / g["len"], (by - ay) / g["len"]
        spans = []
        for stroke in self.strokes.get(step, []):
            al = [(x - ax) * ux + (y - ay) * uy for x, y, _ in stroke
                  if abs((x - ax) * uy - (y - ay) * ux) <= LATERAL_TOL]
            if len(al) > 1:
                spans.append((min(al), max(al)))
        over = 0.0
        for i in range(len(spans)):
            for j in range(i + 1, len(spans)):
                over += max(0.0, min(spans[i][1], spans[j][1]) - max(spans[i][0], spans[j][0]))
        return round(over * 100)

    def result(self, name, minutes, done, frame):
        lines = []
        titles = {}
        for i, g in sorted(self.geoms.items()):
            res = score_line(g, self.strokes.get(i, []))
            res.update(step=i, title=g["title"], twice_cm=self.twice(i))
            titles[i] = g["title"]
            lines.append(res)
        return {"mode": name, "done": done, "minutes": round(minutes, 1), "walked_m": round(self.walked),
                "bad_paint": self.bad_paint, "frame": frame, "lines": lines, "pegs": self.pegs,
                "summary": summarise(lines, self.pegs), "events": self.events,
                "steps": self.steps, "cues": {k: round(v, 1) for k, v in self.cues.items()}}


async def wait_until(cond, timeout, every=0.2, what="condition"):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if cond():
            return True
        await asyncio.sleep(every)
    raise TimeoutError(f"timed out waiting for {what}")


class Rehearsal:
    def __init__(self, args):
        self.args = args
        self.out = Path(args.out)
        self.out.mkdir(parents=True, exist_ok=True)
        self.shots = {}
        self.fault_log = []

    # ---- the parts ----

    async def start_parts(self):
        a = self.args
        self.walker = Walker(seed=a.seed, antenna_offset=a.wheel_fwd, antenna_side=a.wheel_side, tip=True)
        self.link = WalkerLink(self.walker)
        self.rover = Rover(self.walker, origin=Origin(52.0, -2.0, 50.0), heading=a.heading, mode="realistic",
                           mtu=0, seed=a.seed + 1000)
        self.receiver = FakeReceiver(self.rover, link=self.link, summary_every=30)
        self.truth = Truth(self.receiver, self.link)
        self.rserver = await serve_receiver(self.receiver, "127.0.0.1", 0)
        rport = self.rserver.sockets[0].getsockname()[1]
        self.sim_runner = web.AppRunner(self.link.app())
        await self.sim_runner.setup()
        self.sim_port = free_port()
        await web.TCPSite(self.sim_runner, "127.0.0.1", self.sim_port).start()

        env = dict(os.environ)
        sets = ["ssid=PhoneHotspot", "pass=pretend-hotspot-pass"]
        self.caster = None
        if a.caster == "rtk2go":
            user, _ = ntrip.load_credentials()
            env["PMSIM_CASTER_USER"] = user      # to the firmware only, never on its command line
            sets += ["host=rtk2go.com", "port=2101", f"mount={a.mount}", "ntrip=1"]
            user_args = ["--user-env", "PMSIM_CASTER_USER"]
        else:
            self.caster = FakeCaster(mounts=["TEST"])
            self.cserver = await serve_caster(self.caster, "127.0.0.1", 0)
            cport = self.cserver.sockets[0].getsockname()[1]
            sets += ["host=127.0.0.1", f"port={cport}", "mount=TEST", "ntrip=1"]
            user_args = ["--set", "user=someone@example.com"]
        self.http_port = free_port()
        cmd = [str(a.exe or EXE), "--receiver", f"127.0.0.1:{rport}", "--http", str(self.http_port),
               "--seconds", str(a.minutes * 60 + 600), "--summary-every", "30"]
        for s in sets:
            cmd += ["--set", s]
        cmd += user_args
        self.fw_log = open(self.out / "firmware.log", "w", encoding="utf-8")
        self.fw = await asyncio.create_subprocess_exec(*cmd, stdout=asyncio.subprocess.PIPE,
                                                       stderr=asyncio.subprocess.STDOUT, env=env)
        self.fw_lines = []
        self.fw_reader = asyncio.create_task(self._read_fw())
        await wait_until(lambda: any("phone page:" in ln for ln in self.fw_lines), 15, what="the firmware's web server")
        self.proxy = CutProxy(self.http_port)
        self.pserver = await asyncio.start_server(self.proxy.handle, "127.0.0.1", 0)
        self.page_port = self.pserver.sockets[0].getsockname()[1]
        log.info("parts up: receiver :%d, walker link :%d, firmware http :%d, phone Wi-Fi :%d, caster %s",
                 rport, self.sim_port, self.http_port, self.page_port, a.caster)

    async def _read_fw(self):
        while True:
            line = await self.fw.stdout.readline()
            if not line:
                return
            text = line.decode("utf-8", "replace").rstrip()
            self.fw_lines.append(text)
            self.fw_log.write(text + "\n")
            self.fw_log.flush()

    async def stop_parts(self):
        self.receiver.close()      # the firmware sees its UART close, prints its RESULT and ends
        try:
            await asyncio.wait_for(self.fw.wait(), 15)
        except asyncio.TimeoutError:
            self.fw.kill()
        await asyncio.sleep(0.2)
        self.fw_reader.cancel()
        self.fw_log.close()
        self.rserver.close()
        self.pserver.close()
        await self.sim_runner.cleanup()
        if self.caster:
            self.cserver.close()

    # ---- the browser ----

    async def shot(self, name, once=True):
        if once and name in self.shots:
            return
        path = self.out / f"{name}.jpg"
        await self.page.screenshot(path=str(path), type="jpeg", quality=75, scale="css")
        self.shots[name] = str(path)

    async def js(self, expr):
        return await self.page.evaluate(expr)

    async def open_page(self):
        from playwright.async_api import async_playwright
        a = self.args
        w, h = (int(v) for v in a.viewport.split("x"))
        self.pw = await async_playwright().start()
        self.browser = await self.pw.chromium.launch(channel=a.browser or None, headless=not a.headed)
        self.ctx = await self.browser.new_context(viewport={"width": w, "height": h}, device_scale_factor=2,
                                                  is_mobile=True, has_touch=True)
        self.page = await self.ctx.new_page()
        self.page.on("console", lambda m: log.debug("page: %s", m.text) if m.type != "error" else log.info("page error: %s", m.text))
        self.page.on("pageerror", lambda e: self.truth.note(f"page script error: {e}"))
        self.page.on("response", lambda r: log.info("page asked for %s: %d", r.url, r.status) if r.status >= 400 else None)
        self.url = f"http://127.0.0.1:{self.page_port}/pitch.html?sim=ws://127.0.0.1:{self.sim_port}/sim"
        await self.page.goto(self.url)

    async def connect(self):
        await self.page.click("#btMenu")
        await self.page.click("#btWs")
        await wait_until(lambda: self.link.screen is not None, 20, what="the page's first screen")

    async def set_size_and_offset(self):
        a = self.args
        await self.page.click("#btMenu")
        if a.size:
            ln, wd, gl = a.size.split(",")
            for k, v in (("len", ln), ("wid", wd), ("goal", gl)):
                await self.page.fill(f"#{k}", v)
                await self.page.dispatch_event(f"#{k}", "change")
        # first a tape-measured offset (a few cm out), calibrated properly later on a peg
        await self.page.fill("#wheelFwd", str(round(a.wheel_fwd * 100) + 3))
        await self.page.dispatch_event("#wheelFwd", "change")
        await self.page.fill("#wheelSide", str(round(a.wheel_side * 100) - 2))
        await self.page.dispatch_event("#wheelSide", "change")
        await self.shot("01-menu")
        await self.page.click("#btClose")

    def at_rest(self, pt, still=2.5):
        w = self.walker
        return math.dist((w.x, w.y), pt) < 0.01 and w.still > still

    def steer(self, route):
        """Walk the walker along route [(pt, wait_still)] itself; returns a waiter per point."""
        state = {"i": 0}

        def script(t):
            pt = route[min(state["i"], len(route) - 1)][0]
            return {"mode": "setup", "setupPt": list(pt), "setupIdx": state["i"], "ok": True, "step": 0}
        self.link.script = script
        return state

    async def walk_to(self, state, route, i, still):
        state["i"] = i
        await wait_until(lambda: self.at_rest(route[i][0], still), 120, what=f"walker at {route[i][0]}")

    async def calibrate(self):
        """Menu, Settings, calibrate on a peg: Record 1, loop round, Record 2, Save."""
        x, y = CAL_PEG
        route = [((x, y - 3), 0.3), ((x, y), 2.5), ((x, y + 3), 0.3), ((x, y), 2.5)]
        st = self.steer(route)
        await self.page.click("#btMenu")
        await self.walk_to(st, route, 0, 0.3)
        await self.walk_to(st, route, 1, 2.5)
        for _ in range(10):
            await self.page.click("#btCal1")
            msg = await self.page.text_content("#calMsg")
            if msg.startswith("Recorded 1"):
                break
            await asyncio.sleep(1)
        self.truth.note(f"calibrate: {msg}")
        await self.walk_to(st, route, 2, 0.3)
        await self.walk_to(st, route, 3, 2.5)
        for _ in range(10):
            await self.page.click("#btCal2")
            msg = await self.page.text_content("#calMsg")
            if msg.startswith("Wheel"):
                break
            await asyncio.sleep(1)
        self.truth.note(f"calibrate: {msg}")
        await self.page.locator("#calMsg").scroll_into_view_if_needed()
        await self.shot("02-calibrate")
        cal = {"message": msg, "true_fwd_cm": round(self.args.wheel_fwd * 100, 1),
               "true_right_cm": round(self.args.wheel_side * 100, 1)}
        if await self.page.is_visible("#btCalSave"):
            await self.page.click("#btCalSave")
            cal["saved_fwd_cm"] = float(await self.page.input_value("#wheelFwd"))
            cal["saved_right_cm"] = float(await self.page.input_value("#wheelSide"))
        self.truth.note(f"calibrate: wheel offset now {await self.page.text_content('#calMsg')}")
        await self.page.click("#btClose")
        self.calibration = cal

    async def setup_pegs(self):
        """The two-peg setup: the walker follows the page to peg A and peg C and asks for Record."""
        self.link.script = None
        await wait_until(lambda: self.link.screen and self.link.screen.get("mode") == "setup", 10, what="setup screen")
        await self.shot("03-setup")
        await wait_until(lambda: self.link.screen and self.link.screen.get("mode") != "setup", 600, what="both setup pegs")
        f = await self.js("({diff: session.frame.diff, ok: session.frame.ok, heading: session.frame.headingDeg})")
        self.truth.note(f"setup: pegs {f['diff'] * 100:+.1f} cm from plan, pitch faces {f['heading']:.2f} deg")
        return {"how": "two pegs", "diff": f["diff"], "ok": f["ok"], "heading": f["heading"]}

    async def setup_place(self):
        """Place on map (grid, no tiles): turn it, drag peg A onto the machine, Move to here, Place."""
        route = [((0.0, -3.0), 0.3), ((0.0, 0.0), 2.5)]
        st = self.steer(route)
        await self.walk_to(st, route, 0, 0.3)
        await self.walk_to(st, route, 1, 2.5)
        await self.page.click("#btPlace")
        await asyncio.sleep(1.0)
        await self.page.evaluate("deg => { const r = document.getElementById('rot'); r.value = deg; r.dispatchEvent(new Event('input')); }",
                                 f"{self.args.place_turn:.1f}")
        await asyncio.sleep(0.5)
        await self.shot("04-place-turned")
        box = await self.page.locator("#pmap").bounding_box()
        pts = await self.js("(() => { const a = toScreen(G.placeFrame(P.pl).toLL([0, 0])), me = toScreen(livePos()); return [a, me]; })()")
        (ax, ay), (mx, my) = pts
        await self.page.mouse.move(box["x"] + ax, box["y"] + ay)
        await self.page.mouse.down()
        await self.page.mouse.move(box["x"] + mx, box["y"] + my, steps=12)
        await self.page.mouse.up()
        await asyncio.sleep(0.5)
        before = await self.page.text_content("#placeInfo")
        await self.page.click("#btSnap")
        await asyncio.sleep(0.3)
        snapped = await self.page.text_content("#note")
        await self.shot("05-place-snapped")
        await self.page.click("#btPlaceOk")
        f = await self.js("({heading: session.frame.headingDeg})")
        self.truth.note(f"setup: placed on the grid, {before}; {snapped}")
        self.link.script = None
        return {"how": "placed on map grid, then Move to here on peg A", "diff": 0.0, "ok": True,
                "heading": f["heading"], "before_snap": before, "snap": snapped}

    async def plan(self):
        g = await self.js("""session.steps.map((st, i) => st.kind === 'line'
            ? {step: i, title: st.title, len: geoms[i].len, runs: geoms[i].runs, from: geoms[i].a, to: geoms[i].b} : null)""")
        self.truth.geoms = {d["step"]: d for d in g if d}

    # ---- faults, set off by what the screen shows ----

    def fault_plan(self):
        want = FAULTS if self.args.faults == "all" else [f for f in self.args.faults.split(",") if f]
        # (fault, line title, how far along the line, metres): each lands mid-paint
        where = {"caster-drop": ("Left touchline", 40), "corr-stall": ("Far try line", 20),
                 "fix-loss": ("Near 5 m line", 13.5), "ws-drop": ("Halfway line", 30),
                 "ws-freeze": ("Far 10 m line", 33),
                 "reload": ("Dashed line, 15 m in from the left", 52)}
        return [(f, *where[f]) for f in want]

    async def fire(self, fault, s):
        t = self.link.t
        rec = {"fault": fault, "t": round(t, 1), "step": s.get("step"), "title": s.get("title"),
               "along": round(s.get("along") or 0, 2), "cue_before": (s.get("cue") or {}).get("text")}
        self.truth.fault_watch = dict(rec, t=t)
        self.truth.note(f"FAULT {fault} on '{s.get('title')}' at {rec['along']} m")
        if fault == "caster-drop":
            self.caster.drop_now()
        elif fault == "corr-stall":
            self.caster.stall(30)
        elif fault == "fix-loss":
            self.rover.force(nmea.GPS, 6.0)
        elif fault == "ws-drop":
            self.proxy.cut(5.0)
        elif fault == "ws-freeze":
            self.proxy.freeze(8.0)
        elif fault == "reload":
            await self.page.reload()
            await self.after_reload(rec)
        self.fault_log.append(rec)
        return rec

    async def after_reload(self, rec):
        """What a person does after the page reloads: Menu, Connect, and carry on."""
        for _ in range(50):
            if await self.js("!!wsLink"):
                break
            await asyncio.sleep(0.1)
        await asyncio.sleep(0.5)
        await self.shot("fault-reload-after")
        rec["after_reload"] = {"cue": await self.page.text_content("#cueText"),
                               "step": await self.page.text_content("#step"),
                               "connected": await self.js("!!wsLink"), "note": await self.page.text_content("#note")}
        if not rec["after_reload"]["connected"]:   # the page as it was before: a person taps Connect
            await self.page.click("#btMenu")
            await self.page.click("#btWs")
            await asyncio.sleep(2.0)
        rec["after_connect"] = {"cue": await self.page.text_content("#cueText"),
                                "step": await self.page.text_content("#step"),
                                "index": await self.js("session.index"), "frame": await self.js("!!session.frame")}
        await self.shot("fault-reload-connected")
        if not rec["after_connect"]["frame"] and await self.page.is_visible("#btSaved"):
            await self.page.click("#btMenu")
            await self.page.click("#btSaved")
            await self.page.click("#btClose")
            rec["used_saved"] = {"index": await self.js("session.index"), "step": await self.page.text_content("#step")}

    async def mark(self):
        """Hands-free marking until the page says PITCH DONE, setting faults off on the way."""
        plan = self.fault_plan()
        pending = list(plan)
        limit = time.monotonic() + self.args.minutes * 60
        want_shots = {"peg": "06-peg", "peg-here": "07-peg-here", "go": "08-go-to-start", "down-soon": "09-put-down-soon",
                      "down-now": "10-put-down-now", "lift-now": "12-lift-now", "back": "fault-back-up",
                      "direction": "walk-a-few-steps"}
        last_watch = None
        while time.monotonic() < limit:
            s = self.link.screen or {}
            if s.get("mode") == "done":
                await self.shot("13-done")
                return True
            cue = s.get("cue") or {}
            name = want_shots.get(cue.get("state"))
            if name and s.get("ok"):
                await self.shot(name)
            if cue.get("state") == "painting" and str(cue.get("text", "")).startswith("LIFT FRONT in"):
                await self.shot("11-lift-front-in")
            if cue.get("state") == "no-fix":
                await self.shot("fault-" + ("lift-now" if cue.get("text") == "LIFT NOW" else "wait-for-fix"))
            for item in list(pending):
                fault, title, along = item
                if s.get("title") == title and s.get("mode") == "line" and s.get("phase") == "mark" \
                        and (s.get("along") or 0) >= along and self.walker.paint:
                    pending.remove(item)
                    await self.fire(fault, s)
                    last_watch = self.truth.fault_watch
                    break
            if last_watch is not None and self.truth.fault_watch is last_watch and last_watch.get("back") is not None:
                self.fault_log[-1].update({k: last_watch.get(k) for k in ("lost", "paint_off", "back", "cue")})
                self.truth.note(f"fault {last_watch['fault']}: screen lost the fix after {last_watch.get('lost')} s,"
                                f" wheel up after {last_watch.get('paint_off')} s, guidance back after {last_watch.get('back')} s")
                last_watch = None
            await asyncio.sleep(0.1)
        return False

    async def run(self):
        a = self.args
        t0 = time.monotonic()
        done = False
        frame = None
        try:
            await self.start_parts()
            await self.open_page()
            await self.set_size_and_offset()
            await self.connect()
            await wait_until(lambda: self.link.screen and self.link.screen.get("q") == 4 and self.link.screen.get("ok"),
                             180, what="RTK fixed through the firmware")
            self.truth.note("RTK fixed: corrections are reaching the receiver through the firmware")
            await self.plan()
            await self.calibrate()
            frame = await (self.setup_place() if a.setup == "place" else self.setup_pegs())
            await self.plan()
            done = await self.mark()
        finally:
            minutes = (time.monotonic() - t0) / 60
            res = self.truth.result(a.name, minutes, done, frame)
            res["calibration"] = getattr(self, "calibration", None)
            res["faults"] = self.fault_log
            res["caster"] = a.caster if a.caster == "fake" else f"rtk2go/{a.mount}"
            res["receiver"] = self.receiver.result() if hasattr(self, "receiver") else None
            if hasattr(self, "caster") and self.caster:
                res["fake_caster"] = {k: v for k, v in self.caster.result().items() if k != "connections"}
                res["fake_caster"]["connections"] = len(self.caster.connections)
            try:
                if hasattr(self, "page"):
                    await self.browser.close()
                    await self.pw.stop()
            except Exception as e:  # the browser may already be gone
                log.info("closing the browser: %s", e)
            if hasattr(self, "fw"):
                await self.stop_parts()
                res["firmware"] = next((json.loads(ln[7:]) for ln in self.fw_lines if ln.startswith("RESULT ")), None)
            res["shots"] = self.shots
            (self.out / "result.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
            (self.out / "table.md").write_text(table([res]) + "\n", encoding="utf-8")
            self.result = res
        return res


def add_cli(sub):
    r = sub.add_parser("rehearse", help="dress rehearsal: fake receiver + firmware host + real browser, whole pitch")
    r.add_argument("--name", default="run")
    r.add_argument("--caster", choices=("fake", "rtk2go"), default="fake")
    r.add_argument("--mount", default="Dclt")
    r.add_argument("--setup", choices=("pegs", "place"), default="pegs")
    r.add_argument("--faults", default="", help="comma list of " + ", ".join(FAULTS) + ", or all")
    r.add_argument("--minutes", type=float, default=75, help="give up after this long")
    r.add_argument("--size", default="", help="LEN,WID,GOAL metres (default the page's 100,70,10)")
    r.add_argument("--heading", type=float, default=37.0, help="compass direction the pitch faces")
    r.add_argument("--place-turn", type=float, default=37.0, help="with --setup place: turn the pitch to this")
    r.add_argument("--wheel-fwd", type=float, default=0.25, help="true paint wheel ahead of the antenna, metres")
    r.add_argument("--wheel-side", type=float, default=0.10, help="true paint wheel right of the antenna, metres")
    r.add_argument("--seed", type=int, default=1)
    r.add_argument("--viewport", default="412x915", help="phone size, CSS pixels")
    r.add_argument("--browser", default="chrome", help="Playwright channel: chrome, msedge, or '' for its own Chromium")
    r.add_argument("--headed", action="store_true", help="show the browser window")
    r.add_argument("--exe", help="another firmware host build to run (default firmware/host/build)")
    r.add_argument("--out", default=str(SIM_DIR / "logs" / "rehearsal"), help="folder for results and screenshots")
    r.set_defaults(func=run_cli)


CASTER_FAULTS = ("caster-drop", "corr-stall")   # need the fake caster: RTK2go is never dropped on purpose


def faults_problem(args):
    """What is wrong with --faults for this run, or None. Checked before anything starts,
    so a bad mix never fails half way round the pitch."""
    want = FAULTS if args.faults == "all" else [f for f in args.faults.split(",") if f]
    bad = [f for f in want if f not in FAULTS]
    if bad:
        return f"unknown fault {', '.join(bad)}: choose from {', '.join(FAULTS)}, or all"
    if args.caster != "fake":
        real = [f for f in want if f in CASTER_FAULTS]
        if real:
            return f"{', '.join(real)} need --caster fake: the real caster is not dropped or stalled on purpose"
    return None


async def run_cli(args):
    problem = faults_problem(args)
    if problem:
        print(problem, file=sys.stderr)
        return 2
    if not Path(args.exe or EXE).exists():
        print(f"needs the firmware host build at {EXE} (see firmware/README.md)", file=sys.stderr)
        return 2
    rh = Rehearsal(args)
    res = await rh.run()
    s = res["summary"]
    print(f"\n{args.name}: {'finished' if res['done'] else 'NOT FINISHED'} in {res['minutes']} min,"
          f" max {s['max_cm']} cm, mean {s['mean_cm']} cm, missed dashes {s['missed']},"
          f" paint called with no fix {res['bad_paint']}")
    print(table([res]))
    return 0 if res["done"] and res["bad_paint"] == 0 else 1
