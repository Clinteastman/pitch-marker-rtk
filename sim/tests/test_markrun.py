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


def test_placed_on_a_map_round_trip():
    # placed exactly: marks like a peg setup
    r = run_job(mode="fixed", seed=4, place={})
    check_common(r)
    assert r["frame"]["placed"]["heading"] == 37.0


def test_placed_off_by_a_metre_shows_up_in_the_score():
    # a satellite photo a metre out moves the whole pitch a metre: the shape is still exact
    r = run_job(mode="fixed", seed=5, place={"dx": 0.8, "dy": -0.5})
    assert r["done"] and r["bad_paint"] == 0
    errs = [p["err_cm"] for p in r["pegs"]]
    assert all(88 < e < 101 for e in errs), errs        # every peg about 94 cm out, the same way


def test_placed_then_snapped_to_a_corner():
    # stand on the real corner A, press the check: the pitch moves there, then marks as usual
    r = run_job(mode="fixed", seed=6, place={"dx": 0.8, "dy": -0.5, "snap": True})
    check_common(r)
    assert 85 < r["frame"]["snapped_cm"] < 100


def test_placed_with_a_wheel_offset_starting_still():
    """Placed on a map, wheel 0.3 m ahead, the machine standing still at the start: the screen asks for
    a few steps before any guidance (no wheel position without a direction), then marks as usual."""
    from pmsim.walker import Walker
    r = run_job("fixed", seed=4, wheel_offset=0.3, place={}, walker=Walker(seed=4, antenna_offset=0.3, start=(0.0, 0.0)))
    s = check_common(r)
    assert s["peg_max_cm"] < 6


def test_wheel_ahead_and_to_the_side():
    """The box 20 cm behind and 12 cm left of the wheel: with the offset set, the lines still land on the plan."""
    s = check_common(run_job("fixed", seed=5, wheel_offset=0.2, wheel_side=0.12))
    assert s["peg_max_cm"] < 6


def test_side_offset_not_set_shows_up_as_a_shift():
    """Same machine, offset left at 0: every line is about 12 cm out, which the score must catch."""
    from pmsim.walker import Walker
    r = run_job("fixed", seed=5, walker=Walker(seed=5, antenna_side=0.12))
    assert r["summary"]["mean_cm"] > 8


@pytest.mark.parametrize("fwd,side", [(0.3, 0.0), (0.12, -0.04), (-0.2, 0.15)])
def test_calibrate_the_offset_on_a_peg(fwd, side):
    """The walker does the settings' calibration: onto a peg, Record 1, round, back on, Record 2."""
    from pmsim.markrun import run_calibration
    r = run_calibration(fwd, side)["result"]
    assert r["good"], r["problems"]
    assert abs(r["fwd"] - fwd) < 0.02 and abs(r["right"] - side) < 0.02, r


def test_calibration_with_a_bad_turn_is_not_good():
    from pmsim.markrun import run_calibration
    r = run_calibration(0.3, 0.1, turn_back=False)["result"]
    assert not r["good"] and "further round" in r["problems"][0]
