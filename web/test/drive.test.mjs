// drive.test.mjs: the car of the Demo is the real rule: car.wasm comes from the sources of the guard and of the board as they are
// now, the story of data/run.json is what that rule answers, and nobody does in the Demo what the board refuses.
// Run: node --test web/test/*.test.mjs
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { BREAKS, createCar, pressOf } from "../site/js/car.js";
import { readState } from "../site/js/state.js";

const at = (path) => new URL(`../../${path}`, import.meta.url);
const wasm = readFileSync(at("web/site/assets/car.wasm")), built = JSON.parse(readFileSync(at("web/sim/built.json"), "utf8"));
const run = JSON.parse(readFileSync(at("web/site/data/run.json"), "utf8"));
const FREE = { throttle: 0, steering: 0, brake: false, touched: false, level: 1 };
const GAS = { ...FREE, throttle: 100, touched: true }, BRAKE = { ...FREE, brake: true, touched: true, foot: true }, WHEEL = { ...FREE, touched: true }, HOLD = { ...FREE, brake: true };

/** The car with somebody at the phone: 20 messages per second, as the page sends them. */
async function drive(breaks) {
  const car = await createCar(wasm, breaks);
  const go = (ms, hands = FREE) => { for (let t = 0; t < ms; t += 50) { car.hands(hands); car.run(50); } return car.view(); };
  const toD = () => { go(400, BRAKE); assert.ok(car.gear("D")); return go(1000); };
  // Given with HOLD, which the page lets go when the state is AUTO (remote.js).
  const give = () => { go(400, HOLD); car.button(); for (let i = 0; i < 40 && car.view().phone.state !== "AUTO"; ++i) go(50, HOLD); return go(1000); };
  return { car, go, toD, give, auto() { toD(); return give(); } };
}
const says = ({ qnx }) => [qnx.decision, qnx.reason];

test("car.wasm is made from the rules of QNX and of the board as they are now", () => {
  const mark = (bytes) => createHash("sha256").update(bytes).digest("hex");
  const text = (path) => readFileSync(at(path), "latin1").replaceAll("\r\n", "\n");
  assert.ok(["takeover_policy.c", "takeover_limits.h", "manual_drive.cpp", "motor_rule.cpp"].every((n) => Object.keys(built.sources).some((s) => s.endsWith(n))));
  for (const [path, was] of Object.entries(built.sources))
    assert.equal(mark(Buffer.from(text(path), "latin1")), was, `${path} changed: run python web/sim/build.py`);
  assert.equal(mark(wasm), built.wasm);
});

test("every line of the story is what the rule answers at that point", async () => {
  const of = { button: "", ...Object.fromEntries(Object.keys(BREAKS).map((id) => [id, id])) };
  for (const { id, steps } of run.cases) {
    const { car, go, give, auto } = await drive({ ...BREAKS, sensors: { ...BREAKS.sensors, sound: 200 } });  // as near as the story has it
    auto();
    for (const [i, s] of steps.entries()) {
      const wrong = s.scene !== "clear" || s.lost.length > 0 || s.laser === null || [s.still, s.reason].some((r) => r === "pilot silent");
      if (of[id] && car.isBroken(id) !== wrong) car.toggle(id);
      if (s.press || (id === "nobody" && s.reason === "driver took over")) car.view().phone.givesBack ? give() : car.button();
      go(s.raised ? 4000 : s.reason === "nobody took over" ? 7000 : 1000);
      const line = car.line(), want = { still: undefined, raised: s.decision === "TAKEOVER" ? false : undefined, ...s };
      for (const key of ["decision", "reason", "scene", "still", "raised", "laser", "sound"]) {
        if (id === "can" && s.lost.length && ["decision", "reason"].includes(key)) continue;  // the story tells what QNX says, the car does not hear it
        assert.equal(line[key], want[key], `${id}, step ${i + 1}: ${key}`);
      }
      assert.deepEqual(line.lost, s.lost);
      if (!readState(s).drives) go(1500);  // it slows down first
      assert.equal(readState(car.line()).drives, readState(s).drives, `${id}, step ${i + 1}: the wheels`);
    }
  }
});

test("thirty seconds: drive, give it to the autopilot, break a sensor, TAKE OVER, and a hand on the wheel", async () => {
  const { car, go, toD, give } = await drive();
  assert.deepEqual([...says(car.view()), car.view().phone.gear], ["DRIVER", "car silent", "P"]);
  toD();
  assert.ok(go(500, GAS).speed === 1 && readState(car.line()).drives);
  assert.equal(car.view().phone.givesBack, false, "not while it rolls");
  go(2500);
  assert.equal(car.view().speed, 0);
  assert.equal(car.view().phone.givesBack, true);
  car.button();
  assert.deepEqual([...says(go(3000)), car.view().speed], ["DRIVER", "driver took over", 0], "the brake first: standing still is not enough");
  assert.deepEqual([...says(give()), car.view().speed], ["AUTO", "path clear", 1]);
  car.toggle("laser");
  const warned = go(200);
  assert.deepEqual([...says(warned), warned.speed, warned.qnx.raised], ["TAKEOVER", "sensor missing", 1, false]);
  assert.ok(warned.phone.secondsLeft === 10 && warned.phone.state === "TAKEOVER");
  assert.equal(go(4000).qnx.raised, true);
  const taken = go(100, WHEEL);
  assert.deepEqual([...says(taken), taken.qnx.still], ["DRIVER", "driver took over", "sensor missing"]);
  assert.ok(taken.speed > .8 && go(700, WHEEL).speed < .7 && go(1000, WHEEL).speed === 0, "it slows down, and it does not stop dead");
  assert.ok(go(300, GAS).speed === 1, "and the person drives, with the laser still out");
});

