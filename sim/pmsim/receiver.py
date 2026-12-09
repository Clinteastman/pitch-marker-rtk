"""Fake LG290P receiver on a TCP port, standing in for the rover's UART.

The firmware's PC build (firmware/host) connects here as if it were the serial
link: it reads NMEA at 10 Hz and writes RTCM3 back. Every RTCM byte is checked
for frames and CRC errors. In the default "realistic" mode the fix only becomes
RTK fixed once good corrections have been arriving for 8 s, so a fix of 4 shows
the corrections really reached the receiver through the firmware.
"""

import asyncio
import json
import logging
import time

from . import paths
from .engine import MODES, Rover
from .geo import Origin

log = logging.getLogger("pmsim")


class FakeReceiver:
    def __init__(self, rover, rate_hz=10.0, summary_every=5.0):
        self.rover = rover
        self.period = 1.0 / rate_hz
        self.summary_every = summary_every
        self.busy = False
        self.clients = 0
        self.nmea_bytes = 0
        self.max_fix = 0

    async def handle(self, reader, writer):
        if self.busy:  # a UART has one end
            writer.close()
            return
        self.busy = True
        self.clients += 1
        log.info("receiver: firmware connected")
        start = time.monotonic()

        async def send():
            next_tick = time.monotonic()
            last_summary = next_tick
            while True:
                now = time.monotonic()
                text, _ = self.rover.step(now - start, now=now)
                self.max_fix = max(self.max_fix, self.rover.quality)
                if text:
                    data = text.encode("ascii")
                    writer.write(data)
                    self.nmea_bytes += len(data)
                    await writer.drain()
                if self.summary_every and now - last_summary >= self.summary_every:
                    log.info("receiver: %s", self.rover.summary())
                    last_summary = now
                next_tick += self.period
                await asyncio.sleep(max(0.0, next_tick - time.monotonic()))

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
    r.add_argument("--path", choices=("line", "rect", "pitch"), default="rect")
    r.add_argument("--mode", choices=MODES, default="realistic")
    r.add_argument("--origin", default="52.0,-2.0", help="LAT,LON of the path start")
    r.add_argument("--seconds", type=float, default=0, help="stop after this long (0 = run until Ctrl+C)")
    r.add_argument("--seed", type=int)
    r.set_defaults(func=run)


async def run(args):
    lat, lon = (float(v) for v in args.origin.split(","))
    rover = Rover(paths.by_name(args.path), origin=Origin(lat, lon, 50.0), mode=args.mode, mtu=0,
                  seed=args.seed)
    receiver = FakeReceiver(rover)
    server = await serve(receiver, args.host, args.port)
    log.info("fake receiver on %s:%d (mode %s). Point the firmware's UART here.", args.host, args.port, args.mode)
    try:
        if args.seconds:
            await asyncio.sleep(args.seconds)
        else:
            await asyncio.Event().wait()
    finally:
        server.close()
        print("RESULT " + json.dumps(receiver.result()))
    return 0
