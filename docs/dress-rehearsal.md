# Dress rehearsal on the PC

Before anyone buys parts, every piece of rover software we have was run together on one PC, with real RTK2go corrections, marking a whole rugby pitch. This page says how to run it, what happened, what broke and was fixed, and what still needs real hardware.

## What is chained together

```
  RTK2go (mount Dclt)          the fake caster
  or ------------------------- (pmsim caster)
           |  NTRIP, the firmware's own client
           v
  firmware core built for the PC (firmware/host, pmrover_host)
      |  UART over TCP: NMEA out 10 times a second, RTCM in
      v
  fake LG290P (pmsim receiver), carried by the simulated walker
      only reaches RTK fixed while good RTCM keeps arriving

  firmware core  --- serves the pitch page and the /rover WebSocket ("Wi-Fi") --->
  Chrome at phone size (412 x 915), running the real sim/web/pitch.html
      |  the page's screen goes to the walker over a side channel (?sim=...)
      v
  the walker reads the screen 0.4 s late and does what it says:
  walks, turns, puts the wheel down, lifts it, presses Record and Next
```

- The corrections really travel caster, then firmware NTRIP client, then UART, then receiver. If they stop, the receiver drops to float after 5 s and to plain GPS after 10 s. After a gap that long it needs 8 s of float to get fixed again.
- The page is the real phone page, loaded from the firmware's own web server, in a real Chrome with a phone-sized touch screen. Every press is a real click on the page.
- Between Chrome and the firmware sits a small relay that plays the part of the phone's Wi-Fi, so it can drop or go silent on cue.
- The paint is scored from the walker's true position (which only the simulator knows) against the plan, with the same scoring as the rest of the simulator: cm off the line, put-down and lift bias, gaps, overspray and missed dashes.

## How to run it

On Windows, from the `sim` folder:

```powershell
.\rehearse.ps1
```

That builds the firmware core, installs what Python needs, and runs A, B and C side by side (about 55 minutes). Results, logs and screenshots go to `sim\logs\rehearsal\<run>`. Options:

- `.\rehearse.ps1 -Runs C` runs just one.
- `.\rehearse.ps1 -Quick` uses a 60 m x 40 m pitch, to check everything starts.
- Run A needs the RTK2go email in `sim\ntrip.env` (git-ignored) or `$env:RTK2GO_EMAIL`. B and C need nothing outside the PC.

It needs CMake, Ninja, MSYS2 UCRT64 g++ (as in [firmware/README.md](../firmware/README.md)), Python, and Google Chrome.

One run by hand:

```powershell
.venv\Scripts\python -m pmsim rehearse --caster fake --setup place --faults all --out logs\mine
```

`--caster rtk2go --mount Dclt` for the real caster, `--setup pegs` or `place`, `--faults caster-drop,reload` (or `all`; the caster faults only work with the fake caster), `--size 100,70,10`, `--headed` to watch Chrome. `python -m pmsim rehearse --help` lists the rest.

**Being kind to RTK2go.** Run A opens one connection for the whole job. The firmware never retries sooner than 5 s and backs off further on refusals. Do not run A in a loop.

## What each run does

All runs mark a full 100 m x 70 m pitch with 10 m in-goals (18 lines, 64 dashes, 28 steps), facing 37 degrees, as a real person would:

1. Set the wheel offset with a tape measure (3 cm and 2 cm out on purpose), then calibrate it on a spare peg: wheel on the peg, Record 1, turn the machine round, wheel back on the peg, Record 2, Save. True offset: 25 cm ahead, 10 cm right.
2. Set up the pitch:
   - **Two pegs** (A and C): walk the wheel onto each peg and press Record.
   - **Placed on the map grid** (B): stand on peg A, open "Place on map", turn the pitch, drag peg A onto the machine, "Move to here", OK.
3. Mark every line and dash in order, following the cues: go to start, PUT DOWN soon / now, PAINTING, LIFT FRONT, LIFT NOW, BACK UP, and the setup pegs.

## Results

Run on 9 December 2026. All three marked the whole pitch, every step in order (0 to 27), with no dash missed.

