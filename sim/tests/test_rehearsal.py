"""The dress rehearsal's parts: fault hooks, the walker's side channel, the Wi-Fi relay,
and (when Playwright, Chrome and the firmware host build are here) the page in a real
browser getting its link back by itself and carrying on after a reload."""

import argparse
import asyncio
import base64
import json
import time

import aiohttp
import pytest

from pmsim import nmea, paths, rehearsal, rtcm
from pmsim.caster import FakeCaster, serve as serve_caster
from pmsim.engine import Rover
from pmsim.receiver import WalkerLink
from pmsim.walker import Walker



def _auth(user="someone@example.com", password="none"):
    return "Authorization: Basic " + base64.b64encode(f"{user}:{password}".encode()).decode()


def test_rover_force_holds_the_fix_down_then_lets_go():
    rover = Rover(paths.line(), mode="fixed", seed=1, mtu=0)
    assert rover.step(0.0, now=100.0)[1].fix == nmea.RTK_FIXED
    rover.force(nmea.GPS, 1.0, now=100.0)
    text, st = rover.step(0.5, now=100.5)
    assert st.fix == nmea.GPS and text.split(",")[6] == "1"
    assert rover.step(1.2, now=101.2)[1].fix == nmea.RTK_FIXED


def test_rover_force_goes_by_how_good_the_fix_is_not_the_nmea_number():
    # RTK float is 5 and fixed is 4 in NMEA, but float is the worse of the two
    rover = Rover(paths.line(), mode="fixed", seed=1, mtu=0)
    rover.force(nmea.RTK_FLOAT, 1.0, now=100.0)
    assert rover.step(0.5, now=100.5)[1].fix == nmea.RTK_FLOAT
    rover = Rover(paths.line(), mode="float", seed=1, mtu=0)
    rover.force(nmea.RTK_FIXED, 1.0, now=100.0)
    assert rover.step(0.5, now=100.5)[1].fix == nmea.RTK_FLOAT


def test_caster_faults_need_the_fake_caster_and_are_refused_before_the_run():
    def problem(caster, faults):
        return rehearsal.faults_problem(argparse.Namespace(caster=caster, faults=faults))
    assert problem("fake", "all") is None
    assert problem("rtk2go", "") is None
    assert problem("rtk2go", "fix-loss,ws-drop,ws-freeze,reload") is None
    assert "caster-drop, corr-stall" in problem("rtk2go", "all")
    assert "corr-stall" in problem("rtk2go", "fix-loss,corr-stall")
    assert "unknown fault wifi" in problem("fake", "wifi")
    assert asyncio.run(rehearsal.run_cli(argparse.Namespace(caster="rtk2go", faults="caster-drop"))) == 2


def test_caster_drop_now_and_stall():
    async def go():
        caster = FakeCaster(mounts=["TEST"])
        server = await serve_caster(caster, "127.0.0.1", 0)
        port = server.sockets[0].getsockname()[1]
        reader, writer = await asyncio.open_connection("127.0.0.1", port)
        writer.write(f"GET /TEST HTTP/1.0\r\nUser-Agent: NTRIP test\r\n{_auth()}\r\n\r\n".encode())
        await writer.drain()
        assert (await asyncio.wait_for(reader.readuntil(b"\r\n"), 5)) == b"ICY 200 OK\r\n"
        parser = rtcm.Parser()
        parser.feed(await asyncio.wait_for(reader.read(4096), 3))
        assert parser.frames > 0
        # stall: the connection stays open but nothing comes for the stall
        caster.stall(2.0)
        await asyncio.sleep(1.2)   # anything already sent has arrived by now
        while True:
            try:
                await asyncio.wait_for(reader.read(4096), 0.05)
            except asyncio.TimeoutError:
                break
        t0 = time.monotonic()
        data = await asyncio.wait_for(reader.read(4096), 5)
        assert data and time.monotonic() - t0 > 0.4
        # drop_now: this stream ends; a new one is served as usual
        caster.drop_now()
        rest = b""
        while True:
            chunk = await asyncio.wait_for(reader.read(4096), 5)
            if not chunk:
                break
            rest += chunk
        assert "dropped by the test" in [c["result"] for c in caster.connections]
        writer.close()
        r2, w2 = await asyncio.open_connection("127.0.0.1", port)
        w2.write(f"GET /TEST HTTP/1.0\r\n{_auth()}\r\n\r\n".encode())
        assert (await asyncio.wait_for(r2.readuntil(b"\r\n"), 5)) == b"ICY 200 OK\r\n"
        w2.close()
        server.close()
    asyncio.run(go())


