"""A simulated person pushing the line marker, steered only by the guidance screen.

It never sees the plan. Like a real person it only knows what the phone says
(and where the physical setup pegs are), so a mistake in the guidance shows up
as paint in the wrong place. Human bits, kept simple:

- reaction: it acts on the screen as it was `react` seconds ago (0.4 s)
- wobble: a slowly wandering sideways drift while walking
- dead band: it does nothing while the screen says "On line"
- paint timing: it reads the "paint on in ..." distance and tries to press
  on time, with a small random timing error each press
- it stops walking when the screen greys out, and starts again when it comes back

Positions are true pitch metres (x across, y up the pitch). The rover adds the
receiver's noise on top. Plug it into Rover as the path: Rover calls advance().
"""

import math
import random
from collections import deque


def _clip(v, lo, hi):
    return lo if v < lo else hi if v > hi else v


class Walker:
    def __init__(self, start=(-3.0, -14.0), seed=None, react=0.4, walk_speed=1.4, paint_speed=1.1,
                 accel=1.0, wobble=0.03, steer_gain=1.5, timing_sd=0.08, placement_sd=0.003, hold=0.3):
        self.name = "walk"
        self.length = 0.0                 # Path compatibility: there is no fixed route
        self.rng = random.Random(seed)
        self.x, self.y = start
        self.bearing = 0.0                # way the person faces, pitch degrees clockwise from +y
        self.v = 0.0                      # forward speed, m/s
        self.vx = self.vy = 0.0           # actual velocity
        self.react = react
        self.walk_speed = walk_speed
        self.paint_speed = paint_speed
        self.accel = accel
        self.wobble = wobble
        self.steer_gain = steer_gain
        self.timing_sd = timing_sd
        self.placement_sd = placement_sd
        self.hold = hold                  # a trigger is not flicked faster than this, seconds
        self.since_toggle = 1e9
        self.drift = 0.0                  # sideways wobble velocity, m/s
        self.paint = False                # trigger held
        self.paint_step = None            # which step the person thinks they are painting
        self.eps = self.rng.gauss(0, timing_sd)
        self.screens = deque()            # (t, screen)
        self.intent = None                # "record" or "next": a button press the person wants
        self.asked = {}                   # button -> when pressed, so each is pressed once (again after 5 s)
        self.still = 0.0                  # seconds standing still
        self.on_peg = None                # the setup peg the pole is stood on
        self.t = 0.0

    @property
    def speed(self):
        return math.hypot(self.vx, self.vy)

    # ---- input ----

    def see(self, screen, t):
        """The phone's screen at time t (seconds)."""
        self.screens.append((t, screen))
        while len(self.screens) > 2 and self.screens[1][0] <= t - self.react:
            self.screens.popleft()

    def seen(self, t):
        """The screen as the person has taken it in: the newest one at least `react` old."""
        s = None
        for ts, sc in self.screens:
            if ts <= t - self.react + 1e-9:
                s = sc
            else:
                break
        return s

    def failed(self, what):
        """A button press did not work (say, 'hold still'): allow it again."""
        self.asked = {a: ts for a, ts in self.asked.items() if a[0] != what}

    # ---- movement ----

    def advance(self, t, dt):
        """Move on to time t. Returns (x, y, course) like Path.at()."""
        self.t = t
        self.intent = None
        s = self.seen(t)
        want_v, side, want_paint = 0.0, 0.0, False
        mode = s.get("mode") if s else None

        if s is None:
            pass
        elif mode == "setup":
            # walking to a physical peg needs no guidance: the person can see it
            self._goto(s["setupPt"], dt)
            if math.dist((self.x, self.y), s["setupPt"]) < 0.01 and s["ok"] and self.still > 2.5:
                self._press(("record", s["setupIdx"]))
            return self._report()
        elif mode in ("info", "done"):
            if mode == "info":
                self._press(("next", s["step"]))
        elif not s["ok"]:
            pass   # grey screen: stop, paint off
        elif mode == "peg" or (mode == "line" and s.get("phase") == "approach"):
            if s.get("toTarget") and not s.get("onTarget"):
                dx, dy = s["toTarget"]
                self.bearing = math.degrees(math.atan2(dx, dy)) % 360
                want_v = min(self.walk_speed, 0.8 * s["dist"] + (0.15 if mode == "line" else 0.0))
        elif mode == "line" and s.get("phase") == "back":
            ux, uy = s["dir"]
            self.bearing = math.degrees(math.atan2(ux, uy)) % 360
            want_v = -min(0.4, 0.8 * s["back"] + 0.03)
            side = self._steer(s["off"])
        elif mode == "line" and not s.get("complete"):
            ux, uy = s["dir"]
            self.bearing = math.degrees(math.atan2(ux, uy)) % 360
            want_v = min(self.paint_speed, max(0.4, s.get("len", 99) / 2))   # slow down for a short mark
            side = self._steer(s["off"])
            want_paint = self._trigger(s)

        if s is not None:
            self.paint_step = s.get("step")
        self.since_toggle += dt
        # a grey screen lets go at once; otherwise no flicking the trigger on and off
        if want_paint != self.paint and (self.since_toggle >= self.hold or not (s and s.get("ok"))):
            self.paint = want_paint
            self.since_toggle = 0.0
            self.eps = self.rng.gauss(0, self.timing_sd)
        self._move(want_v, side, dt)
        return self._report()

    def _steer(self, off):
        """Sideways speed to the person's right. off: + = the screen says I am right of the line."""
        if abs(off) <= 0.02:     # "On line": leave it alone
            return 0.0
        return _clip(-self.steer_gain * off, -0.2, 0.2)

    def _trigger(self, s):
        """Paint on or off, pressing early by the reaction time when the screen counts down."""
        want = bool(s.get("paint"))
        nc = s.get("nextChange")
        if nc is not None and self.v > 0.3:
            if nc / self.v - self.react <= self.eps:
                want = not want
        return want

    def _press(self, what):
        if what not in self.asked or self.t - self.asked[what] > 5.0:
            self.asked[what] = self.t
            self.intent = what[0]

    def _goto(self, pt, dt):
        dx, dy = pt[0] - self.x, pt[1] - self.y
        d = math.hypot(dx, dy)
        self.paint = False
        if d < 0.01:
            if self.on_peg != tuple(pt):   # stand the pole on the peg, give or take a few mm
                self.on_peg = tuple(pt)
                self.x = pt[0] + self.rng.gauss(0, self.placement_sd)
                self.y = pt[1] + self.rng.gauss(0, self.placement_sd)
            self.v = self.vx = self.vy = 0.0
            self.still += dt
            return
        self.on_peg = None
        self.bearing = math.degrees(math.atan2(dx, dy)) % 360
        self._move(min(self.walk_speed, 1.0 * d + 0.05), 0.0, dt, cap=d)

    def _move(self, want_v, side, dt, cap=None):
        step = self.accel * dt
        self.v = _clip(want_v, self.v - step, self.v + step)
        h = math.radians(self.bearing)
        fx, fy = math.sin(h), math.cos(h)          # forward
        rx, ry = fy, -fx                           # the person's right
        # wobble: a slowly wandering sideways drift, only while moving
        a = math.exp(-dt / 1.5)
        self.drift = a * self.drift + math.sqrt(1 - a * a) * self.rng.gauss(0, self.wobble)
        lat = side + (self.drift * min(1.0, abs(self.v) / self.paint_speed))
        vx, vy = self.v * fx + lat * rx, self.v * fy + lat * ry
        dx, dy = vx * dt, vy * dt
        if cap is not None:
            n = math.hypot(dx, dy)
            if n > cap:
                dx, dy = dx * cap / n, dy * cap / n
        self.x += dx
        self.y += dy
        self.vx, self.vy = dx / dt, dy / dt
        self.still = self.still + dt if math.hypot(dx, dy) < 1e-4 else 0.0

    def _report(self):
        course = math.degrees(math.atan2(self.vx, self.vy)) % 360 if self.speed > 0.05 else self.bearing
        return self.x, self.y, course
