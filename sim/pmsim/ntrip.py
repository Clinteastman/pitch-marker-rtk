"""A small NTRIP v1 client: fetch a caster's sourcetable, or stream RTCM from a mountpoint.

RTK2go wants an email address as the user name. It is read from the
RTK2GO_EMAIL environment variable or from sim/ntrip.env (git ignores it),
never from the command line history or the repo.
"""

import asyncio
import base64
import math
import logging
import os
from pathlib import Path

USER_AGENT = "NTRIP pitch-marker-rtk-sim/0.1"
log = logging.getLogger("pmsim")
ENV_FILE = Path(__file__).resolve().parents[1] / "ntrip.env"


class NtripError(RuntimeError):
    pass


def load_credentials():
    """Returns (user, password). Environment wins over sim/ntrip.env."""
    values = {}
    if ENV_FILE.exists():
        for line in ENV_FILE.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                k, v = line.split("=", 1)
                values[k.strip()] = v.strip()
    user = os.environ.get("RTK2GO_EMAIL") or values.get("RTK2GO_EMAIL")
    password = os.environ.get("RTK2GO_PASSWORD") or values.get("RTK2GO_PASSWORD") or "none"
    if not user:
        raise NtripError("No RTK2go user. Set RTK2GO_EMAIL, or put RTK2GO_EMAIL=you@example.com"
                         f" in {ENV_FILE} (git ignores that file).")
    return user, password


def request_bytes(host, mount, user=None, password=None):
    lines = [f"GET /{mount} HTTP/1.0", f"Host: {host}", f"User-Agent: {USER_AGENT}", "Accept: */*"]
    if user:
        token = base64.b64encode(f"{user}:{password or ''}".encode()).decode()
        lines.append(f"Authorization: Basic {token}")
    return ("\r\n".join(lines) + "\r\n\r\n").encode()


def check_reply(head):
    """head is the first reply line. NTRIP v1 casters answer 'ICY 200 OK', not HTTP."""
    text = head.decode("latin-1").strip()
    if text.startswith("ICY 200") or text.startswith("HTTP/1.0 200") or text.startswith("HTTP/1.1 200"):
        return text
    if text.startswith("SOURCETABLE 200"):
        raise NtripError("caster sent its sourcetable: the mountpoint is unknown or offline")
    raise NtripError(f"caster refused: {text}")


async def stream(host, port, mount, user, password, timeout=15.0):
    """Yields raw RTCM chunks from a mountpoint until the caster closes."""
    reader, writer = await asyncio.wait_for(asyncio.open_connection(host, port), timeout)
    try:
        writer.write(request_bytes(host, mount, user, password))
        await writer.drain()
        first = await asyncio.wait_for(reader.readline(), timeout)
        log.info("caster replied: %s", check_reply(first))
        if first.startswith(b"HTTP"):  # skip headers until the blank line
            while (await asyncio.wait_for(reader.readline(), timeout)).strip():
                pass
        while True:
            chunk = await asyncio.wait_for(reader.read(4096), timeout)
            if not chunk:
                raise NtripError("caster closed the connection")
            yield chunk
    finally:
        writer.close()


async def sourcetable(host="rtk2go.com", port=2101, timeout=20.0):
    reader, writer = await asyncio.wait_for(asyncio.open_connection(host, port), timeout)
    try:
        writer.write(request_bytes(host, ""))
        await writer.drain()
        data = await asyncio.wait_for(reader.read(-1), timeout * 3)
    finally:
        writer.close()
    return data.decode("latin-1")


def parse_streams(table):
    """STR lines of a sourcetable as dicts."""
    out = []
    for line in table.splitlines():
        if not line.startswith("STR;"):
            continue
        f = line.split(";")
        if len(f) < 12:
            continue
        try:
            lat, lon = float(f[9]), float(f[10])
        except ValueError:
            continue
        out.append({"mount": f[1], "place": f[2], "format": f[3], "messages": f[4],
                    "systems": f[6], "country": f[8], "lat": lat, "lon": lon,
                    "bitrate": f[17] if len(f) > 17 else ""})
    return out


def distance_km(lat1, lon1, lat2, lon2):
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp, dl = p2 - p1, math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 6371.0 * 2 * math.asin(math.sqrt(a))
