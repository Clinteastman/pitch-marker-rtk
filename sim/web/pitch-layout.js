/* Rugby union marking job, as a list of steps in pitch metres.

   Same shape as the steps in Ian's app (Gogzee/pitch-marker, index.html), so
   the guidance can move across to it later:
     x  across from the left touchline
     y  up the pitch from the first try line
     {kind:'peg',  title, text, pts:[[name, [x, y]], ...]}
     {kind:'line', title, text, from:[x, y], to:[x, y]}
     {kind:'line', ..., dashes:[[d0, d1], ...]}           dashed across the pitch: d is x
     {kind:'line', ..., dashes:[[d0, d1], ...], along:true} dashed up the pitch: d is y
     {kind:'done', title, text}
   Ian's repo has no licence, so no code is copied from it. This file only
   follows the same data shape, and the same pitch sizes and dash positions,
   so a line here lands where his diagram draws it.

   Works in a browser (window.PitchLayout) and in Node (require). */
(function (root, factory) {
  if (typeof module === "object" && module.exports) module.exports = factory();
  else root.PitchLayout = factory();
})(typeof self !== "undefined" ? self : this, function () {
  "use strict";

  /* Ian's defaults for rugby union: 100 m between try lines, 70 m wide, 10 m in-goal. */
  const UNION = {len: 100, wid: 70, goal: 10};

  function rugbyUnion(size) {
    const s = Object.assign({}, UNION, size || {});
    const L = s.len, W = s.wid, G = s.goal, H = L / 2, mid = W / 2;
    const steps = [];
    const peg = (title, text, pts) => steps.push({kind: "peg", title, text, pts});
    const line = (title, text, from, to, extra) => steps.push(Object.assign({kind: "line", title, text, from, to}, extra));

    /* corners and halfway on the left touchline */
    peg("Peg A", "Left-hand corner of the first try line.", [["A", [0, 0]]]);
    peg("Peg B", "Left-hand corner of the far try line.", [["B", [0, L]]]);
    peg("Peg M (halfway)", "Halfway up the left touchline.", [["M", [0, H]]]);
    peg("Peg C", "Right-hand corner of the first try line.", [["C", [W, 0]]]);
    peg("Peg D", "Right-hand corner of the far try line.", [["D", [W, L]]]);
    peg("Check it is square", "With the rover the corners are placed from the setup pegs, so they are square already.", []);
    peg("Dead-ball pegs, near end", "Each touchline carried on past the first try line.", [["E", [0, -G]], ["F", [W, -G]]]);
    peg("Dead-ball pegs, far end", "Each touchline carried on past the far try line.", [["G", [0, L + G]], ["H", [W, L + G]]]);
    const cross = [5, 22, H - 10, H, H + 10, L - 22, L - 5];
    peg("Side pegs", "A peg on both touchlines at each cross line.", cross.flatMap(y => [["", [0, y]], ["", [W, y]]]));

    /* outline, then the try lines */
    line("Left touchline", "Solid, E to G.", [0, -G], [0, L + G]);
    line("Far dead-ball line", "Solid, G to H.", [0, L + G], [W, L + G]);
    line("Right touchline", "Solid, H to F.", [W, L + G], [W, -G]);
    line("Near dead-ball line", "Solid, F to E.", [W, -G], [0, -G]);
    line("Near try line", "Solid, A to C.", [0, 0], [W, 0]);
    line("Far try line", "Solid, D to B.", [W, L], [0, L]);

    /* solid cross lines, walked alternate ways so there is no walk back */
    let flip = false;
    for (const [name, y] of [["22 m", 22], ["Halfway", H], ["22 m", L - 22]]) {
      line(name + " line", "Solid, touchline to touchline.", flip ? [W, y] : [0, y], flip ? [0, y] : [W, y]);
      flip = !flip;
    }

    /* dashed cross lines: dash ends are x, from the left touchline */
    for (const [name, y] of [["Near 5 m line", 5], ["Near 10 m line", H - 10], ["Far 10 m line", H + 10], ["Far 5 m line", L - 5]]) {
      const dashes = name.includes("5 m")
        ? [[2.5, 7.5], [12.5, 17.5], [mid - 7.8, mid - 2.8], [mid + 2.8, mid + 7.8], [W - 17.5, W - 12.5], [W - 7.5, W - 2.5]]
        : [5, 15, mid - 10, mid, mid + 10, W - 15, W - 5].map(c => [c - 2.5, c + 2.5]);
      line(name, "Dashed. Paint only where it says paint.", [0, y], [W, y], {dashes});
    }

    /* dashed lines up the pitch: dash ends are y, from the first try line */
    const along = [[5, 10], [19.5, 24.5], [H - 12.5, H - 7.5], [H - 2.5, H + 2.5], [H + 7.5, H + 12.5], [L - 24.5, L - 19.5], [L - 10, L - 5]];
    for (const [x, label] of [[5, "5 m in from the left"], [15, "15 m in from the left"], [W - 15, "15 m in from the right"], [W - 5, "5 m in from the right"]]) {
      line("Dashed line, " + label, "Dashed, up the pitch.", [x, 0], [x, L], {dashes: along, along: true});
    }
    line("Centre mark", "A short line 0.5 m long across the middle of halfway.", [mid, H - 0.25], [mid, H + 0.25]);

    steps.push({kind: "done", title: "Pitch finished", text: "Walk round and check the lines."});
    return steps;
  }

  /* The two pegs the rover is stood on to tie the pitch to the ground. */
  function defaultSetup(size) {
    const s = Object.assign({}, UNION, size || {});
    return [{name: "A", pt: [0, 0]}, {name: "C", pt: [s.wid, 0]}];
  }

  return {UNION, rugbyUnion, defaultSetup};
});
