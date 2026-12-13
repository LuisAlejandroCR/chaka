// data.test.mjs: the recording of the live view and its two files: the cases, the words, no invented presses, safe cells,
// and no times. Run: node --test web/test/data.test.mjs
// Differs from record.test.mjs, which checks the record of the demo, and from test_live_server.py, which checks the server.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { addEvents, fileName, isOther, newRecording, toCsv, toJson, toRun } from "../site/js/data.js";

const demo = JSON.parse(readFileSync(new URL("../site/data/run.json", import.meta.url), "utf8"));
const real = { kind: "recorded", label: "Recorded from QNX" }, typed = { kind: "simulated", label: "Real QNX, simulated distances" };

const auto = { scene: "clear", decision: "AUTO", reason: "path clear", laser: 900, sound: 910, confidence: 90, lost: [] };
const stop = { ...auto, scene: "block", decision: "STOP", reason: "obstacle ahead", laser: 200, sound: 210 };
const driver = { ...auto, decision: "DRIVER", reason: "driver took over" };
const glass = { ...auto, scene: "glass", decision: "DRIVER", reason: "sensors disagree", sound: 200 };
const noCan = { ...auto, decision: "DRIVER", reason: "car silent", laser: null, sound: null, confidence: null, lost: ["can"] };
const noWifi = { ...noCan, lost: ["wifi"] };
const off = { ...noCan, decision: null, reason: null, lost: ["qnx"] };
const noGuard = { ...off, lost: [] };
const press = (line, what) => ({ ...line, press: what });

const day = "2026-12-13";
const answer = (steps, first = 1, source = real, date = day) =>
  ({ date, last: first + steps.length - 1, events: steps.map((step, i) => ({ n: first + i, source, step })) });
const run = (...steps) => toRun(addEvents(newRecording(), answer(steps)));
const brief = (r) => r.cases.map((c) => [c.id, c.title, ...c.steps.map((s) => [s.decision, s.press].filter((x) => x !== undefined).join(" "))]);

test("a case goes from AUTO to AUTO, and the last AUTO opens the next one", () => {
  assert.deepEqual(brief(run(auto, stop, auto, glass, driver, press(driver, "give back"), auto, stop, auto)), [
    ["obstacle", "Obstacle", "AUTO", "STOP", "AUTO"],
    ["sensors", "Sensors disagree", "AUTO", "DRIVER", "DRIVER", "AUTO give back"],
    ["obstacle", "Obstacle 2", "AUTO", "STOP", "AUTO"],
  ]);
});

test("the sentences come from what QNX said and why", () => {
  const said = (...steps) => run(...steps).cases.map((c) => c.steps.map((s) => s.what));
  assert.deepEqual(said(auto, stop, auto), [["The way is clear, and the autopilot may drive.",
    "There is an obstacle ahead, and QNX stops the car.", "The way is clear again, and the autopilot may drive again."]]);
  assert.deepEqual(said(auto, glass, driver, press(driver, "give back"), auto)[0].slice(1), [
    "The two sensors do not agree, so one of them is wrong. QNX calls the driver.",
    "The fault is gone. QNX still waits for the driver.", "The driver pressed the button, and the autopilot may drive again."]);
  assert.equal(said(auto, glass, auto)[0][2], "The fault is gone, and the autopilot may drive again.");
  const silent = { ...driver, reason: "pilot silent" };  // the real QNX also says it for a moment when the car or the guard comes back
  assert.deepEqual([noCan, noWifi, noGuard].map((line) => said(auto, line, silent)[0][2]), Array(3).fill("QNX hears the car again, and its autopilot comes last."));
  assert.equal(said(auto, silent)[0][1], "The autopilot went silent, and QNX calls the driver.");
});

test("every way to fail has its icon and its title", () => {
  const ids = new Set(demo.cases.map((c) => c.id)), names = [];
  for (const line of [noCan, noWifi, off, noGuard, { ...noCan, lost: ["qnx"] }, glass, { ...glass, reason: "sensor missing", laser: null },
    { ...driver, reason: "pilot silent" }, { ...driver, reason: "low confidence" }]) {
    const [c] = run(auto, line, auto).cases;
    assert.ok(ids.has(c.id), c.id);
    names.push(c.title);
  }
  assert.deepEqual(names, ["Car silent", "Wi-Fi lost", "QNX lost", "Guard lost", "Bridge lost", "Sensors disagree", "Sensor missing",
    "Autopilot silent", "Autopilot not sure"]);
});

test("a recording that starts or ends in the middle stays so", () => {
  assert.deepEqual(brief(run(off, noGuard, driver, press(driver, "give back"), auto, noWifi)), [
    ["qnx", "At the start", "", "DRIVER", "AUTO give back"], ["wifi", "Wi-Fi lost", "AUTO", "DRIVER"]]);
  assert.deepEqual(brief(run(auto)), [["obstacle", "Path clear", "AUTO"]]);
  assert.deepEqual(run().cases, []);
});