def test_walker_link_carries_screens_and_button_presses():
    async def go():
        walker = Walker(seed=1)
        link = WalkerLink(walker)
        runner = aiohttp.web.AppRunner(link.app())
        await runner.setup()
        site = aiohttp.web.TCPSite(runner, "127.0.0.1", 0)
        await site.start()
        port = site._server.sockets[0].getsockname()[1]
        async with aiohttp.ClientSession() as session:
            async with session.ws_connect(f"ws://127.0.0.1:{port}/sim") as ws:
                screen = {"mode": "setup", "setupPt": [-3.0, -14.0], "setupIdx": 0, "ok": True, "step": 0}
                await ws.send_str(json.dumps({"screen": screen}))
                await ws.send_str("not json")                       # ignored
                for _ in range(50):
                    if link.screens:
                        break
                    await asyncio.sleep(0.02)
                assert link.screen == screen and walker.screens
                walker.intent, walker.intent_step = "next", 7          # the person wants Next on step 7
                await link.tick(1.0)
                msg = await ws.receive_str(timeout=2)
                assert json.loads(msg) == {"walker": "next", "step": 7}
                # a test steering the walker itself: the page's screens are kept, not followed
                link.script = lambda t: {"mode": "setup", "setupPt": [0.0, 0.0], "setupIdx": 0, "ok": True, "step": 0}
                await link.tick(1.1)
                assert walker.screens[-1][1]["setupPt"] == [0.0, 0.0]
                link.script = None
            for _ in range(50):                                     # the page went away: a blank screen
                if link.screen.get("mode") == "blank":
                    break
                await asyncio.sleep(0.02)
            assert link.screen == {"mode": "blank", "ok": False, "q": 0}
        await runner.cleanup()
    asyncio.run(go())


def test_cut_proxy_drops_links_and_refuses_for_a_while():
    async def go():
        async def echo(reader, writer):
            while data := await reader.read(1024):
                writer.write(data)
                await writer.drain()
            writer.close()
        backend = await asyncio.start_server(echo, "127.0.0.1", 0)
        proxy = rehearsal.CutProxy(backend.sockets[0].getsockname()[1])
        front = await asyncio.start_server(proxy.handle, "127.0.0.1", 0)
        port = front.sockets[0].getsockname()[1]
        r, w = await asyncio.open_connection("127.0.0.1", port)
        w.write(b"hello")
        assert await asyncio.wait_for(r.read(5), 2) == b"hello"
        proxy.cut(0.5)
        with pytest.raises((ConnectionError, asyncio.IncompleteReadError, AssertionError)):
            data = await asyncio.wait_for(r.read(5), 2)
            assert data          # an empty read (closed) counts too
        r2, w2 = await asyncio.open_connection("127.0.0.1", port)   # refused while down
        assert await asyncio.wait_for(r2.read(5), 2) == b""
        await asyncio.sleep(0.6)
        r3, w3 = await asyncio.open_connection("127.0.0.1", port)
        w3.write(b"again")
        assert await asyncio.wait_for(r3.read(5), 2) == b"again"
        # freeze: nothing through, nothing closed; the link open at the time stays dead after it
        proxy.freeze(0.5)
        w3.write(b"lost")
        with pytest.raises(asyncio.TimeoutError):
            await asyncio.wait_for(r3.read(4), 0.3)
        r4, w4 = await asyncio.open_connection("127.0.0.1", port)   # hangs until the freeze ends
        w4.write(b"later")
        assert await asyncio.wait_for(r4.read(5), 2) == b"later"
        w3.write(b"still")
        with pytest.raises(asyncio.TimeoutError):
            await asyncio.wait_for(r3.read(5), 0.3)
        w3.close()
        w4.close()
        front.close()
        backend.close()
    asyncio.run(go())


