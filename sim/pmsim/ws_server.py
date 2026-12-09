"""No-Bluetooth transport: the same protocol over a WebSocket, plus the test pages.

    GET  /                     the test client page (web/index.html)
    GET  /browser-check.html   the caster reachability test page
    WS   /rover                NMEA text frames and Status binary frames out, RTCM binary frames in.
                               Simulator only: the pitch page sends its screen as JSON text, for
                               the walker, and gets {"walker": ...} button presses back
    WS   /corrections          RTCM3 for the page to forward: fake frames, or a real caster
"""

import asyncio
import logging
from pathlib import Path

from aiohttp import WSMsgType, web

from . import rtcm

log = logging.getLogger("pmsim")
WEB_DIR = Path(__file__).resolve().parents[1] / "web"
HUB = web.AppKey("hub", object)
NTRIP = web.AppKey("ntrip", dict)


class WsSink:
    def __init__(self, ws):
        self.ws = ws

    async def send_nmea(self, data):
        await self.ws.send_str(data.decode("ascii"))

    async def send_status(self, data):
        await self.ws.send_bytes(data)

    async def send_sim(self, text):
        """Simulator only, never on Bluetooth: a JSON text frame such as {"walker": "record", "step": null}."""
        await self.ws.send_str(text)


async def rover_ws(request):
    hub = request.app[HUB]
    ws = web.WebSocketResponse(heartbeat=10)
    await ws.prepare(request)
    peer = request.remote
    sink = WsSink(ws)
    hub.add(sink)
    log.info("WebSocket client connected from %s", peer)
    try:
        async for msg in ws:
            if msg.type == WSMsgType.BINARY:
                hub.rtcm_in(msg.data, source=f"ws {peer}")
            elif msg.type == WSMsgType.TEXT:   # simulator only: the pitch page's screen, for the walker
                hub.screen_in(msg.data)
            elif msg.type == WSMsgType.ERROR:
                break
    finally:
        hub.remove(sink)
        log.info("WebSocket client %s left", peer)
    return ws


async def fake_feed(ws):
    second = 0
    while True:
        await ws.send_bytes(rtcm.fake_epoch(second))
        second += 1
        await asyncio.sleep(1.0)


async def ntrip_feed(ws, cfg):
    from .ntrip import stream
    async for chunk in stream(**cfg):
        await ws.send_bytes(chunk)


async def corrections_ws(request):
    """Feeds RTCM to the test page, which forwards it to the rover like the real app will."""
    ws = web.WebSocketResponse(heartbeat=10)
    await ws.prepare(request)
    cfg = request.app.get(NTRIP)
    if cfg:
        log.info("corrections: relaying %s/%s to the test page", cfg["host"], cfg["mount"])
        feed = asyncio.create_task(ntrip_feed(ws, cfg))
    else:
        log.info("corrections: sending fake RTCM to the test page")
        feed = asyncio.create_task(fake_feed(ws))
    reader = asyncio.create_task(_drain(ws))   # ends when the page closes the socket
    done, _ = await asyncio.wait({feed, reader}, return_when=asyncio.FIRST_COMPLETED)
    feed.cancel()
    reader.cancel()
    if feed in done and not feed.cancelled() and feed.exception():
        log.warning("corrections feed stopped: %s", feed.exception())
        await ws.close(message=str(feed.exception())[:120].encode())
    return ws


async def _drain(ws):
    async for _ in ws:
        pass


def make_app(hub, ntrip=None):
    app = web.Application()
    app[HUB] = hub
    if ntrip:
        app[NTRIP] = ntrip

    async def index(_):
        return web.FileResponse(WEB_DIR / "index.html")

    app.router.add_get("/", index)
    app.router.add_get("/rover", rover_ws)
    app.router.add_get("/corrections", corrections_ws)
    app.router.add_static("/", WEB_DIR)
    return app


async def serve(hub, host="0.0.0.0", port=8765, ntrip=None):
    runner = web.AppRunner(make_app(hub, ntrip))
    await runner.setup()
    site = web.TCPSite(runner, host, port)
    await site.start()
    log.info("WebSocket rover on ws://%s:%d/rover, test page on http://localhost:%d/", host, port, port)
    return runner
