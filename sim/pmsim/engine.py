"""The fake rover: walks a path and produces NMEA and Status, takes in RTCM.

It does not know about Bluetooth or WebSockets. The transports call step()
ten times a second and pass corrections to receive_rtcm().
"""

import math
import random
import time
from datetime import datetime, timezone
from pathlib import Path as FsPath

from . import nmea, rtcm
from .geo import Origin, rotate
from .protocol import FLAG_RTCM_RECENT, FLAG_UART_ALIVE, Status

MODES = ("fixed", "float", "lose-fix", "dropouts", "realistic")
FIX_RANK = (nmea.NO_FIX, nmea.GPS, nmea.DGPS, nmea.RTK_FLOAT, nmea.RTK_FIXED)   # worst to best

# Typical one-sigma horizontal error for each fix quality, metres.
SIGMA = {nmea.NO_FIX: 0.0, nmea.GPS: 1.5, nmea.DGPS: 0.5, nmea.RTK_FLOAT: 0.25, nmea.RTK_FIXED: 0.01}
SATS = {nmea.NO_FIX: 0, nmea.GPS: 14, nmea.DGPS: 18, nmea.RTK_FLOAT: 24, nmea.RTK_FIXED: 28}


class Drift:
    """Slowly wandering error (first-order Gauss-Markov), so noise looks like a receiver's."""

    def __init__(self, rng, tau=30.0):
        self.rng = rng
        self.tau = tau
        self.value = 0.0

    def step(self, dt):
        """Unit-size wander. Multiply by the sigma for the current fix, so a new
        RTK fix snaps in at once rather than drifting in from a metre away."""
        a = math.exp(-dt / self.tau)
        self.value = a * self.value + math.sqrt(1 - a * a) * self.rng.gauss(0, 1)
        return self.value


