"""Mark a whole rugby pitch with no browser: rover NMEA -> guidance.js -> walker, in lock step.

About 5-10 s each. Limits are loose enough for the walker's randomness and
tight enough to catch a sign error, a broken frame or paint without a fix.
"""

import shutil

import pytest

from pmsim.markrun import run_job

pytestmark = pytest.mark.skipif(shutil.which("node") is None, reason="needs Node.js")


def check_common(r):
    s = r["summary"]
    assert r["done"], "did not finish the job"
    assert r["bad_paint"] == 0, "the screen called for paint without an RTK fix"
    assert r["frame"] and r["frame"]["ok"]
    assert s["unpainted_lines"] == 0
    assert s["missed"] == 0, "a dash was missed"
    assert s["max_cm"] < 15 and s["mean_cm"] < 4
    assert s["pegs"] == 23 and s["peg_max_cm"] < 8
    return s


def test_fixed_mode_marks_the_whole_pitch():
    r = run_job(mode="fixed", seed=1)
    s = check_common(r)
    assert s["nofix_cm"] == 0
    assert s["gap_cm"] < 2000          # only dash-end timing, about 10 cm a time


@pytest.mark.parametrize("mode", ["lose-fix", "realistic"])
def test_paint_stops_when_the_fix_goes(mode):
    r = run_job(mode=mode, seed=2)
    s = check_common(r)
    # the phone can only tell the person: each loss costs no more than a reaction time of paint
    assert s["nofix_max_cm"] < 100
    assert s["nofix_cm"] > 0           # the fix really did drop mid-line