test("a press goes to the line that it led to, and one that changes nothing is kept", () => {
  assert.deepEqual(brief(run(auto, press(auto, "take"), driver, press(driver, "give back"), stop, auto)),
    [["button", "Driver steps in", "AUTO", "DRIVER take", "STOP give back", "AUTO"]]);
  const r = run(auto, glass, press(glass, "give back"), driver, press(driver, "give back"), auto);
  assert.deepEqual(brief(r), [["sensors", "Sensors disagree", "AUTO", "DRIVER", "DRIVER give back", "DRIVER", "AUTO give back"]]);
  assert.equal(r.cases[0].steps[2].what, "The driver pressed the button, and QNX still says the same.");
  assert.deepEqual(brief(run(auto, press(auto, "take"), press(auto, "give back"))),
    [["button", "Driver steps in", "AUTO", "AUTO take", "AUTO give back"]], "quicker than the questions to QNX");
});

test("a car that asks for the driver by itself, because it lost QNX, is not a press", () => {
  assert.match(run(auto, press(auto, "take"), driver).cases[0].steps[1].what, /pressed the button, or it stopped hearing QNX/);
  for (const lines of [[auto, press(auto, "take"), noGuard, driver], [auto, noWifi, press(noWifi, "take"), driver], [auto, press(auto, "take")]])
    assert.ok(run(...lines).cases.flatMap((c) => c.steps).every((s) => !s.press));
});

test("the silence before and after a lost Wi-Fi is the same event", () => {
  assert.deepEqual(brief(run(auto, noCan, noWifi, noCan, { ...driver, reason: "car silent" }, driver)), [["wifi", "Wi-Fi lost", "AUTO", "DRIVER", "DRIVER"]]);
});

test("one simulated line makes the whole file simulated, and both files say so", () => {
  const mixed = toRun(addEvents(addEvents(newRecording(), answer([auto, stop])), answer([auto], 3, typed)));
  assert.deepEqual(mixed.source, typed);
  assert.equal(fileName(mixed, "csv"), "chaka-simulated.csv");
  assert.ok(toCsv(mixed).trim().split("\r\n").slice(1).every((row) => /,"Real QNX, simulated distances",(2026-12-13)?$/.test(row)));
  assert.equal(JSON.parse(toJson(mixed)).source.kind, "simulated");
  assert.equal(fileName(run(auto), "json"), "chaka-recorded.json");
});

test("a recording starts empty or with the present answer, and takes each event once", () => {
  const now = newRecording({ source: real, step: auto, last: 7, events: [] });
  assert.deepEqual([now.last, now.lines.length], [7, 1]);
  assert.equal(newRecording({ source: null, step: auto, last: 7, events: [] }).lines.length, 0, "nobody knows yet if it is real");
  const more = addEvents(now, answer([stop, auto], 8));
  assert.deepEqual([more.last, more.lines.length, more.dropped], [9, 3, false]);
  assert.deepEqual(addEvents(more, { last: 9, events: [] }).lines, more.lines);
});

test("a server that started again loses no line, although its count is the same", () => {
  const from = (server, steps) => ({ ...answer(steps), server });
  const before = addEvents(newRecording(), from(1, [auto, stop])), again = from(2, [glass, driver]);
  assert.deepEqual([isOther(newRecording(), again), isOther(before, from(1, [auto])), isOther(before, again)], [false, false, true]);
  const after = addEvents(before, again);  // what the page gets when it asks for everything
  assert.deepEqual(after.lines.map((l) => l.reason), ["path clear", "obstacle ahead", "sensors disagree", "driver took over"]);
  assert.deepEqual([after.server, after.last, after.dropped, isOther(after, again)], [2, 2, false, false]);
  assert.equal(addEvents(before, { ...from(2, [glass]), last: 9, events: [{ n: 9, source: real, step: glass }] }).dropped, true, "this one did drop some");
});

test("the memory has a limit, and the file says that lines are missing", () => {
  let long = newRecording();
  for (let i = 0; i < 1500; i += 2) long = addEvents(long, answer([auto, stop], i + 1));
  assert.equal(long.lines.length, 1000);
  assert.match(toRun(long).about, /oldest lines are missing/);
  assert.equal(addEvents(newRecording(), answer([auto], 5)).dropped, true, "the server had dropped some before");
  assert.doesNotMatch(run(auto).about, /missing/);
});

test("the demo downloads with the same functions, and its warnings have columns of their own", () => {
  assert.deepEqual(JSON.parse(toJson(demo)), demo);
  const rows = toCsv(demo).split("\r\n");
  assert.equal(rows[0], "case,step,decision,reason,laser_mm,ultrasonic_mm,pilot_confidence,lost,button,source,date,seconds_left,raised,still_wrong,wheels");
  assert.match(rows[1], /,Simulated replay,Simulated,,,,$/);
  assert.equal(rows.length, 2 + demo.cases.flatMap((c) => c.steps).length);
  assert.equal(rows[2], "Obstacle,2,STOP,obstacle ahead,200,210,,,,Simulated replay,,,,,");
  assert.ok(rows.includes("Wi-Fi lost,2,,,,,,wifi,,Simulated replay,,,,,"));
  assert.ok(rows.includes("Nobody answers,3,TAKEOVER,pilot silent,900,900,,,,Simulated replay,,6,yes,,"));
  assert.ok(rows.includes("Nobody answers,4,DRIVER,nobody took over,900,900,,,,Simulated replay,,,,pilot silent,"));
  assert.ok(toCsv(run(auto, stop, auto)).startsWith("case,step,decision,reason,laser_mm,ultrasonic_mm,pilot_confidence,lost,button,source,date\r\n"), "the others keep their columns");
});

