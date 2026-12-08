# Test plan: prove it before anyone pays for it

The club should only fund this once it is shown to work. Each stage has a small cost and a clear pass / fail check. If a stage fails, stop and rethink before spending more.

## Stage 1: bench test (cheapest possible)

**Spend:** two receivers and antennas, the cheapest option in [parts.md](parts.md). Funded by the builders, not the club.

**Setup:** one receiver as a temporary base on a tripod or post, one as the rover. Corrections go direct (cable, radio or the phone), no roof install yet.

**Pass if:**
- [ ] Rover gets an RTK **fixed** solution (not just "float") within 5 minutes of switching on.
- [ ] Fix holds while walking around an open field.
- [ ] Position updates at least 10 times a second.
- [ ] Standing still on a peg for 1 minute, position stays within 2 cm.
- [ ] Walking away and coming back to the same peg, position repeats within 3 cm.

## Stage 2: phone and guidance

**Spend:** nothing extra (software only, plus an ESP32 if the receiver has no Bluetooth).

**Pass if:**
- [ ] Phone receives positions over Bluetooth with no noticeable lag.
- [ ] Guidance screen updates smoothly at walking pace.
- [ ] Mark a 20 m x 10 m rectangle using only the app. Both diagonals measure within 3 cm of each other with a tape.
- [ ] Someone who did not build it can follow the screen and mark a straight line.

## Stage 3: full pitch trial

**Spend:** nothing extra.

**Pass if:**
- [ ] Mark one full pitch with the app alone.
- [ ] Check with a tape: overall length and width within 5 cm, diagonals within 5 cm of each other, corners square.
- [ ] Time taken is no worse than doing it by hand.
- [ ] Repeat the following week from the saved layout: lines land on the old ones.

## Stage 4: permanent base (club funding decision)

Only once stages 1 to 3 pass. Show the committee the stage 3 results, the actual parts cost, and the saving against paying for a robot.

**Spend:** roof antenna mount, weatherproof box, power and internet for the base. Move one of the trial receivers to the roof.

**Pass if:**
- [ ] Base streams corrections through the caster all day without dropping.
- [ ] Rover gets a fix anywhere on the site using phone data.
- [ ] Saved pitch layouts still line up after the base moves to the roof (re-survey the corners once if needed).

## Results log

Record each test here: date, kit used, conditions (weather, trees, buildings), pass / fail, notes.

| Date | Stage | Kit | Result | Notes |
|------|-------|-----|--------|-------|
|      |       |     |        |       |
