"""Runs the rover at 10 Hz and fans its output out to every connected transport."""

import asyncio
import json
import logging
import time

log = logging.getLogger("pmsim")


class Hub:
    def __init__(self, rover, rate_hz=10.0, summary_every=5.0):
        self.rover = rover
        self.period = 1.0 / rate_hz
        self.summary_every = summary_every
        self.sinks = set()   # objects with async send_nmea(bytes) and send_status(bytes)
        self.status_period = 1.0
        self.oversize = 0    # RTCM writes rejected for being bigger than MTU - 3

    def add(self, sink):
        self.sinks.add(sink)

    def remove(self, sink):
        self.sinks.discard(sink)

    def rtcm_in(self, data, source="?"):
        """Called by a transport with RTCM bytes from the phone. Returns False if rejected."""
        mtu = self.rover.mtu
        if mtu and len(data) > mtu - 3:
            self.oversize += 1
            log.warning("RTCM write of %d bytes from %s is bigger than MTU-3 (%d). Dropped, as a real"
                        " phone link might cut it short. Chunk writes to MTU-3.", len(data), source, mtu - 3)
            return False
        self.rover.receive_rtcm(data)
        return True

    def screen_in(self, text):
        """Simulator only: the pitch page's guidance screen, for the simulated walker to follow."""
        walker = self.rover.path
        if hasattr(walker, "see"):
            try:
                screen = json.loads(text).get("screen")
            except (ValueError, AttributeError):
                return
            if isinstance(screen, dict):
                walker.see(screen, self.rover.last_t or 0.0)

    async def _send_all(self, method, payload):
        for sink in list(self.sinks):
            try:
                await getattr(sink, method)(payload)
            except Exception as e:  # a dead client must not stop the rover
                log.info("dropping a client: %s", e)
                self.sinks.discard(sink)

    async def run(self):
        start = time.monotonic()
        next_tick = start
        last_status = last_summary = 0.0
        prev_status = None
        while True:
            now = time.monotonic()
            t = now - start
            text, status = self.rover.step(t, now=now)
            if text:
                await self._send_all("send_nmea", text.encode("ascii"))
            intent = getattr(self.rover.path, "intent", None)
            if intent:   # the walker wants a button pressed: the page does it if Auto is ticked
                for sink in list(self.sinks):
                    if hasattr(sink, "send_sim"):
                        try:
                            await sink.send_sim(json.dumps({"walker": intent, "step": getattr(self.rover.path, "intent_step", None)}))
                        except Exception as e:
                            log.info("dropping a client: %s", e)
                            self.sinks.discard(sink)
            packed = status.pack()
            if now - last_status >= self.status_period or (prev_status and packed[1] != prev_status[1]):
                await self._send_all("send_status", packed)
                last_status = now
            prev_status = packed
            if now - last_summary >= self.summary_every:
                extra = f" | oversize writes {self.oversize}" if self.oversize else ""
                log.info("%s | clients %d%s", self.rover.summary(), len(self.sinks), extra)
                last_summary = now
            next_tick += self.period
            delay = next_tick - time.monotonic()
            if delay < 0:  # fell behind (PC busy): skip ahead rather than burst
                next_tick = time.monotonic()
                delay = 0
            await asyncio.sleep(delay)
