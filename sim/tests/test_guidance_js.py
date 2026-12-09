"""The pitch guidance (web/guidance.js) under Node: its own unit tests, and its
maths checked against the rover's, so a pitch point comes out where the rover put it."""

import json
import shutil
import subprocess
from pathlib import Path

import pytest

from pmsim.geo import Origin, rotate

SIM = Path(__file__).resolve().parents[1]
needs_node = pytest.mark.skipif(shutil.which("node") is None, reason="needs Node.js")


@needs_node
def test_guidance_unit_tests_pass():
    files = sorted(str(p) for p in (SIM / "tests" / "js").glob("*.test.js"))
    r = subprocess.run(["node", "--test", *files], capture_output=True, text=True, encoding="utf-8")
    assert r.returncode == 0, r.stdout[-3000:] + r.stderr[-2000:]


SCRIPT = r"""
const G = require(process.argv[1]), d = JSON.parse(process.argv[2]);
const f = G.makeFrame(d.pegs[0], d.pegs[1], [0, 0], [70, 0]);
console.log(JSON.stringify({diff: f.diff, heading: f.headingDeg, pts: d.pts.map(p => f.toPitch(p))}));
"""


@needs_node
@pytest.mark.parametrize("heading", [0.0, 37.0, 151.0, 290.0])
def test_two_peg_frame_matches_the_rover(heading):
    """Pegs and points placed by the rover's own geo maths come back in pitch metres to a few mm."""
    o = Origin(52.0, -2.0, 50.0)

    def ll(x, y):
        lat, lon = o.to_latlon(*rotate(x, y, heading))
        return {"lat": lat, "lon": lon, "alt": 50.0}

    pts = [(35, 50), (70, 110), (0, -10), (5, 95), (65, 22)]
    data = {"pegs": [ll(0, 0), ll(70, 0)], "pts": [ll(x, y) for x, y in pts]}
    out = subprocess.run(["node", "-e", SCRIPT, str(SIM / "web" / "guidance.js"), json.dumps(data)],
                         capture_output=True, text=True, check=True).stdout
    res = json.loads(out)
    assert abs(res["diff"]) < 1e-3
    assert abs((res["heading"] - heading + 180) % 360 - 180) < 1e-3
    for (x, y), (px, py) in zip(pts, res["pts"]):
        assert abs(px - x) < 0.003 and abs(py - y) < 0.003, (x, y, px, py)
