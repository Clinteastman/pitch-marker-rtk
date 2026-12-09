"""Score where the paint went against the plan, all in true pitch metres.

A stroke is the run of positions while the trigger was held. For each line:

- error: how far each painted point is from the line, sideways (max and mean, cm)
- gaps: planned paint that got none, ignoring bits shorter than 5 cm
- overspray: paint outside the planned dashes, or more than 15 cm off the line
- missed dashes: dashes less than half painted
- ends: how far each painted dash starts and stops from its planned ends,
  the same put-down and lift points the phone cues. Start + = put down late,
  end + = lifted late (overran)
- no fix: paint put down while the phone had no RTK fix. The phone cannot
  stop the paint, only tell the person, so each time the fix drops there is
  a reaction time's worth (nofix_max_cm is the longest single run of it)
"""

import math

LATERAL_TOL = 0.15   # paint further off the line than this is overspray, not coverage
GAP_MIN = 0.05       # gaps shorter than this vanish under a 10 cm wide line


def _merge(intervals):
    out = []
    for a, b in sorted(intervals):
        if out and a <= out[-1][1]:
            out[-1][1] = max(out[-1][1], b)
        else:
            out.append([a, b])
    return out


def _overlap(intervals, a, b):
    return sum(max(0.0, min(b, y) - max(a, x)) for x, y in intervals)


def score_line(geom, strokes):
    """geom: {len, runs, from, to}. strokes: lists of (x, y, fixed) in walking order."""
    (ax, ay), (bx, by) = geom["from"], geom["to"]
    length = geom["len"]
    ux, uy = (bx - ax) / length, (by - ay) / length
    runs = geom["runs"]

    def along_off(x, y):
        dx, dy = x - ax, y - ay
        return dx * ux + dy * uy, dx * uy - dy * ux

    errs, covered, stray, nofix, nofix_run, nofix_max = [], [], 0.0, 0.0, 0.0, 0.0
    for stroke in strokes:
        pts = [(along_off(x, y), ok) for x, y, ok in stroke]
        errs += [abs(o) for (_, o), _ in pts]
        nofix_run = 0.0
        for ((a1, o1), ok1), ((a2, o2), ok2) in zip(pts, pts[1:]):
            seg = math.hypot(a2 - a1, o2 - o1)
            if not (ok1 and ok2):
                nofix += seg
                nofix_run += seg
                nofix_max = max(nofix_max, nofix_run)
            else:
                nofix_run = 0.0
            if abs(o1) <= LATERAL_TOL and abs(o2) <= LATERAL_TOL:
                covered.append((min(a1, a2), max(a1, a2)))
            else:
                stray += seg
    cov = _merge(covered)
    total_cov = sum(b - a for a, b in cov)
    in_plan = sum(_overlap(cov, a, b) for a, b in runs)

    starts, ends = [], []
    for a, b in runs:   # painted ends of each dash, from the coverage near it
        near = [(x, y) for x, y in cov if y > a - 0.6 and x < b + 0.6]
        if near:
            starts.append(min(x for x, _ in near) - a)
            ends.append(max(y for _, y in near) - b)
    both = [abs(v) for v in starts + ends]

    gaps, gap_len, missed = 0, 0.0, 0
    for a, b in runs:
        pos = a
        for x, y in cov:
            if y <= pos or x >= b:
                continue
            if x - pos > GAP_MIN:
                gaps += 1
                gap_len += x - pos
            pos = max(pos, y)
        if b - pos > GAP_MIN:
            gaps += 1
            gap_len += b - pos
        if _overlap(cov, a, b) < 0.5 * (b - a):
            missed += 1
    return {
        "max_cm": round(max(errs) * 100, 1) if errs else None,
        "mean_cm": round(sum(errs) / len(errs) * 100, 1) if errs else None,
        "gaps": gaps, "gap_cm": round(gap_len * 100),
        "over_cm": round((total_cov - in_plan + stray) * 100),
        "dashes": len(runs), "missed": missed,
        "nofix_cm": round(nofix * 100), "nofix_max_cm": round(nofix_max * 100),
        "ends_max_cm": round(max(both) * 100, 1) if both else None,
        "ends_mean_cm": round(sum(both) / len(both) * 100, 1) if both else None,
        "start_bias_cm": round(sum(starts) / len(starts) * 100, 1) if starts else None,
        "end_bias_cm": round(sum(ends) / len(ends) * 100, 1) if ends else None,
        "n_ends": len(both),
        "points": len(errs),
    }