| | A | B | C |
|---|---|---|---|
| Corrections | **real RTK2go**, mount Dclt | fake caster | fake caster |
| Pitch set up by | two pegs | placed on the map grid | two pegs |
| Faults | none | none | all six (below) |
| **Max / mean cm off the line** | **9.2 / 2.2** | **8.3 / 2.3** | **7.3 / 2.1** |
| Dash ends max / mean cm | 27.2 / 8.8 | 24.2 / 8.3 | 52.6 / 9.3 |
| Put down / lift bias cm | +6.2 / -0.3 | +6.5 / +0.4 | +7.1 / +0.7 |
| Gaps (total) | 59 (713 cm) | 51 (646 cm) | 57 (769 cm) |
| Overspray | 354 cm | 332 cm | 385 cm |
| **Missed dashes** | **0 of 64** | **0 of 64** | **0 of 64** |
| Paint laid with no fix (longest) | 0 | 0 | 142 cm (34 cm) |
| **Paint called with no fix** | **0** | **0** | **0** |
| Painted twice | 0 | 0 | 224 cm, on the 6 faulted lines |
| Pegs (worst) | 23 (5.1 cm) | 23 (5.6 cm) | 23 (5.5 cm) |
| Setup pegs off by | 0.8 cm, facing 37.007 degrees | 0.0 cm, facing 37 degrees | 0.9 cm, facing 37.006 degrees |
| Wheel offset calibrated (true 25 ahead, 10 right) | 26 ahead, 9 right | 25 ahead, 10 right | 25 ahead, 10 right |
| Time / walked | 52.0 min / 3778 m | 50.2 min / 3635 m | 53.3 min / 3786 m |
| Caster connections | **1** | 1 | 3 (two faults) |
| RTCM through the firmware | 4.64 MB, 0 bad | 4.35 MB, 0 bad | 4.57 MB, 0 bad |
| UART write fails, NMEA dropped, bad lines to the phone | 0, 0, 0 | 0, 0, 0 | 0, 0, 0 |

What the columns mean:

- **Max / Mean cm**: how far the paint lies from where the line should be.
- **Dash ends**: how far each painted stretch starts or stops from where it should.
- **Put down / lift bias**: plus means the paint starts or stops late, minus early. The put-down bias is the walker's 0.4 s reaction time, which the page's early warning mostly takes out.
- **Gaps**: bare stretches longer than 5 cm inside a dash, including a late start at its front end (about 12 cm each on average here).
- **Paint called with no fix**: times the page told the walker to paint without RTK fixed. Should be 0.
- **Pegs**: how far the wheel was from each peg the page sent the walker to.
- **Setup pegs off by**: how far the pitch the page worked out sits from the true one.

Notes on the runs:

- **A, real RTK2go.** One NTRIP connection for all 52 minutes, 1488 bytes a second, 25,934 RTCM frames, none bad, 14 message types (GPS, GLONASS, Galileo and BeiDou observations, station and antenna details, ephemerides). The receiver only reached RTK fixed because those corrections really arrived through the firmware.
- **A, calibration.** The walker turned 173 degrees instead of 180 between the two records, and the page said so ("aim for 180"). The result was 1 cm out each way, which may be part of why A's worst point is a little higher than B and C.
- **B, map grid.** The script set the turn to exactly 37 degrees and stood on peg A for "Move to here", so the 0.0 cm is the best case. A person turning the pitch by eye on a real map will be a little out; "Move to here" fixes the position but not the turn.
- **C, dash ends.** The 52.6 cm worst dash end is on "Dashed line, 5 m in from the left", which had no fault on it (the nearest was 3 minutes earlier). Every other dash end in C is under 27 cm, as in A and B. Most likely one slow reaction from the walker (its timing has a small random error); it was not looked into further.
- **Paint laid with no fix** in C is the walker's reaction time after the screen said LIFT NOW (no RTK fix). The page never once asked for paint without a fix.
- A and B ran on the firmware built from this branch before the watchdog in bug 2 below was added; it only acts when the link goes silent, which never happened in A or B. C ran on the code as committed.

## Faults

Run C set off six faults, each while the walker was painting or about to lift, on the full pitch. Times are from the fault to what the walker saw on the screen.

