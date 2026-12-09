"""Scoring maths on made-up strokes, and the walker on its own."""

import math

import pytest

from pmsim.scoring import score_line
from pmsim.walker import Walker

LINE = {"from": [0, 0], "to": [10, 0], "len": 10.0, "runs": [[0.0, 10.0]]}
DASHED = {"from": [0, 0], "to": [10, 0], "len": 10.0, "runs": [[1.0, 3.0], [5.0, 7.0], [8.0, 9.0]]}


def stroke(x0, x1, y=0.0, ok=True, step=0.1):
    n = round((x1 - x0) / step)
    return [(x0 + i * step, y, ok) for i in range(n + 1)]


def test_perfect_line():
    r = score_line(LINE, [stroke(0, 10)])
    assert r["max_cm"] == 0 and r["gaps"] == 0 and r["over_cm"] == 0 and r["missed"] == 0 and r["nofix_cm"] == 0


def test_offset_gap_and_overspray():
    r = score_line(LINE, [stroke(-0.5, 4, y=0.03), stroke(4.5, 10, y=-0.05)])
    assert r["max_cm"] == pytest.approx(5.0) and 3 < r["mean_cm"] < 5
    assert r["gaps"] == 1 and r["gap_cm"] == 50
    assert r["over_cm"] == 50


def test_dashes_missed_and_stray_paint():
    r = score_line(DASHED, [stroke(1, 3), stroke(5, 5.8), stroke(8, 9, y=0.4)])
    assert r["missed"] == 2            # the second dash under half done, the third painted 40 cm off
    assert r["over_cm"] == 100         # the stray metre
    assert r["max_cm"] == pytest.approx(40.0)


def test_paint_with_no_fix():
    s = stroke(0, 5) + stroke(5.1, 5.5, ok=False) + stroke(5.6, 10)
    r = score_line(LINE, [s])
    assert 40 <= r["nofix_cm"] <= 60 and r["nofix_max_cm"] == r["nofix_cm"]


def screen(**kw):
    base = {"ok": True, "q": 4, "step": 3, "kind": "line", "mode": "line", "phase": "mark", "dir": [0, 1],
            "off": 0.0, "cue": {"state": "painting"}, "complete": False}
    base.update(kw)
    return base


def test_walker_follows_the_screen_and_reacts_late():
    w = Walker(start=(0.0, 0.0), seed=3, wobble=0.0)
    t = 0.0
    for _ in range(40):
        w.see(screen(off=0.10), t)    # "steer left 10 cm"
        w.advance(t, 0.1)
        t += 0.1
    assert w.y > 2.0                  # walking up the line
    assert w.x < -0.1                 # moved to its left, as told (it never sees the real line)
    w.see(screen(ok=False, cue={"state": "lift-now"}), t)
    w.advance(t, 0.1)
    assert w.paint                    # still on: the person has not reacted yet
    for _ in range(5):
        t += 0.1
        w.see(screen(ok=False, cue={"state": "lift-now"}), t)
        w.advance(t, 0.1)
    assert not w.paint                # let go after the reaction time
    for _ in range(20):
        t += 0.1
        w.see(screen(ok=False, cue={"state": "lift-now"}), t)
        w.advance(t, 0.1)
    assert w.speed == 0               # and stopped to wait for the fix


def test_walker_stands_on_a_setup_peg_and_asks_to_record():
    w = Walker(start=(3.0, -4.0), seed=1)
    t, asked = 0.0, []
    for _ in range(100):
        w.see({"mode": "setup", "ok": True, "q": 4, "step": 0, "setupIdx": 0, "setupPt": [0, 0]}, t)
        w.advance(t, 0.1)
        if w.intent:
            asked.append(w.intent)
        t += 0.1
    assert math.hypot(w.x, w.y) < 0.02
    assert asked == ["record"]        # once, not every tick (it asks again only after 5 s)


def test_a_stroke_starts_where_the_wheel_went_down():
    """The walker puts the wheel down before it moves in a tick, so that tick's move is paint
    (Codex P2 on 78871ea: the first 11 cm of every stroke at 1.1 m/s were dropped)."""
    from pmsim.markrun import paint_tick
    strokes, stroke = {}, None
    path = [(0.0, 0.0), (0.11, 0.0), (0.22, 0.0), (0.33, 0.0), (0.44, 0.0)]
    down = [False, True, True, False, False]   # wheel down for the moves to 0.11 and 0.22
    for i in range(1, len(path)):
        stroke = paint_tick(strokes, stroke, down[i], 3, path[i - 1], True, path[i], True)
    assert strokes == {3: [[(0.0, 0.0, True), (0.11, 0.0, True), (0.22, 0.0, True)]]}
    assert stroke is None
