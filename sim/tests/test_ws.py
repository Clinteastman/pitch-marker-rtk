"""End to end over the WebSocket transport: what a phone page would see."""

import asyncio
import json

import aiohttp
from aiohttp import web

from pmsim import nmea, paths, protocol, rtcm
from pmsim.engine import Rover
from pmsim.hub import Hub
from pmsim.ws_server import make_app


async def _start(mtu=185):
    rover = Rover(paths.rectangle(), mode="realistic", seed=7, mtu=mtu)
    hub = Hub(rover, summary_every=999)
    runner = web.AppRunner(make_app(hub))
    await runner.setup()
    site = web.TCPSite(runner, "127.0.0.1", 0)
    await site.start()
    port = site._server.sockets[0].getsockname()[1]
    task = asyncio.create_task(hub.run())
    return rover, hub, runner, task, f"http://127.0.0.1:{port}"


def test_phone_page_flow():
    async def go():
        rover, hub, runner, task, base = await _start()
        try:
            async with aiohttp.ClientSession() as s:
                # the test page is served
                async with s.get(base + "/") as r:
                    assert r.status == 200 and "PitchRTK" in await r.text()
                async with s.ws_connect(base + "/rover") as ws, s.ws_connect(base + "/corrections") as corr:
                    lines, statuses, split = [], [], nmea.LineSplitter()
                    # take 3 s of fake corrections and forward them in MTU-sized chunks
                    for _ in range(3):
                        msg = await asyncio.wait_for(corr.receive(), 3)
                        for part in protocol.chunks(msg.data, 185):
                            await ws.send_bytes(part)
                    # one oversize write must be refused
                    await ws.send_bytes(rtcm.frame(1077, bytes(400)))
                    loop = asyncio.get_running_loop()
                    end = loop.time() + 1.5
                    while loop.time() < end:
                        msg = await asyncio.wait_for(ws.receive(), 2)
                        if msg.type == aiohttp.WSMsgType.TEXT:
                            lines += split.feed(msg.data)
                        elif msg.type == aiohttp.WSMsgType.BINARY:
                            statuses.append(protocol.Status.unpack(msg.data))
            ggas = [nmea.parse(x) for x in lines if "GGA" in x]
            assert len(ggas) >= 10                          # about 10 Hz
            assert statuses and statuses[-1].rtcm_bytes > 3000 and statuses[-1].mtu == 185
            assert rover.parser.frames == 14 and rover.parser.bad_crc == 0
            assert hub.oversize == 1
        finally:
            task.cancel()
            await runner.cleanup()

    asyncio.run(go())


def test_walker_takes_the_pitch_page_screen_and_asks_for_buttons():
    """Simulator only: the pitch page sends its screen as JSON text, the walker answers with a button press."""
    from pmsim.walker import Walker

    async def go():
        walker = Walker(start=(0.0, 0.0), seed=1)
        rover = Rover(walker, mode="fixed", seed=1)
        hub = Hub(rover, summary_every=999)
        runner = web.AppRunner(make_app(hub))
        await runner.setup()
        site = web.TCPSite(runner, "127.0.0.1", 0)
        await site.start()
        port = site._server.sockets[0].getsockname()[1]
        task = asyncio.create_task(hub.run())
        screen = {"mode": "setup", "ok": True, "q": 4, "step": 0, "setupIdx": 0, "setupPt": [0, 0], "paint": False}
        try:
            async with aiohttp.ClientSession() as s:
                async with s.get(f"http://127.0.0.1:{port}/pitch.html") as r:
                    assert r.status == 200 and "guidance.js" in await r.text()
                async with s.ws_connect(f"http://127.0.0.1:{port}/rover") as ws:
                    await ws.send_str("not json")          # ignored, must not break anything
                    got = None
                    loop = asyncio.get_running_loop()
                    end = loop.time() + 8
                    while loop.time() < end and not got:
                        await ws.send_str(json.dumps({"screen": screen}))
                        msg = await asyncio.wait_for(ws.receive(), 2)
                        if msg.type == aiohttp.WSMsgType.TEXT and msg.data.startswith("{"):
                            got = msg.data
            assert walker.screens
            assert json.loads(got) == {"walker": "record", "step": None}
        finally:
            task.cancel()
            await runner.cleanup()

    asyncio.run(go())