test("a warning, how it ended and what is still wrong are lines of the record, and the one that insists is another", () => {
  const warned = { ...auto, decision: "TAKEOVER", reason: "sensor missing", left: 10, laser: null }, louder = { ...warned, left: 6, raised: true };
  const nobody = { ...warned, left: undefined, decision: "DRIVER", reason: "nobody took over", still: "sensor missing" };
  const lost = run(auto, warned, { ...warned, left: 8 }, louder, nobody, { ...auto, decision: "DRIVER", reason: "nobody took over" }, press(driver, "give back"), auto);
  assert.deepEqual(brief(lost), [["sensors", "Sensor missing", "AUTO", "TAKEOVER", "TAKEOVER", "DRIVER", "DRIVER", "AUTO give back"]]);
  const [, first, second, ended, waits] = lost.cases[0].steps;
  assert.deepEqual([first.left, first.raised, second.left, second.raised, ended.left, ended.still, waits.still], [10, undefined, 6, true, undefined, "sensor missing", undefined]);
  assert.match(first.what, /A sensor gives no reading\. The car goes on, and QNX asks the driver/);
  assert.match(ended.what, /Nobody took over/);
  const taken = run(auto, press(warned, "take"), { ...driver, still: "sensor missing", laser: null }, driver, press(driver, "give back"), auto);
  assert.equal(taken.cases[0].steps.find((s) => s.press === "take").reason, "driver took over");
});

test("cells are quoted, empty when missing, and never a formula", () => {
  const step = { ...auto, laser: 0, sound: null, confidence: undefined, reason: 'a "b", c', press: "=1+1" };
  const csv = (s, title = "x") => toCsv({ source: real, date: day, cases: [{ id: "can", title, steps: [s] }] }).split("\r\n").slice(1).join("\r\n");
  assert.equal(csv(step), 'x,1,AUTO,"a ""b"", c",0,,,,\'=1+1,Recorded from QNX,2026-12-13\r\n');
  for (const bad of ["=1", "+1", "-1", "@a", "\ta"]) assert.ok(csv(auto, bad).startsWith(`'${bad}`), bad);
  assert.ok(csv(auto, "\r=1").startsWith("\"'\r=1\""));
  assert.match(csv({ ...auto, laser: "=1+1" }), /^x,1,AUTO,path clear,,910/);
});

test("the limits are those of the demo and of the guard", () => {
  const r = run(auto), header = readFileSync(new URL("../../qnx/takeover_guard/takeover_limits.h", import.meta.url), "utf8");
  assert.deepEqual([r.stop_mm, r.range_mm], [demo.stop_mm, demo.range_mm]);
  assert.match(header, new RegExp(`TAKEOVER_STOP_MM ${r.stop_mm}u`));
  assert.match(header, new RegExp(`TAKEOVER_RANGE_MM ${r.range_mm}u`));
});

test("the record has one date, the one of its first answer, or says that it is simulated", () => {
  const later = addEvents(addEvents(newRecording(), answer([auto, stop])), answer([auto], 3, real, "2026-12-14"));
  assert.deepEqual([toRun(later).date, toRun(newRecording()).date], [day, "Simulated"]);
  assert.equal(toRun(newRecording({ source: real, step: auto, last: 7, date: day, events: [] })).date, day);
  for (const text of [toJson(toRun(later)), toCsv(toRun(later))]) assert.equal(text.split(day).length, 2, text);
  assert.equal(toJson(demo).split('"date": "Simulated"').length, 2);
});

test("nothing that gets downloaded carries a time", () => {
  const time = /\d\s*(ms|milliseconds?|seconds?|s|hz)\b|\d\d:\d\d|\d{4}-\d\d|\d{9}|latency|time":/i;
  const r = run(off, noGuard, noCan, driver, press(driver, "give back"), auto, stop, auto, press(auto, "take"), driver, glass, noWifi);
  for (const text of [toJson(r), toCsv(r), fileName(r, "json"), fileName(r, "csv")]) assert.doesNotMatch(text.replace(day, ""), time);
  assert.deepEqual(Object.keys(r), ["about", "source", "date", "stop_mm", "range_mm", "cases"]);
  for (const s of r.cases.flatMap((c) => c.steps))
    assert.deepEqual(Object.keys(s).filter((k) => k !== "press"), ["what", "scene", "decision", "reason", "laser", "sound", "confidence", "lost"]);
  assert.doesNotMatch(readFileSync(new URL("../site/js/data.js", import.meta.url), "utf8"), /\bDate\b|performance\./);
});