class Rover:
    def __init__(self, path, origin=Origin(52.0, -2.0), heading=0.0, speed=1.3,
                 mode="fixed", noise_scale=1.0, mtu=247, seed=None, rtcm_log=None):
        if mode not in MODES:
            raise ValueError(f"unknown mode {mode!r}, pick one of {', '.join(MODES)}")
        self.path = path
        self.origin = origin
        self.heading = heading
        self.speed = speed
        self.mode = mode
        self.noise_scale = noise_scale
        self.mtu = mtu
        self.rng = random.Random(seed)
        self.drift = [Drift(self.rng) for _ in range(3)]
        self.parser = rtcm.Parser()
        self.rtcm_first = None     # monotonic time valid frames started flowing
        self.rtcm_last = None      # monotonic time of the last valid RTCM frame
        self.rtcm_log = None
        if rtcm_log:
            FsPath(rtcm_log).parent.mkdir(parents=True, exist_ok=True)
            self.rtcm_log = open(rtcm_log, "ab")
        self.last_t = None
        self.quality = nmea.NO_FIX
        self.last_fix = None
        self.forced = None         # (quality, until monotonic): a fault run holding the fix down

    def force(self, quality, seconds, now=None):
        """Hold the fix at `quality` (or worse) for a while, whatever the mode: a fix lost mid-dash."""
        now = time.monotonic() if now is None else now
        self.forced = (quality, now + seconds)

    # ---- corrections in ----

    def receive_rtcm(self, data, now=None):
        """Take corrections bytes. Only whole frames with a good CRC count as corrections
        arriving: empty or corrupt writes add to the byte count but never give a fix."""
        now = time.monotonic() if now is None else now
        if self.rtcm_log:
            self.rtcm_log.write(data)
            self.rtcm_log.flush()
        frames = self.parser.feed(data)
        if frames:
            if self.rtcm_last is None or now - self.rtcm_last > 10:
                self.rtcm_first = now
            self.rtcm_last = now
        return frames

    def corr_age(self, now):
        return None if self.rtcm_last is None else now - self.rtcm_last

    # ---- position out ----

    def quality_at(self, t, now):
        """Fix quality for this moment, by mode. t = seconds since start."""
        if self.mode == "fixed" or self.mode == "dropouts":
            return nmea.RTK_FIXED
        if self.mode == "float":
            return nmea.RTK_FLOAT
        if self.mode == "lose-fix":
            c = t % 40
            if c < 25:
                return nmea.RTK_FIXED
            if c < 33:
                return nmea.RTK_FLOAT
            if c < 38:
                return nmea.GPS
            return nmea.NO_FIX
        # realistic: depends on corrections actually arriving
        age = self.corr_age(now)
        if age is None or age > 10:
            return nmea.GPS
        if age > 5 or now - self.rtcm_first < 8:
            return nmea.RTK_FLOAT
        return nmea.RTK_FIXED

    def in_dropout(self, t):
        return self.mode == "dropouts" and t % 15 >= 13.5

    def step(self, t, wall=None, now=None):
        """Advance to t seconds since start. Returns (nmea_text or None, Status)."""
        wall = wall or datetime.now(timezone.utc)
        now = time.monotonic() if now is None else now
        dt = 0.1 if self.last_t is None else max(t - self.last_t, 1e-3)
        self.last_t = t
        q = self.quality_at(t, now)
        if self.forced and now < self.forced[1]:
            q = min(q, self.forced[0], key=FIX_RANK.index)
        self.quality = q

        if hasattr(self.path, "advance"):   # a walker that steers itself (pmsim.walker)
            x, y, course = self.path.advance(t, dt)
            speed = self.path.speed
        else:
            x, y, course = self.path.at(self.speed * t)
            speed = self.speed
        east, north = rotate(x, y, self.heading)
        sigma = SIGMA[q] * self.noise_scale
        east += sigma * self.drift[0].step(dt) + self.rng.gauss(0, sigma * 0.3)
        north += sigma * self.drift[1].step(dt) + self.rng.gauss(0, sigma * 0.3)
        alt = self.origin.alt + 2 * sigma * self.drift[2].step(dt)
        lat, lon = self.origin.to_latlon(east, north)

        if self.mode == "realistic":
            age = self.corr_age(now)
        else:  # pretend corrections arrive once a second
            age = (t % 1.0) if q in (nmea.DGPS, nmea.RTK_FLOAT, nmea.RTK_FIXED) else None
        sats = SATS[q] + (self.rng.randint(-1, 1) if q else 0)
        fix = nmea.Fix(time=wall, lat=lat, lon=lon, alt=alt, quality=q, sats=sats,
                       hdop=0.6 if q >= 4 else 1.2, corr_age=age, speed_ms=speed,
                       course=(course + self.heading) % 360,
                       sd_lat=max(sigma, 0.005), sd_lon=max(sigma, 0.005), sd_alt=max(sigma * 2, 0.01))
        self.last_fix = fix

        real_age = self.corr_age(now)
        flags = FLAG_UART_ALIVE | (FLAG_RTCM_RECENT if real_age is not None and real_age < 2 else 0)
        status = Status(fix=q, sats=sats, flags=flags, corr_age=real_age,
                        rtcm_bytes=self.parser.bytes, mtu=self.mtu)

        if self.in_dropout(t):
            return None, status
        return nmea.gga(fix) + nmea.rmc(fix) + nmea.gst(fix), status

    def summary(self):
        f = self.last_fix
        pos = f"{f.lat:.7f},{f.lon:.7f}" if f and f.quality else "no position"
        types = " ".join(f"{k}x{v}" for k, v in sorted(self.parser.types.items())) or "none"
        return (f"fix={self.quality} {pos} | RTCM {self.parser.bytes} bytes, {self.parser.frames} frames,"
                f" bad CRC {self.parser.bad_crc}, types: {types}")

    def close(self):
        if self.rtcm_log:
            self.rtcm_log.close()