test("the same and nobody touches anything: ten seconds on the move, a soft stop, and no way back while the fault is there", async () => {
  const { car, go, give, auto } = await drive();
  auto();
  car.toggle("laser");
  assert.ok(go(10000).speed === 1 && car.view().qnx.decision === "TAKEOVER");
  const ended = go(900);
  assert.deepEqual([...says(ended), ended.qnx.still, car.line().still], ["DRIVER", "nobody took over", "sensor missing", "sensor missing"]);
  assert.ok(ended.speed > 0 && ended.speed < 1 && go(1500).speed === 0);
  car.button();
  assert.equal(go(2000).qnx.decision, "DRIVER");
  car.toggle("laser");
  go(1000);
  assert.equal(give().qnx.decision, "AUTO");
});

test("from R the lever is seen in D first, a finger on the brake is waited for, and HOLD does not hide an obstacle", async () => {
  const { car, go, toD, give } = await drive();
  toD();
  go(400, BRAKE);
  assert.ok(car.gear("R"));
  go(400, HOLD);
  car.button();
  const shown = go(100, HOLD);
  assert.deepEqual([shown.phone.gear, shown.phone.giving, shown.qnx.decision], ["D", true, "DRIVER"]);
  assert.equal(go(100, WHEEL).phone.giving, false, "a hand keeps the car");
  assert.equal(go(3000, HOLD).qnx.decision, "DRIVER");
  go(400, BRAKE);
  car.button();
  assert.deepEqual([go(2000, BRAKE).phone.giving, car.view().qnx.decision], [true, "DRIVER"]);
  for (let i = 0; i < 40 && car.view().phone.state !== "AUTO"; ++i) go(50, HOLD);
  assert.equal(go(1000).speed, 1);
  go(1000, BRAKE);
  car.toggle("obstacle");
  const near = go(500, HOLD);
  assert.deepEqual([near.phone.near, near.phone.givesBack], [true, false]);
  car.button();
  car.toggle("obstacle");
  assert.deepEqual([go(3000, HOLD).qnx.decision, car.view().phone.near, car.view().phone.givesBack], ["DRIVER", false, true], "and it does not set off when the obstacle goes");
  assert.equal(give().qnx.decision, "AUTO");
});

test("a STOP on the way to AUTO does not end the brake: let go there, the car is taken back, as the board does", async () => {
  const { car, go } = await drive();
  go(400, BRAKE);
  assert.ok(car.gear("D"));
  go(1000);
  go(400, HOLD);
  car.button();  // in D, no hand, HOLD: it is given
  go(100, HOLD);
  car.toggle("obstacle");  // QNX says STOP before AUTO
  go(300, HOLD);
  go(300, FREE);  // and the brake is let go there
  car.toggle("obstacle");
  for (let t = 0; t < 4000 && car.view().qnx.decision !== "AUTO"; t += 50) go(50, FREE);
  assert.deepEqual([go(1000, FREE).speed, car.view().qnx.decision], [0, "DRIVER"], "it never sets off without the brake");
});

test("a press while the car is being given calls it off: the record says take, not give back", async () => {
  const { car, go, toD } = await drive();
  toD();
  go(400, BRAKE);
  assert.ok(car.gear("R"));
  const before = go(400, HOLD).phone;
  assert.equal(pressOf(before, car.line().decision), "give back");
  car.button();
  const during = go(100, HOLD).phone;
  assert.deepEqual([during.giving, during.givesBack, pressOf(during, car.line().decision)], [true, true, "take"]);
  car.button();
  assert.equal(go(100, HOLD).phone.giving, false);
});

test("the Demo refuses what the board refuses", async () => {
  const { car, go, toD, auto } = await drive();
  assert.equal(go(1000, GAS).speed, 0, "in P the throttle does nothing");
  assert.equal(car.gear("D"), false, "the lever wants the brake");
  toD();
  go(500, GAS);
  go(50, { ...GAS, brake: true });
  assert.deepEqual([car.view().speed, car.gear("R")], [0, false], "the brake stops it at once, and the lever waits until it stands still");
  go(500, BRAKE);
  assert.equal(car.gear("R"), true);
  assert.equal(go(500, GAS).speed, -1);
  go(2500);
  assert.equal((go(400, BRAKE), car.gear("D")), true);
  go(500, GAS);
  car.toggle("obstacle");
  const stopped = go(100, GAS);
  assert.deepEqual([stopped.speed, stopped.phone.state, readState(car.line()).word, go(500, GAS).speed], [0, "STOP", "STOP", 0], "towards an obstacle it stops dead");
  go(400, BRAKE);
  assert.ok(car.gear("R") && go(300, GAS).speed < 0, "and only reverse gets it out");
  car.toggle("obstacle");
  go(2500);
  auto();
  assert.equal(car.view().qnx.decision, "AUTO");
  car.run(400);  // the phone goes silent
  assert.equal(car.view().speed, 1, "the autopilot needs no phone");
  car.button();
  go(3000);
  go(500, GAS);
  car.run(400);
  assert.deepEqual([car.view().speed, car.view().phone.gear], [0, "P"], "a phone that goes silent stops it, in P");
});

test("with no link the car stops by itself, a person still drives it, and AUTO does not come back alone", async () => {
  for (const link of ["can", "wifi", "qnx"]) {
    const { car, go, auto } = await drive();
    auto();
    car.toggle(link);
    go(800);
    assert.deepEqual([readState(car.line()).word, car.line().lost], ["UNSURE", [link]]);
    assert.equal(go(2500).speed, 0, link);
    assert.equal(go(400, GAS).speed, 1, "by hand, with no QNX at all");
    go(2500);
    car.toggle(link);
    assert.equal(go(3000).qnx.decision, "DRIVER", link);
  }
});