| Fault | Where | Screen showed it | Wheel up | Guidance back | Painted twice |
|---|---|---|---|---|---|
| Caster drops the connection | Left touchline, 40 m along, painting | 4.5 s (fix lost) | 4.7 s | 5.6 s | 17 cm |
| Corrections stall for 30 s (connection stays open) | Far try line, 20 m along, painting | 4.5 s (fix lost) | 4.9 s | 42.6 s | 42 cm |
| Wi-Fi to the page drops for 5 s | Halfway line, 30 m along, painting | at once (LINK LOST) | 0.2 s | 6.2 s | 8 cm |
| RTK fix lost for 6 s (the receiver's own fault) | Near 5 m line, 13.5 m along, painting | 0.1 s | 0.5 s | 6.1 s | 38 cm |
| Wi-Fi goes silent for 8 s without closing | Far 10 m line, 33 m along, painting | 0.5 s (position stale) | 0.9 s | 8.2 s | 90 cm |
| Page reloaded | Dashed line 15 m in from the left, 52 m along, about to lift | at once | 0.4 s | 0.2 s | 29 cm |

For every fault:

- **Paint stopped when it should.** The screen went to LIFT NOW as soon as the page knew, and the walker lifted within its reaction time. The page never asked for paint without an RTK fix (0 times in the whole run).
- **Guidance came back by itself.** No button presses were needed, not even after the reload.
- **No line painted twice or skipped.** Steps went 0 to 27 in order, no dash was missed, and no line was walked again. The only paint laid twice is the short stretch in the "Painted twice" column: what the walker laid in its reaction time, which the page then backed up over (BACK UP to where the paint stopped) and painted again. See decision 3 below.
- **The job carried on at the right step.** After each fault the same line carried on from where the paint stopped. After the reload the page reconnected by itself and showed "Carried on where the job was: Dashed line, 15 m in from the left" and BACK UP 64 cm.

How each one is recovered:

- **Caster drop.** The receiver drops to float after 5 s without corrections. The firmware sees the closed connection, waits its 5 s and reconnects, and the receiver is fixed again as soon as corrections arrive (in the simulator it only has to sit 8 s in float after a gap of more than 10 s).
- **Corrections stall.** The connection stays open but nothing comes. The firmware only gives up after 30 s with no data, then waits 5 s and reconnects, and after that long a gap the receiver needs 8 s of float. 42.6 s in all. See decision 1.
- **Wi-Fi drop.** The page tries again every 2 s.
- **Wi-Fi silent.** The page notices 3 s with no status from the rover and reconnects.
- **Reload.** See bug 3 below.

Before the fixes below, on the old page: the Wi-Fi drop never recovered (stuck for 8 minutes until the run gave up), and the reload put the job back to step 0, peg A, and only got guidance back after 100 s and two button presses.

## Bugs found and fixed

1. **The WebSocket never came back by itself.** [wifi-protocol.md](wifi-protocol.md) already said the page should reconnect after Wi-Fi drops, but it did not: after a drop the page showed LINK LOST for good. In a rehearsal on the old page (60 m x 40 m test pitch) the walker stood on the Halfway line from minute 18 until the run gave up at minute 26. Now the page tries again every 2 s until it is back.
2. **A link that goes silent without closing was never noticed.** When Wi-Fi vanishes the socket can stay "open" with nothing coming through. The page now treats 3 s of silence (the rover sends a status every second) as a lost link, and a socket that has not opened within 5 s as a failed try.
3. **Reloading the page lost the job.** A reload (or the phone killing the tab in the background) showed CONNECT, and after Connect and "Use saved setup" the job went back to step 0, peg A. On the old page it took 100 s to get guidance back, and the walker would have had to skip forward by hand. Now the page keeps the job on the phone (step, what is marked, how far along the line), reconnects by itself if it was connected before, and carries on at the same step with the note "Carried on where the job was: ...". If the paint was part way along a line it says BACK UP to where the paint stopped, then PUT DOWN NOW there. A job older than 2 hours is not carried on. Finishing the job or "Redo setup" clears it.

Tests for these:

- `sim/tests/js/guidance.test.js`: three new tests for carrying on after a reload (mid-dash, after rolling on past the stop, during the pegs).
- `sim/tests/test_rehearsal.py`: the fault hooks, the walker's side channel, the Wi-Fi relay, how paint laid twice is measured, and the real page in Chrome served by the real firmware core: it gets its link back by itself after a drop and after a silent link, and carries on after a reload. That last test failed on the page without the watchdog, as it should.

All tests pass: simulator 87 (pytest), page 40 (`node --test`), firmware core 60 (`pmcore_tests`).

## Decisions for Chris and Ian

These were left as they are, because they are a choice, not a bug:

1. **How long the firmware waits on a silent caster.** It counts 30 s with no data as a dropped caster. In the stall fault that, plus the 5 s wait before reconnecting and 8 s of float, kept guidance away for about 43 s. A shorter limit (say 10 s) gets back sooner but reconnects more often on a slow phone signal.
2. **The carry-on rules after a reload.** Picked here: carry on by itself within 2 hours, reconnect by itself if the page was connected before the reload, clear the job when finished or on "Redo setup". Worth a look before it goes on a real phone.
3. **The short stretch painted twice after a fault.** When the fix or the link goes mid-dash, the walker keeps painting for its reaction time before lifting (8 to 90 cm in run C; longest when the Wi-Fi went silent, because the page only knows the position is stale after 0.5 s). The page then backs up to where it last knew the paint stopped and paints from there, so that stretch gets two coats. The alternative is to carry on from where the wheel actually lifted, which risks a gap instead. Two coats seems the better mistake.
4. **The painted trail on the moving map is lost after a reload.** Only the picture: the job itself carries on. Keeping it would mean storing every painted point on the phone.
5. **Beeps and buzzes need a tap after a reload.** Browsers do not allow sound or vibration until the page has been touched. The screen cues still work.
6. **Bluetooth cannot reconnect by itself.** Browsers need a tap to open a Bluetooth link. After a reload on Bluetooth the page still carries on the job, but the user must press Bluetooth.
7. **Short pitches give overlapping dashes.** On a 60 m x 40 m test pitch some dashes from Ian's layout overlap. It does not happen on a full-size pitch.

## Still needs real hardware

None of this proves:

- How the real LG290P behaves: how fast it gets fixed, how long it holds fixed when corrections stop (the simulator drops it after 5 s, the real one may hold longer), and how it copes under trees, near stands and at walking pace.
- The ESP32 itself: Wi-Fi and Bluetooth range and dropouts, the hotspot join, `rover.local`, the UART at full rate, power cuts.
- The phone hotspot as the internet link for RTK2go, and what a weak mobile signal does to the corrections.
- Real phones: the screen in sunlight, keeping the screen awake (wake lock), the tab being killed in the background, iPhone Safari (no Bluetooth in Safari at all), sound and vibration.
- A real person's reaction time and how early the cues need to come. The simulator uses 0.4 s.
- The real paint wheel: how wide and how sharp the line is, and the true antenna-to-wheel offset on the built machine.
- Battery life over a full job.
- Tape-measure checks on real grass ([test-plan.md](test-plan.md), stages 1 to 3).

## Screenshots

From the runs, at phone size (412 x 915).

| | |
|---|---|
| ![Wheel offset measured on a peg](images/rehearsal/A-02-calibrate.jpg) | ![Placing the pitch on the map grid, peg A snapped to the machine](images/rehearsal/B-05-place-snapped.jpg) |
| Wheel offset measured on a peg (run A, the walker turned 173 degrees) | Pitch placed on the map grid, peg A moved to the machine (run B) |
| ![Walking to a setup peg](images/rehearsal/A-06-peg.jpg) | ![Put down soon](images/rehearsal/A-09-put-down-soon.jpg) |
| A peg to put in (run A) | Early warning before the paint starts (run A, real RTK2go) |
| ![Lift now, no RTK fix](images/rehearsal/C-fault-lift-now.jpg) | ![Back up to where the paint stopped](images/rehearsal/C-fault-back-up.jpg) |
| Caster dropped: LIFT NOW, fix gone to float (run C) | Fix back: BACK UP to where the paint stopped (run C) |
| ![After a reload the page carried on](images/rehearsal/C-fault-reload-after.jpg) | ![Pitch done](images/rehearsal/A-13-done.jpg) |
| Page reloaded mid-line: it reconnected and carried on (run C) | Pitch done (run A) |
