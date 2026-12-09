"""The fake NTRIP caster and the fake LG290P receiver used by the firmware's PC build."""

import asyncio
import base64

from pmsim import ntrip, nmea, paths, rtcm
from pmsim.caster import FakeCaster, serve as serve_caster
from pmsim.engine import Rover
from pmsim.receiver import FakeReceiver, serve as serve_receiver

USER = "someone@example.com"


def _auth(user=USER, password="none"):
    return "Authorization: Basic " + base64.b64encode(f"{user}:{password}".encode()).decode()


async def _caster(**kw):
    caster = FakeCaster(mounts=["TEST"], **kw)
    server = await serve_caster(caster, "127.0.0.1", 0)
    return caster, server, server.sockets[0].getsockname()[1]


async def _ask(port, request, read_for=0.0):
    reader, writer = await asyncio.open_connection("127.0.0.1", port)
    writer.write(request.encode())
    await writer.drain()
    data = b""
    loop = asyncio.get_running_loop()
    end = loop.time() + read_for
    while True:
        timeout = max(0.05, end - loop.time()) if read_for else 2
        try:
            chunk = await asyncio.wait_for(reader.read(4096), timeout)
        except asyncio.TimeoutError:
            break
        if not chunk:
            break
        data += chunk
        if read_for and loop.time() >= end:
            break
    writer.close()
    return data


def _dechunk(body):
    out, i = b"", 0
    while True:
        j = body.index(b"\r\n", i)
        size = int(body[i:j].split(b";")[0], 16)
        if size == 0:
            return out
        out += body[j + 2:j + 2 + size]
        i = j + 2 + size + 2
        if i >= len(body):
            return out


def test_caster_v1_streams_with_icy_reply():
    async def go():
        caster, server, port = await _caster()
        try:
            data = await _ask(port, ntrip.request_bytes("x", "TEST", USER, "none").decode(), read_for=1.5)
        finally:
            server.close()
        assert data.startswith(b"ICY 200 OK\r\n")
        p = rtcm.Parser()
        p.feed(data[len(b"ICY 200 OK\r\n"):])
        assert p.frames >= 5 and p.bad_crc == 0 and p.skipped == 0
        assert caster.connections[0]["result"] == "streaming" and caster.bad_requests == 0
    asyncio.run(go())


def test_caster_v2_chunked():
    async def go():
        caster, server, port = await _caster()
        req = (f"GET /TEST HTTP/1.1\r\nHost: x\r\nNtrip-Version: Ntrip/2.0\r\n{_auth()}\r\n"
               f"Ntrip-GGA: $GNGGA,1*00\r\n\r\n")
        try:
            data = await _ask(port, req, read_for=1.5)
        finally:
            server.close()
        head, body = data.split(b"\r\n\r\n", 1)
        assert head.startswith(b"HTTP/1.1 200 OK") and b"Transfer-Encoding: chunked" in head
        p = rtcm.Parser()
        p.feed(_dechunk(body))
        assert p.frames >= 5 and p.bad_crc == 0
        assert caster.connections[0]["version"] == 2 and caster.gga_lines == 1
    asyncio.run(go())


def test_caster_refusals():
    async def go():
        caster, server, port = await _caster()
        try:
            wrong = await _ask(port, f"GET /TEST HTTP/1.0\r\n{_auth(password='x')}\r\n\r\n")
            unknown = await _ask(port, f"GET /NOPE HTTP/1.0\r\n{_auth()}\r\n\r\n")
            nonsense = await _ask(port, "OPTIONS /TEST HTTP/1.1\r\n\r\n")
        finally:
            server.close()
        assert wrong.startswith(b"HTTP/1.1 401")
        assert unknown.startswith(b"SOURCETABLE 200 OK") and b"STR;TEST;" in unknown
        assert nonsense.startswith(b"HTTP/1.1 400") and caster.bad_requests == 1
    asyncio.run(go())


def test_caster_drops_streams():
    async def go():
        caster, server, port = await _caster(drop_after=1.0)
        try:
            data = await _ask(port, f"GET /TEST HTTP/1.0\r\n{_auth()}\r\n\r\n", read_for=4)
        finally:
            server.close()
        assert data.startswith(b"ICY 200 OK")
        assert caster.connections[-1]["result"].startswith("dropped")
    asyncio.run(go())


def test_receiver_streams_nmea_and_counts_rtcm():
    async def go():
        rover = Rover(paths.rectangle(), mode="realistic", seed=1, mtu=0)
        recv = FakeReceiver(rover, summary_every=0)
        server = await serve_receiver(recv, "127.0.0.1", 0)
        port = server.sockets[0].getsockname()[1]
        reader, writer = await asyncio.open_connection("127.0.0.1", port)
        try:
            good = rtcm.fake_epoch(0) + rtcm.fake_epoch(1)  # 6 + 4 frames
            bad = bytearray(rtcm.frame(1077, bytes(50)))
            bad[10] ^= 1
            writer.write(good[:100])
            writer.write(good[100:] + bytes(bad))
            await writer.drain()
            text, split = b"", nmea.LineSplitter()
            loop = asyncio.get_running_loop()
            end = loop.time() + 1.2
            while loop.time() < end:
                text += await asyncio.wait_for(reader.read(4096), 1)
            lines = split.feed(text.decode())
        finally:
            writer.close()
            server.close()
        assert sum("GGA" in x for x in lines) >= 10
        r = recv.result()
        assert r["frames"] == 10 and r["bad_crc"] == 1 and r["rtcm_bytes"] == len(good) + len(bad)
    asyncio.run(go())
