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
    # painted ends land near the planned ends (the walker reacts 0.4 s, give or take, after the cue)
    assert s["ends_mean_cm"] < 20 and abs(s["start_bias_cm"]) < 25 and abs(s["end_bias_cm"]) < 25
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


def test_wheel_ahead_of_the_antenna():
    # paint wheel 30 cm in front of the antenna: setup, pegs and lines all use the wheel
    r = run_job(mode="fixed", seed=3, wheel_offset=0.3)
    s = check_common(r)
    assert abs(r["frame"]["diff"]) < 0.05
