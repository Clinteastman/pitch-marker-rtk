"""Fake NTRIP caster, so the firmware's NTRIP client can be tested without RTK2go.

It answers like a real caster:
- NTRIP v1 (no Ntrip-Version header): "ICY 200 OK", then raw RTCM3.
- NTRIP v2 ("Ntrip-Version: Ntrip/2.0"): "HTTP/1.1 200 OK" with chunked transfer
  encoding, one chunk per second.
- Wrong or missing login: "HTTP/1.1 401 Unauthorized". Unknown mountpoint, or "/":
  the sourcetable. Anything that is not a proper GET: "400" and the connection
  is dropped, as RTK2go does with requests it calls nonsense. Those are counted,
  so a test can prove the client never sends one.

The RTCM is fake (valid framing and CRC, random content) at about 1.4 KB/s.
--drop-after cuts every stream after that many seconds, to test reconnecting.
A test can also cut the streams now (drop_now) or hold the data back for a
while with the connection left open (stall), as a caster that hangs would.
"""

import asyncio
import base64
import json
import logging
import time

from . import rtcm

log = logging.getLogger("pmsim")

MAX_HEAD = 4096


class FakeCaster:
    def __init__(self, mounts=("TEST",), user="someone@example.com", password="none", drop_after=0.0,
                 icy_blank_line=False):
        self.mounts = set(mounts)
        self.user = user
        self.password = password
        self.drop_after = drop_after
        self.icy_blank_line = icy_blank_line
        self.started = time.monotonic()
        self.connections = []   # one dict per request: at, mount, version, result
        self.bad_requests = 0
        self.gga_lines = 0
        self.bytes_sent = 0
        self.kicks = 0           # drop_now() count: streams started before the last one end
        self.stall_until = 0.0   # monotonic time: no data until then, the connection left open

    def drop_now(self):
        """Cut every stream that is running now (new ones are served as usual)."""
        self.kicks += 1

    def stall(self, seconds):
        """Send nothing for `seconds`, keeping every connection open."""
        self.stall_until = time.monotonic() + seconds

    def sourcetable(self):
        rows = [f"STR;{m};Fake;RTCM 3.2;1005(10),1077(1),1087(1),1097(1),1127(1),1230(30);2;GPS+GLO+GAL+BDS;"
                f"SNIP;GBR;52.00;-2.00;0;0;pmsim;none;B;N;11000;" for m in sorted(self.mounts)]
        return "\r\n".join(rows) + "\r\nENDSOURCETABLE\r\n"

    def _record(self, mount, version, result):
        at = round(time.monotonic() - self.started, 2)
        self.connections.append({"at": at, "mount": mount, "version": version, "result": result})
        log.info("caster: %5.1f s  /%s  v%s  %s", at, mount, version, result)

    async def handle(self, reader, writer):
        try:
            await self._handle(reader, writer)
        except (ConnectionError, asyncio.TimeoutError, asyncio.IncompleteReadError):
            pass
        finally:
            writer.close()

    async def _handle(self, reader, writer):
        try:
            head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 10)
        except asyncio.LimitOverrunError:
            head = b""
        except asyncio.IncompleteReadError as e:
            head = e.partial
        lines = head.decode("latin-1").split("\r\n")
        parts = lines[0].split(" ") if lines else []
        if (len(head) > MAX_HEAD or not head.endswith(b"\r\n\r\n") or len(parts) != 3 or parts[0] != "GET"
                or not parts[1].startswith("/") or parts[2] not in ("HTTP/1.0", "HTTP/1.1")):
            self.bad_requests += 1
            self._record("?", "?", "bad request")
            writer.write(b"HTTP/1.1 400 Bad Request\r\n\r\nYou have just sent nonsense. Connection dropped.\r\n")
            await writer.drain()
            return
        headers = {}
        for line in lines[1:]:
            if ":" in line:
                k, v = line.split(":", 1)
                headers[k.strip().lower()] = v.strip()
        v2 = headers.get("ntrip-version", "").lower() == "ntrip/2.0"
        version = 2 if v2 else 1
        mount = parts[1][1:]
        if "ntrip-gga" in headers:
            self.gga_lines += 1

        if mount not in self.mounts:
            self._record(mount, version, "sourcetable")
            table = self.sourcetable().encode()
            if v2:
                writer.write(b"HTTP/1.1 200 OK\r\nNtrip-Version: Ntrip/2.0\r\nContent-Type: gnss/sourcetable\r\n"
                             b"Content-Length: " + str(len(table)).encode() + b"\r\n\r\n" + table)
            else:
                writer.write(b"SOURCETABLE 200 OK\r\nContent-Type: text/plain\r\n\r\n" + table)
            await writer.drain()
            return

        want = "Basic " + base64.b64encode(f"{self.user}:{self.password}".encode()).decode()
        if headers.get("authorization") != want:
            self._record(mount, version, "401 bad login")
            writer.write(b"HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Basic realm=\"/" + mount.encode() +
                         b"\"\r\n\r\n")
            await writer.drain()
            return

        self._record(mount, version, "streaming")
        if v2:
            writer.write(b"HTTP/1.1 200 OK\r\nNtrip-Version: Ntrip/2.0\r\nContent-Type: gnss/data\r\n"
                         b"Cache-Control: no-store, no-cache, max-age=0\r\nTransfer-Encoding: chunked\r\n\r\n")
        else:
            writer.write(b"ICY 200 OK\r\n\r\n" if self.icy_blank_line else b"ICY 200 OK\r\n")
        await writer.drain()

        async def read_upstream():
            # Clients (v1 and v2) may send GGA lines on the same connection.
            buf = b""
            while True:
                data = await reader.read(1024)
                if not data:
                    return
                buf += data
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    if line.startswith(b"$") and line[3:6] == b"GGA":
                        self.gga_lines += 1

        upstream = asyncio.create_task(read_upstream())
        start = time.monotonic()
        second = 0
        kicks = self.kicks
        try:
            while not upstream.done():
                if self.drop_after and time.monotonic() - start >= self.drop_after:
                    self._record(mount, version, f"dropped after {self.drop_after:g} s")
                    return
                if self.kicks != kicks:
                    self._record(mount, version, "dropped by the test")
                    return
                if time.monotonic() < self.stall_until:
                    await asyncio.sleep(0.2)
                    continue
                data = rtcm.fake_epoch(second)
                second += 1
                if v2:
                    data = f"{len(data):X}\r\n".encode() + data + b"\r\n"
                writer.write(data)
                self.bytes_sent += len(data)
                await writer.drain()
                await asyncio.sleep(1.0)
        finally:
            upstream.cancel()

    def result(self):
        return {"connections": self.connections, "bad_requests": self.bad_requests, "gga_lines": self.gga_lines,
                "bytes_sent": self.bytes_sent}


