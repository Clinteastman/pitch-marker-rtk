"""Build and check NMEA 0183 sentences (GGA, RMC, GST)."""

from dataclasses import dataclass
from datetime import datetime
from functools import reduce

KNOTS_PER_MS = 1.943844

# GGA fix quality numbers
NO_FIX, GPS, DGPS, RTK_FIXED, RTK_FLOAT = 0, 1, 2, 4, 5

# RMC mode letter for each fix quality
RMC_MODE = {NO_FIX: "N", GPS: "A", DGPS: "D", RTK_FIXED: "R", RTK_FLOAT: "F"}


def checksum(body):
    """XOR of every character between '$' and '*', as two upper-case hex digits."""
    return f"{reduce(lambda a, c: a ^ ord(c), body, 0):02X}"


def sentence(body):
    return f"${body}*{checksum(body)}\r\n"


def _deg_min(value, deg_digits):
    v = abs(value)
    deg = int(v)
    minutes = round((v - deg) * 60, 7)
    if minutes >= 60:  # rounding carried over into the next degree
        deg += 1
        minutes -= 60
    return f"{deg:0{deg_digits}d}{minutes:010.7f}"


def format_lat(lat):
    return _deg_min(lat, 2), ("N" if lat >= 0 else "S")


def format_lon(lon):
    return _deg_min(lon, 3), ("E" if lon >= 0 else "W")


def format_time(t: datetime):
    return f"{t:%H%M%S}.{t.microsecond // 10000:02d}"


@dataclass
class Fix:
    time: datetime          # UTC
    lat: float
    lon: float
    alt: float              # metres above mean sea level
    quality: int            # GGA fix quality
    sats: int = 24
    hdop: float = 0.6
    geoid_sep: float = 48.5
    corr_age: float = None  # seconds since last corrections, or None
    speed_ms: float = 0.0
    course: float = 0.0
    sd_lat: float = 0.01    # standard deviation, metres
    sd_lon: float = 0.01
    sd_alt: float = 0.02


def gga(f: Fix, talker="GN"):
    if f.quality == NO_FIX:
        body = f"{talker}GGA,{format_time(f.time)},,,,,0,00,99.9,,M,,M,,"
        return sentence(body)
    lat, ns = format_lat(f.lat)
    lon, ew = format_lon(f.lon)
    age = f"{f.corr_age:.1f}" if f.corr_age is not None and f.quality in (DGPS, RTK_FIXED, RTK_FLOAT) else ""
    ref = "0000" if age else ""
    body = (f"{talker}GGA,{format_time(f.time)},{lat},{ns},{lon},{ew},{f.quality},{f.sats:02d},"
            f"{f.hdop:.1f},{f.alt:.2f},M,{f.geoid_sep:.2f},M,{age},{ref}")
    return sentence(body)


def rmc(f: Fix, talker="GN"):
    date = f"{f.time:%d%m%y}"
    if f.quality == NO_FIX:
        return sentence(f"{talker}RMC,{format_time(f.time)},V,,,,,,,{date},,,N,V")
    lat, ns = format_lat(f.lat)
    lon, ew = format_lon(f.lon)
    body = (f"{talker}RMC,{format_time(f.time)},A,{lat},{ns},{lon},{ew},"
            f"{f.speed_ms * KNOTS_PER_MS:.2f},{f.course:.1f},{date},,,{RMC_MODE[f.quality]},V")
    return sentence(body)


def gst(f: Fix, talker="GN"):
    if f.quality == NO_FIX:
        return sentence(f"{talker}GST,{format_time(f.time)},,,,,,,")
    rms = max(f.sd_lat, f.sd_lon)
    body = (f"{talker}GST,{format_time(f.time)},{rms:.3f},{f.sd_lat:.3f},{f.sd_lon:.3f},0.0,"
            f"{f.sd_lat:.3f},{f.sd_lon:.3f},{f.sd_alt:.3f}")
    return sentence(body)


# ---- parsing, used by the tests and as a reference for the app ----

class ChecksumError(ValueError):
    pass


def parse(line):
    """Split a sentence into fields after checking its checksum. fields[0] is e.g. 'GNGGA'."""
    line = line.strip()
    if not line.startswith("$") or "*" not in line:
        raise ValueError(f"not an NMEA sentence: {line!r}")
    body, cs = line[1:].rsplit("*", 1)
    if checksum(body) != cs.upper():
        raise ChecksumError(f"bad checksum on {line!r}")
    return body.split(",")


def parse_latlon(value, hemi):
    """'5200.0000108', 'N' -> 52.0000001800 degrees."""
    if not value:
        return None
    dot = value.index(".")
    deg = int(value[:dot - 2])
    minutes = float(value[dot - 2:])
    out = deg + minutes / 60
    return -out if hemi in ("S", "W") else out


class LineSplitter:
    """Join notification chunks and hand back whole lines, as the phone must."""

    def __init__(self):
        self.buf = ""

    def feed(self, text):
        self.buf += text
        *lines, self.buf = self.buf.split("\n")
        return [ln.rstrip("\r") for ln in lines if ln.strip()]
