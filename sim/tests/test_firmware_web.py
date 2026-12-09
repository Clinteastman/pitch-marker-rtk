"""End to end over Wi-Fi: the firmware core built for the PC (firmware/host) serves
the phone page and the /rover WebSocket, exactly as the ESP32 does. A WebSocket
client here plays the phone. Skipped if that build is not there.
"""

import asyncio
import gzip
import json
import socket
import struct
import sys
from pathlib import Path

import aiohttp
import pytest

from pmsim import nmea, paths, rtcm
from pmsim.caster import FakeCaster, serve as serve_caster
from pmsim.engine import Rover
from pmsim.receiver import FakeReceiver, serve as serve_receiver

BUILD = Path(__file__).resolve().parents[2] / "firmware" / "host" / "build"
EXE = BUILD / ("pmrover_host.exe" if sys.platform == "win32" else "pmrover_host")

pytestmark = pytest.mark.skipif(not EXE.exists(), reason="firmware host build not found (see firmware/README.md)")


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


async def wait_for_http(base, timeout=10):
    async with aiohttp.ClientSession() as session:
        for _ in range(int(timeout * 10)):
            try:
                async with session.get(base + "/status.json") as r:
                    if r.status == 200:
                        return
            except aiohttp.ClientError:
                pass
            await asyncio.sleep(0.1)
    raise AssertionError("the host build never started serving")


def test_firmware_web_page_and_websocket():
    async def go():
        receiver = FakeReceiver(Rover(paths.rectangle(), mode="fixed", seed=4, mtu=0), summary_every=0)
        caster = FakeCaster(mounts=["TEST"])
        rserver = await serve_receiver(receiver, "127.0.0.1", 0)
        cserver = await serve_caster(caster, "127.0.0.1", 0)
        rport = rserver.sockets[0].getsockname()[1]
        cport = cserver.sockets[0].getsockname()[1]
        http = free_port()
        base = f"http://127.0.0.1:{http}"
        proc = await asyncio.create_subprocess_exec(
            str(EXE), "--receiver", f"127.0.0.1:{rport}", "--seconds", "12", "--http", str(http),
            stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT)
        try:
            await wait_for_http(base)
            async with aiohttp.ClientSession(auto_decompress=False) as session:
                # The page, gzipped from sim/web at build time.
                async with session.get(base + "/") as r:
                    assert r.status == 200 and r.headers["Content-Encoding"] == "gzip"
                    page = gzip.decompress(await r.read())
                    assert page == (Path(__file__).resolve().parents[1] / "web" / "index.html").read_bytes()

                # No settings yet: the setup page fills them in, as on a new rover.
                form = {"ssid": "PhoneHotspot", "pass": "test-hotspot-pass", "host": "127.0.0.1",
                        "port": str(cport), "mount": "TEST", "user": "someone@example.com", "ntrip": "1"}
                async with session.post(base + "/setup", data=form) as r:
                    html = await r.text()
                    assert r.status == 200 and "Saved." in html
                    assert "test-hotspot-pass" not in html and "someone@example.com" not in html

                # /corrections: opens, then closes normally with the reason.
                async with session.ws_connect(base.replace("http", "ws") + "/corrections") as ws:
                    msg = await ws.receive(timeout=5)
                    assert msg.type in (aiohttp.WSMsgType.CLOSE, aiohttp.WSMsgType.CLOSED)
                    assert ws.close_code == 1000

                # /rover: NMEA text and Status binary, and RTCM in.
                lines, statuses = [], []
                async with session.ws_connect(base.replace("http", "ws") + "/rover") as ws:
                    sent = rtcm.fake_epoch(7)
                    await ws.send_bytes(sent)
                    buf = ""
                    loop = asyncio.get_running_loop()
                    end = loop.time() + 5
                    while loop.time() < end:
                        try:
                            msg = await ws.receive(timeout=1)
                        except asyncio.TimeoutError:
                            continue
                        if msg.type == aiohttp.WSMsgType.TEXT:
                            buf += msg.data
                            *done, buf = buf.split("\n")
                            lines += [x.strip() for x in done if x.strip()]
                        elif msg.type == aiohttp.WSMsgType.BINARY:
                            statuses.append(msg.data)
                        else:
                            break

                async with session.get(base + "/status.json") as r:
                    status = json.loads(await r.read())
        finally:
            out, _ = await asyncio.wait_for(proc.communicate(), 30)
            rserver.close()
            cserver.close()
        text = out.decode()
        assert proc.returncode == 0, text
        assert "someone@example.com" not in text and "test-hotspot-pass" not in text
        result = json.loads(text.split("RESULT ", 1)[1].splitlines()[0])

        # About 10 GGA a second, every sentence whole and valid.
        ggas = [x for x in lines if x.startswith("$GNGGA")]
        assert len(ggas) >= 40, len(ggas)
        for x in lines:
            nmea.parse(x)  # raises on a bad checksum
        # Status records: version 2, 20 bytes, no MTU limit on a WebSocket.
        assert len(statuses) >= 3
        assert all(len(s) == 20 and s[0] == 2 for s in statuses)
        assert struct.unpack_from("<H", statuses[-1], 10)[0] == 0
        # The RTCM the "phone" sent reached the receiver (Wi-Fi NTRIP was also running).
        assert result["ws_rtcm_bytes"] == len(sent)
        assert result["setup_saves"] == 1
        assert status["wifi"] == "connected" and status["ntrip"] == "streaming"
        assert "test-hotspot-pass" not in json.dumps(status) and "someone@example.com" not in json.dumps(status)
        got = receiver.result()
        assert got["bad_crc"] == 0 and got["rtcm_bytes"] >= result["ntrip_bytes"]
    asyncio.run(go())
