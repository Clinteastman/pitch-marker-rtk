import math

import pytest

from pmsim import paths
from pmsim.geo import Origin, rotate


def test_rectangle_is_stage2_size():
    p = paths.rectangle()
    assert p.length == pytest.approx(60.0)
    assert p.at(0)[:2] == pytest.approx((0, 0))
    assert p.at(20)[:2] == pytest.approx((20, 0))
    x, y, course = p.at(25)
    assert (x, y) == pytest.approx((20, 5)) and course == pytest.approx(0)
    assert p.at(10)[2] == pytest.approx(90)      # walking along +x is "east" of the y axis
    assert p.at(60)[:2] == pytest.approx((0, 0))  # loops
    assert p.at(61)[:2] == pytest.approx((1, 0))


def test_line_goes_out_and_back():
    p = paths.line(50)
    assert p.length == pytest.approx(100)
    assert p.at(50)[:2] == pytest.approx((0, 50))
    assert p.at(75)[:2] == pytest.approx((0, 25)) and p.at(75)[2] == pytest.approx(180)


def test_pitch_outline_closes_and_stays_on_the_pitch():
    p = paths.pitch()
    assert p.points[0] == p.points[-1]
    for d in range(0, int(p.length), 3):
        x, y, _ = p.at(d)
        assert -1e-9 <= x <= 70 + 1e-9 and -10 - 1e-9 <= y <= 110 + 1e-9


def test_unknown_path():
    with pytest.raises(ValueError):
        paths.by_name("circle")


def test_geo_round_trip_and_scale():
    o = Origin(52.0, -2.0, 50)
    lat, lon = o.to_latlon(0, 1000)
    assert (lat - 52.0) * 111_250 == pytest.approx(1000, rel=0.002)   # ~111.25 km per degree here
    for e, n in [(0, 0), (100, 0), (0, 100), (-70, 110), (0.01, -0.01)]:
        back = o.to_local(*o.to_latlon(e, n))
        assert back == pytest.approx((e, n), abs=1e-6)


def test_rotate():
    assert rotate(0, 10, 0) == pytest.approx((0, 10))
    assert rotate(0, 10, 90) == pytest.approx((10, 0))      # y axis pointing east
    assert rotate(10, 0, 90) == pytest.approx((0, -10))     # x axis then points south
    assert math.hypot(*rotate(3, 4, 37)) == pytest.approx(5)