async def serve(caster, host="127.0.0.1", port=2101):
    return await asyncio.start_server(caster.handle, host, port)


def add_cli(sub):
    c = sub.add_parser("caster", help="fake NTRIP caster (v1 and v2) serving fake RTCM")
    c.add_argument("--host", default="127.0.0.1")
    c.add_argument("--port", type=int, default=2101)
    c.add_argument("--mount", action="append", help="mountpoint name (repeat for more). Default TEST")
    c.add_argument("--user", default="someone@example.com", help="the login it accepts")
    c.add_argument("--password", default="none")
    c.add_argument("--drop-after", type=float, default=0, help="cut each stream after this many seconds")
    c.add_argument("--icy-blank-line", action="store_true", help='send "ICY 200 OK" followed by a blank line')
    c.add_argument("--seconds", type=float, default=0, help="stop after this long (0 = run until Ctrl+C)")
    c.set_defaults(func=run)


async def run(args):
    caster = FakeCaster(mounts=args.mount or ["TEST"], user=args.user, password=args.password,
                        drop_after=args.drop_after, icy_blank_line=args.icy_blank_line)
    server = await serve(caster, args.host, args.port)
    log.info("fake caster on %s:%d, mountpoints %s", args.host, args.port, ", ".join(sorted(caster.mounts)))
    try:
        if args.seconds:
            await asyncio.sleep(args.seconds)
        else:
            await asyncio.Event().wait()
    finally:
        server.close()
        print("RESULT " + json.dumps(caster.result()))
    return 0
