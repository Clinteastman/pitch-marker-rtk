"""Convert between local east/north metres and WGS84 latitude/longitude.

A pitch is at most a few hundred metres across, so a local tangent plane at
an origin point is accurate to well under a millimetre over that distance.
"""

import math
from dataclasses import dataclass

WGS84_A = 6378137.0
WGS84_F = 1 / 298.257223563
WGS84_E2 = WGS84_F * (2 - WGS84_F)


@dataclass(frozen=True)
class Origin:
    lat: float
    lon: float
    alt: float = 50.0

    def radii(self):
        """Meridian (north) and prime vertical (east) radii of curvature, metres."""
        s = math.sin(math.radians(self.lat))
        w = math.sqrt(1 - WGS84_E2 * s * s)
        r_n = WGS84_A * (1 - WGS84_E2) / (w ** 3)
        r_e = WGS84_A / w
        return r_n, r_e

    def to_latlon(self, east, north):
        r_n, r_e = self.radii()
        lat = self.lat + math.degrees(north / (r_n + self.alt))
        lon = self.lon + math.degrees(east / ((r_e + self.alt) * math.cos(math.radians(self.lat))))
        return lat, lon

    def to_local(self, lat, lon):
        r_n, r_e = self.radii()
        north = math.radians(lat - self.lat) * (r_n + self.alt)
        east = math.radians(lon - self.lon) * (r_e + self.alt) * math.cos(math.radians(self.lat))
        return east, north


def rotate(x, y, heading_deg):
    """Turn path coordinates (x across, y up the pitch) into east/north metres.

    heading_deg is the compass direction of the path's +y axis: 0 = north, 90 = east.
    """
    h = math.radians(heading_deg)
    return (x * math.cos(h) + y * math.sin(h),
            -x * math.sin(h) + y * math.cos(h))
