"""Paths the fake rover walks, in pitch coordinates.

Coordinates follow Ian's app: x is across from the left touchline, y is up the
pitch from the first try line (or goal line), both in metres.
"""

import math


class Path:
    def __init__(self, name, points):
        if len(points) < 2:
            raise ValueError("a path needs at least two points")
        self.name = name
        self.points = [tuple(map(float, p)) for p in points]
        self.lengths = [math.dist(a, b) for a, b in zip(self.points, self.points[1:])]
        self.length = sum(self.lengths)
        if self.length <= 0:
            raise ValueError("path has zero length")

    def at(self, distance):
        """Point and travel direction after walking `distance` metres. Loops forever.

        Returns (x, y, course) where course is degrees clockwise from the +y axis.
        """
        d = distance % self.length
        for (a, b), seg in zip(zip(self.points, self.points[1:]), self.lengths):
            if seg == 0:
                continue
            if d <= seg:
                t = d / seg
                x = a[0] + (b[0] - a[0]) * t
                y = a[1] + (b[1] - a[1]) * t
                course = math.degrees(math.atan2(b[0] - a[0], b[1] - a[1])) % 360
                return x, y, course
            d -= seg
        # floating point fall-through: end of the last segment
        a, b = self.points[-2], self.points[-1]
        return b[0], b[1], math.degrees(math.atan2(b[0] - a[0], b[1] - a[1])) % 360


def line(length=50.0):
    """Walk up a straight line and back."""
    return Path("line", [(0, 0), (0, length), (0, 0)])


def rectangle(width=20.0, height=10.0):
    """The Stage 2 test rectangle: 20 m x 10 m, walked once round."""
    return Path("rect", [(0, 0), (width, 0), (width, height), (0, height), (0, 0)])


def pitch(length=100.0, width=70.0, in_goal=10.0):
    """A rugby union pitch outline (Ian's default size), then the try lines and halfway.

    Walks the dead-ball lines and touchlines, then the first try line, halfway
    and the second try line, joined along the touchlines, and back to the start.
    """
    g, L, W = in_goal, length, width
    pts = [
        (0, -g), (W, -g), (W, L + g), (0, L + g), (0, -g),  # outline
        (0, 0), (W, 0),            # first try line
        (W, L / 2), (0, L / 2),    # halfway
        (0, L), (W, L),            # second try line
        (W, L + g), (0, L + g), (0, -g),  # back to the start
    ]
    return Path("pitch", pts)


def by_name(name):
    makers = {"line": line, "rect": rectangle, "pitch": pitch}
    if name not in makers:
        raise ValueError(f"unknown path {name!r}, pick one of {', '.join(makers)}")
    return makers[name]()
