"""Fake LG290P receiver on a TCP port, standing in for the rover's UART.

The firmware's PC build (firmware/host) connects here as if it were the serial
link: it reads NMEA at 10 Hz and writes RTCM3 back. Every RTCM byte is checked
for frames and CRC errors. In the default "realistic" mode the fix only becomes
RTK fixed once good corrections have been arriving for 8 s, so a fix of 4 shows
the corrections really reached the receiver through the firmware.

With --path walk the receiver is carried by the simulated person (pmsim.walker),
who follows the pitch page. The page is served by the firmware, which ignores the
simulator's extras, so they go on a side channel of their own: a WebSocket at
--sim-port (/sim). The page joins it when its address has ?sim=ws://HOST:PORT/sim
and its Simulator box is ticked: it sends its screen there, and the walker's button
presses come back the same way. Neither ever goes near the firmware or Bluetooth.
"""

import asyncio
import json
import logging
import time

from aiohttp import WSMsgType, web

from . import paths
from .engine import MODES, Rover
from .geo import Origin

log = logging.getLogger("pmsim")


class WalkerLink:
    """Simulator only: the side channel between the pitch page and the simulated walker.

    Page to walker: {"screen": {...}}, every time the page draws. Walker to page:
    {"walker": "record" | "next", "step": n}, a button the person wants pressed.
    A test can steer the walker itself for a while (script: t -> screen), as for
    the offset calibration, where the page has no screen that says where to go.
    """

    def __init__(self, walker):
        self.walker = walker
        self.clients = set()
        self.screen = None       # the page's newest screen
        self.screens = 0
        self.script = None       # callable(t) -> screen dict, or None to follow the page
        self.listeners = []      # callables(screen, t): a test watching the page's screens
        self.t = 0.0

    async def handler(self, request):
        ws = web.WebSocketResponse(heartbeat=None)
        await ws.prepare(request)
        self.clients.add(ws)
        log.info("walker link: page joined")
        try:
            async for msg in ws:
                if msg.type != WSMsgType.TEXT:
                    continue
                try:
                    screen = json.loads(msg.data).get("screen")
                except (ValueError, AttributeError):
                    continue
                if isinstance(screen, dict):
                    self.see(screen)
        finally:
            self.clients.discard(ws)
            log.info("walker link: page left")
            if not self.clients:   # the page has gone (reloading, closed): the person sees no guidance
                self.see({"mode": "blank", "ok": False, "q": 0})
        return ws

    def see(self, screen):
        self.screen = screen
        self.screens += 1
        if self.script is None:
            self.walker.see(screen, self.t)
        for f in list(self.listeners):
            f(screen, self.t)

    async def tick(self, t):
        """After each receiver step: the scripted screen if any, and any button press to send."""
        self.t = t
        if self.script is not None:
            sc = self.script(t)
            if sc is not None:
                self.walker.see(sc, t)
        intent = self.walker.intent
        if intent and self.script is None:
            text = json.dumps({"walker": intent, "step": self.walker.intent_step})
            for ws in list(self.clients):
                try:
                    await ws.send_str(text)
                except (ConnectionError, RuntimeError):
                    self.clients.discard(ws)

    def app(self):
        a = web.Application()
        a.router.add_get("/sim", self.handler)
        return a


