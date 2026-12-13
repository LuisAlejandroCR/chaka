// road.test.mjs: the ramps of the road: the distance is the sum of the speed, an obstacle ends in its place and the last order
// wins. Run: node --test web/test/*.test.mjs
import assert from "node:assert/strict";
import { test } from "node:test";
import { homography, land } from "../site/js/quad.js";
import { approach, createDrive, inverse, MODES, ramp } from "../site/js/road.js";

const near = (a, b, by = 1e-6) => assert.ok(Math.abs(a - b) < by, `${a} is not ${b}`);
const matrix = homography(512, 1422, [[1159, 137], [1559, 294], [-44, 1365], [-258, 824]]), back = inverse(matrix);

/** Frames by hand: only the last one that was asked for can run. */
function byHand() {
  let now = 0, next = null, seen = [];
  const drive = createDrive((m) => seen.push(m), { next: (f) => { next = f; return 1; }, stop: () => { next = null; }, now: () => now });
  const run = (ms) => { for (const end = now + ms; now < end && next;) { now += 16; const f = next; next = null; f(now); } };
  return { drive, run, seen };
}

test("the distance of a ramp is the sum of its speed", () => {
  const r = ramp(205, 0, .4, .7);
  let sum = 0;
  for (let t = 0; t < r.end; t += 1e-4) sum += r.speed(t) * 1e-4;
  near(sum, r.distance(r.end), .05);
  near(r.distance(r.end), 205 * (.7 + .2));
  near(r.speed(r.end), 0);
});

test("the obstacle covers the distance of the road and ends in its own place, at its own size", () => {
  const { drive, run, seen } = byHand(), foot = [800, 490];
  drive.go(MODES.drive.speed, MODES.drive.time, 0, 0);
  run(2000);
  const from = seen.at(-1).at;
  drive.go(0, MODES.brake.time, .7, from);
  const gap = drive.gap, start = land(back, ...foot)[1] - gap;
  run(2000);
  for (const m of seen.filter((s) => s.at > from)) {
    const [x, y] = approach(matrix, back, foot, m.gap);
    near(land(back, foot[0] + x, foot[1] + y)[1] - start, m.at - from, 1e-4);
  }
  near(seen.at(-1).at - from, gap);
  approach(matrix, back, foot, seen.at(-1).gap).forEach((n, i) => near(n, [0, 0, 1][i]));
  assert.ok(approach(matrix, back, foot, gap)[2] < .95, "it starts smaller");
});

test("the last order wins in the middle of a ramp, without a jump", () => {
  const { drive, run, seen } = byHand();
  drive.go(MODES.drive.speed, MODES.drive.time, 0, 0);
  run(400);
  const { at, speed } = seen.at(-1);
  drive.go(0, MODES.settle.time, 0, at);
  run(100);
  drive.go(MODES.drive.speed, MODES.drive.time, 0, seen.at(-1).at);
  run(3000);
  assert.ok(speed > 0 && speed < MODES.drive.speed);
  assert.equal(drive.speed, MODES.drive.speed);
  seen.slice(1).forEach((m, i) => assert.ok(m.at >= seen[i].at && m.at - seen[i].at < MODES.drive.speed * .017));
  assert.equal(seen.filter((m) => m.done).length, 1);
});