def test_truth_counts_paint_laid_twice():
    class R:
        def __init__(self):
            self.on_tick = []
            self.rover = None
    walker = Walker(seed=1)
    link = WalkerLink(walker)
    truth = rehearsal.Truth(R(), link)
    truth.geoms = {3: {"title": "x", "len": 10.0, "runs": [[0, 10]], "from": [0, 0], "to": [10, 0]}}
    truth.strokes = {3: [[(0, 0, True), (4, 0, True)], [(3, 0.01, True), (6, 0, True)], [(6, 0.5, True), (8, 0.5, True)]]}
    assert truth.twice(3) == 100        # 3 to 4 m painted twice; the stroke 50 cm off the line does not count


def _browser_ready():
    if not rehearsal.EXE.exists():
        return "firmware host build not found (see firmware/README.md)"
    try:
        import playwright  # noqa: F401
    except ImportError:
        return "Playwright not installed (pip install -r requirements-rehearsal.txt)"
    return None


@pytest.mark.skipif(_browser_ready() is not None, reason=_browser_ready() or "")
def test_page_reconnects_by_itself_and_carries_on_after_a_reload(tmp_path):
    """The page fixes from the dress rehearsal, in a real browser against the firmware host:
    the WebSocket comes back with no tap after the Wi-Fi drops, or goes silent without closing,
    and a reload reconnects and is back at the same step of the job with the same setup."""
    args = argparse.Namespace(name="test", caster="fake", mount="TEST", setup="pegs", faults="", minutes=3,
                              size="", heading=37.0, place_turn=37.0, wheel_fwd=0.0, wheel_side=0.0, seed=3,
                              viewport="390x844", browser="chrome", headed=False, out=str(tmp_path), exe=None)

    async def go():
        rh = rehearsal.Rehearsal(args)
        await rh.start_parts()
        try:
            try:
                await rh.open_page()
            except Exception as e:   # no Chrome here: try Playwright's own Chromium, else skip
                args.browser = ""
                try:
                    await rh.open_page()
                except Exception:
                    pytest.skip(f"no browser for Playwright: {e}")
            await rh.connect()
            await rehearsal.wait_until(lambda: rh.link.screen and rh.link.screen.get("q") == 4, 60, what="RTK fixed")
            # set the pitch up where the rover stands and go to step 6, as if part way through the job
            await rh.js("(() => { session.usePlacement({origin: livePos(), heading: 37}); for (let i = 0; i < 6; i++) session.next(); update(); })()")
            assert await rh.js("session.index") == 6
            await rh.js("saveJob()")

            rh.proxy.cut(3.0)                       # the hotspot blinks
            await rehearsal.wait_until(lambda: rh.link.screen and not rh.link.screen.get("ok"), 5, what="link lost")
            assert await rh.page.text_content("#fix") == "LINK LOST"
            await asyncio.sleep(3.5)
            for _ in range(80):                     # back by itself, nothing pressed
                if await rh.js("!!wsLink") and rh.link.screen.get("ok"):
                    break
                await asyncio.sleep(0.1)
            assert await rh.js("!!wsLink")
            assert await rh.js("session.index") == 6

            rh.proxy.freeze(4.0)                    # Wi-Fi gone without a word: the old socket never closes
            await rehearsal.wait_until(lambda: not rh.link.screen.get("ok"), 5, what="positions stop")
            await asyncio.sleep(4.5)
            for _ in range(100):                    # the watchdog gives up on it and connects again
                if await rh.js("!!wsLink") and rh.link.screen.get("ok"):
                    break
                await asyncio.sleep(0.1)
            assert rh.link.screen.get("ok"), "no guidance after the link went silent"
            assert "silent" in (await rh.page.text_content("#link")) or await rh.js("!!wsLink")

            await rh.page.reload()
            for _ in range(80):
                if await rh.js("!!wsLink"):
                    break
                await asyncio.sleep(0.1)
            assert await rh.js("!!wsLink"), "the page did not reconnect after the reload"
            assert await rh.js("session.index") == 6
            assert await rh.js("!!(session.frame && session.frame.placed)")
            assert "Carried on" in (await rh.page.text_content("#note"))
        finally:
            await rh.browser.close() if hasattr(rh, "browser") else None
            await rh.pw.stop() if hasattr(rh, "pw") else None
            await rh.stop_parts()
    asyncio.run(go())