class FakeReceiver:
    def __init__(self, rover, rate_hz=10.0, summary_every=5.0, link=None):
        self.rover = rover
        self.period = 1.0 / rate_hz
        self.summary_every = summary_every
        self.busy = False
        self.clients = 0
        self.nmea_bytes = 0
        self.max_fix = 0
        self.link = link         # WalkerLink, when a simulated person carries the receiver
        self.on_tick = []        # callables(t): a test recording what happened each step
        self.t0 = None           # simulated time runs on across firmware reconnects
        self.writer = None

    def close(self):
        """Hang up the UART, as unplugging the receiver would."""
        if self.writer:
            self.writer.close()

    async def handle(self, reader, writer):
        if self.busy:  # a UART has one end
            writer.close()
            return
        self.busy = True
        self.clients += 1
        self.writer = writer
        log.info("receiver: firmware connected")
        if self.t0 is None:
            self.t0 = time.monotonic()
        start = self.t0

        async def send():
            next_tick = time.monotonic()
            last_summary = next_tick
            while True:
                now = time.monotonic()
                text, _ = self.rover.step(now - start, now=now)
                self.max_fix = max(self.max_fix, self.rover.quality)
                if self.link:
                    await self.link.tick(now - start)
                for f in self.on_tick:
                    f(now - start)
                if text:
                    data = text.encode("ascii")
                    writer.write(data)
                    self.nmea_bytes += len(data)
                    await writer.drain()
                if self.summary_every and now - last_summary >= self.summary_every:
                    log.info("receiver: %s", self.rover.summary())
                    last_summary = now
                next_tick += self.period
                delay = next_tick - time.monotonic()
                if delay < 0:  # fell behind (PC busy): skip ahead rather than burst
                    next_tick, delay = time.monotonic(), 0.0
                await asyncio.sleep(delay)

        sender = asyncio.create_task(send())
        try:
            while True:
                data = await reader.read(4096)
                if not data:
                    break
                self.rover.receive_rtcm(data)
        except ConnectionError:
            pass
        finally:
            sender.cancel()
            writer.close()
            self.busy = False
            log.info("receiver: firmware disconnected")

    def result(self):
        p = self.rover.parser
        return {"rtcm_bytes": p.bytes, "frames": p.frames, "bad_crc": p.bad_crc, "stray_bytes": p.skipped,
                "types": {str(k): v for k, v in sorted(p.types.items())}, "fix_now": self.rover.quality,
                "best_fix": self.max_fix, "nmea_bytes": self.nmea_bytes}


async def serve(receiver, host="127.0.0.1", port=5600):
    server = await asyncio.start_server(receiver.handle, host, port)
    return server


def add_cli(sub):
    r = sub.add_parser("receiver", help="fake LG290P on a TCP port, for the firmware's PC build")
    r.add_argument("--host", default="127.0.0.1")
    r.add_argument("--port", type=int, default=5600)
    r.add_argument("--path", choices=("line", "rect", "pitch", "walk"), default="rect",
                   help="walk = a simulated person who follows the pitch page (needs --sim-port)")
    r.add_argument("--mode", choices=MODES, default="realistic")
    r.add_argument("--origin", default="52.0,-2.0", help="LAT,LON of the path start")
    r.add_argument("--heading", type=float, default=0.0, help="compass direction of the path's y axis")
    r.add_argument("--sim-port", type=int, default=8766,
                   help="with --path walk: the walker's side channel, ws://HOST:PORT/sim")
    r.add_argument("--seconds", type=float, default=0, help="stop after this long (0 = run until Ctrl+C)")
    r.add_argument("--seed", type=int)
    r.set_defaults(func=run)


async def run(args):
    lat, lon = (float(v) for v in args.origin.split(","))
    link = runner = None
    if args.path == "walk":
        from .walker import Walker
        path = Walker(seed=args.seed)
        link = WalkerLink(path)
    else:
        path = paths.by_name(args.path)
    rover = Rover(path, origin=Origin(lat, lon, 50.0), heading=args.heading, mode=args.mode, mtu=0,
                  seed=args.seed)
    receiver = FakeReceiver(rover, link=link)
    server = await serve(receiver, args.host, args.port)
    log.info("fake receiver on %s:%d (mode %s). Point the firmware's UART here.", args.host, args.port, args.mode)
    if link:
        runner = web.AppRunner(link.app())
        await runner.setup()
        await web.TCPSite(runner, args.host, args.sim_port).start()
        log.info("walker side channel: ws://%s:%d/sim (open the page with ?sim=ws://%s:%d/sim)",
                 args.host, args.sim_port, args.host, args.sim_port)
    try:
        if args.seconds:
            await asyncio.sleep(args.seconds)
        else:
            await asyncio.Event().wait()
    finally:
        server.close()
        if runner:
            await runner.cleanup()
        print("RESULT " + json.dumps(receiver.result()))
    return 0
