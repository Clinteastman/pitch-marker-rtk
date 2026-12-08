"""The test page's metre maths must agree with the rover's, or guidance is centimetres out."""

import json
import shutil
import subprocess
from pathlib import Path

import pytest

from pmsim.geo import Origin

PAGE = Path(__file__).resolve().parents[1] / "web" / "index.html"

SCRIPT = r"""
const src = process.argv[1], pts = JSON.parse(process.argv[2]);
const s = require("fs").readFileSync(src, "utf8");
const body = s.slice(s.indexOf("function toLocal"), s.indexOf("let A = null"));
const toLocal = new Function(body + "; return toLocal;")();
console.log(JSON.stringify(pts.map(([lat, lon]) => toLocal({lat: 52, lon: -2, alt: 50}, {lat, lon}))));
"""


@pytest.mark.skipif(shutil.which("node") is None, reason="needs Node.js to run the page's JavaScript")
def test_page_to_local_matches_rover_geo():
    o = Origin(52.0, -2.0, 50)
    local = [(20, 0), (0, 70), (70, 110), (-35, -10)]
    pts = [o.to_latlon(e, n) for e, n in local]
    out = subprocess.run(["node", "-e", SCRIPT, str(PAGE), json.dumps(pts)],
                         capture_output=True, text=True, check=True).stdout
    for (e, n), (je, jn) in zip(local, json.loads(out)):
        assert abs(je - e) < 1e-4 and abs(jn - n) < 1e-4   # 0.1 mm
