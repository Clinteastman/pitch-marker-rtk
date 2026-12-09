"""A simulated person pushing a transfer-wheel line marker, steered only by the phone.

It never sees the plan. Like a real person it only knows what the phone says
(and where the physical setup pegs are), so a mistake in the guidance shows up
as paint in the wrong place. Human bits, kept simple:

- reaction: it acts on the screen as it was `react` seconds ago (0.4 s)
- wobble: a slowly wandering sideways drift while walking
- dead band: it does nothing while it is within 2 cm of the line
- the wheel: it puts the front down or lifts it when the big cue says NOW,
  a reaction time later, give or take a small random timing error each time
- it stops walking when the screen greys out, and starts again when it comes back

The machine: the paint wheel is at the front. Lifting the front tips the
machine back on its rear wheels by 5 to 10 degrees, so an antenna 0.4 m up
moves back a few cm (and a little sideways) while the front is up on a line.
The antenna may also sit `antenna_offset` behind the wheel and `antenna_side` to its left. The rover is
given the antenna position; the walker's own x, y is the wheel, which is
where the paint goes.

Positions are true pitch metres (x across, y up the pitch). The rover adds the
receiver's noise on top. Plug it into Rover as the path: Rover calls advance().
"""

import math
import random
from collections import deque

WHEEL_DOWN = ("painting", "down-now")   # cue states that mean the wheel should be down (web/guidance.js)


def _clip(v, lo, hi):
    return lo if v < lo else hi if v > hi else v


class Walker:
    def __init__(self, start=(-3.0, -14.0), seed=None, react=0.4, walk_speed=1.4, paint_speed=1.1,
                 accel=1.0, wobble=0.03, steer_gain=1.5, timing_sd=0.08, placement_sd=0.003, hold=0.3,
                 antenna_offset=0.0, antenna_height=0.4, tip=True, antenna_side=0.0):
        self.name = "walk"
        self.length = 0.0                 # Path compatibility: there is no fixed route
        self.rng = random.Random(seed)
        self.x, self.y = start            # the paint wheel
        self.bearing = 0.0                # way the machine faces, pitch degrees clockwise from +y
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
        self.hold = hold                  # the front is not flicked up and down faster than this, seconds
        self.antenna_offset = antenna_offset
        self.antenna_side = antenna_side      # the wheel is this far right of the antenna (so the antenna is left)
        self.antenna_height = antenna_height
        self.tip_on = tip
        self.tip = 0.0                    # 0 = level, 1 = fully tipped back
        self.tip_back = self.tip_side = 0.0
        self.since_toggle = 1e9
        self.drift = 0.0                  # sideways wobble velocity, m/s
        self.paint = False                # wheel down
        self.paint_step = None            # which step the person thinks they are painting
        self.eps = self._eps()
        self.screens = deque()            # (t, screen)
        self.intent = None                # "record" or "next": a button press the person wants
        self.intent_step = None           # the step the person was looking at when they pressed it
        self.asked = {}                   # button -> when pressed, so each is pressed once (again after 5 s)
        self.still = 0.0                  # seconds standing still
        self.on_peg = None                # the setup peg the wheel is stood on
        self.t = 0.0

    @property
    def speed(self):
        return math.hypot(self.vx, self.vy)

    def _eps(self):
        return _clip(self.rng.gauss(0, self.timing_sd), -0.25, 0.25)

    # ---- input ----

    def see(self, screen, t):
        """The phone's screen at time t (seconds)."""
        self.screens.append((t, screen))
        while len(self.screens) > 2 and self.screens[1][0] <= t - self.react - 0.5:
            self.screens.popleft()

    def seen(self, t, delay=None):
        """The screen as the person has taken it in: the newest one at least `delay` old."""
        delay = self.react if delay is None else delay
        s = None
        for ts, sc in self.screens:
            if ts <= t - delay + 1e-9:
                s = sc
            else:
                break
        return s

    def failed(self, what):
        """A button press did not work (say, 'hold still'): allow it again."""
        self.asked = {a: ts for a, ts in self.asked.items() if a[0] != what}

    # ---- movement ----

    def advance(self, t, dt):
        """Move on to time t. Returns the antenna's (x, y, course), like Path.at()."""
        self.t = t
        self.intent = None
        s = self.seen(t)
        want_v, side, want_paint = 0.0, 0.0, False
        mode = s.get("mode") if s else None
        if s is not None:
            self.paint_step = s.get("step")

        if s is None:
            pass
        elif mode == "setup":
            # walking to a physical peg needs no guidance: the person can see it
            self._goto(s["setupPt"], dt)
            if math.dist((self.x, self.y), s["setupPt"]) < 0.01 and s["ok"] and self.still > 2.5:
                self._press(("record", s["setupIdx"]))
            return self._report(dt, s)
        elif mode in ("info", "done"):
            if mode == "info":
                self._press(("next", s["step"]))
        elif not s["ok"]:
            pass   # grey screen: stop, front up
        elif mode == "direction":
            want_v = 0.5   # "walk a few steps": straight on, so the guidance learns which way the wheel is
        elif mode == "peg" or (mode == "line" and s.get("phase") == "approach"):
            if s.get("toTarget") and not s.get("onTarget"):
                dx, dy = s["toTarget"]
                if s["dist"] > 0.3:
                    self.bearing = math.degrees(math.atan2(dx, dy)) % 360
                    want_v = min(self.walk_speed, 0.8 * s["dist"] + (0.15 if mode == "line" else 0.0))
                else:
                    # the last bit: nudge the machine forward, back or sideways without turning it
                    h = math.radians(self.bearing)
                    ahead = dx * math.sin(h) + dy * math.cos(h)
                    right = dx * math.cos(h) - dy * math.sin(h)
                    want_v = _clip(0.8 * ahead + math.copysign(0.03, ahead), -0.3, 0.3)
                    side = _clip(0.8 * right, -0.2, 0.2)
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
            # the wheel follows the big cue, a reaction time (give or take) after it changes
            sp = self.seen(t, self.react + self.eps)
            want_paint = bool(sp and sp.get("ok") and sp.get("step") == s["step"]
                              and (sp.get("cue") or {}).get("state") in WHEEL_DOWN)

        self.since_toggle += dt
        # a grey screen means front up at once; otherwise no flicking the front up and down
        if want_paint != self.paint and (self.since_toggle >= self.hold or not (s and s.get("ok"))):
            self.paint = want_paint
            self.since_toggle = 0.0
            self.eps = self._eps()
        self._move(want_v, side, dt)
        return self._report(dt, s)

    def _steer(self, off):
        """Sideways speed to the person's right. off: + = the screen says I am right of the line."""
        if abs(off) <= 0.02:     # close enough: leave it alone
            return 0.0
        return _clip(-self.steer_gain * off, -0.2, 0.2)

    def _press(self, what):
        if what not in self.asked or self.t - self.asked[what] > 5.0:
            self.asked[what] = self.t
            self.intent = what[0]
            self.intent_step = self.paint_step if what[0] == "next" else None

    def _goto(self, pt, dt):
        dx, dy = pt[0] - self.x, pt[1] - self.y
        d = math.hypot(dx, dy)
        self.paint = False
        if d < 0.01:
            if self.on_peg != tuple(pt):   # stand the wheel on the peg, give or take a few mm
                self.on_peg = tuple(pt)
                self.x = pt[0] + self.rng.gauss(0, self.placement_sd)
                self.y = pt[1] + self.rng.gauss(0, self.placement_sd)
            self.v = self.vx = self.vy = 0.0
            self.still += dt
            return
        self.on_peg = None
        if d > 0.3:
            self.bearing = math.degrees(math.atan2(dx, dy)) % 360
            self._move(min(self.walk_speed, 1.0 * d + 0.05), 0.0, dt, cap=d)
        else:   # the last bit: slide the wheel on without turning the machine
            h = math.radians(self.bearing)
            ahead = dx * math.sin(h) + dy * math.cos(h)
            right = dx * math.cos(h) - dy * math.sin(h)
            self._move(_clip(1.0 * ahead + math.copysign(0.05, ahead), -0.35, 0.35), _clip(1.0 * right, -0.2, 0.2), dt, cap=d)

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

    def _report(self, dt, s):
        """Where the antenna is: behind the wheel by antenna_offset, and further back while tipped."""
        tipped = (self.tip_on and not self.paint and s is not None and s.get("mode") == "line"
                  and s.get("phase") in ("mark", "back") and s.get("ok"))
        if tipped and self.tip == 0.0:   # a new lift: how far back it tips, and any lean
            ang = math.radians(self.rng.uniform(5, 10))
            self.tip_back = self.antenna_height * math.sin(ang)
            self.tip_side = self.rng.uniform(-0.02, 0.02)
        self.tip = _clip(self.tip + (dt / 0.3 if tipped else -dt / 0.3), 0.0, 1.0)
        h = math.radians(self.bearing)
        fx, fy, rx, ry = math.sin(h), math.cos(h), math.cos(h), -math.sin(h)
        back = self.antenna_offset + self.tip * self.tip_back
        side = self.tip * self.tip_side - self.antenna_side
        ax, ay = self.x - back * fx + side * rx, self.y - back * fy + side * ry
        course = math.degrees(math.atan2(self.vx, self.vy)) % 360 if self.speed > 0.05 else self.bearing
        return ax, ay, course
