// record.test.mjs: the rule that the record must keep, the words of each state, and no times in what gets published.
// Run: node --test web/test/record.test.mjs   Differs from check_page.py, which opens the page in a browser.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { buttonAt, readState, recordLine } from "../site/js/state.js";

const read = (path) => readFileSync(new URL(`../site/${path}`, import.meta.url), "utf8");
const text = read("data/run.json"), run = JSON.parse(text), html = read("index.html");
const ok = { scene: "clear", decision: "AUTO", reason: "path clear", laser: 900, sound: 900, lost: [] };

test("every case starts driving and ends driving", () => {
  for (const c of run.cases) for (const s of [c.steps[0], c.steps.at(-1)]) assert.equal(readState(s).word, "AUTO", c.id);
});

test("after DRIVER, AUTO only comes back with a press; after STOP it needs none; after a fault, DRIVER first", () => {
  for (const c of run.cases) c.steps.slice(1).forEach((step, i) => {
    const before = readState(c.steps[i]), now = readState(step);
    if (now.word !== "AUTO") return;
    assert.notEqual(before.word, "UNKNOWN", `${c.id}: a press during a fault does not count`);
    if (before.word === "DRIVER") assert.equal(step.press, "give back", c.id);
    if (before.word === "STOP") assert.equal(step.press, undefined, c.id);
  });
});

test("without a fresh answer it says UNKNOWN, whatever the line says", () => {
  const said = (line) => [readState(line).word, readState(line).cause];
  assert.deepEqual(said({ ...ok, lost: ["wifi"] }), ["UNKNOWN", "No Wi-Fi"]);
  assert.deepEqual(said({ ...ok, lost: ["qnx"] }), ["UNKNOWN", "QNX lost"]);
  assert.deepEqual(said({ ...ok, decision: "PROCEED" }), ["UNKNOWN", "The guard is not answering"]);
  assert.deepEqual(said({}), ["UNKNOWN", "The guard is not answering"]);
});

test("every fault says UNKNOWN with its cause; DRIVER is only the driver", () => {
  for (const reason of ["car silent", "sensor missing", "sensors disagree", "pilot silent", "low confidence"]) {
    const s = readState({ ...ok, decision: "DRIVER", reason });
    assert.deepEqual([s.word, s.fault], ["UNKNOWN", true], reason);
    assert.notEqual(s.cause, "You are driving", reason);
  }
  assert.equal(readState({ ...ok, decision: "DRIVER", reason: "driver took over" }).word, "DRIVER");
  assert.match(recordLine({ ...ok, decision: "DRIVER", reason: "sensors disagree" }), /^decision: DRIVER /, "the record keeps the word of QNX");
});

test("a missing reading is not a zero", () => {
  assert.equal(readState({ ...ok, laser: null }).laser, null);
  assert.equal(readState({ ...ok, laser: 0 }).laser, 0);
  assert.match(recordLine({ ...ok, laser: null }), /laser missing/);
});

test("the button is ready only where the record has a press", () => {
  const driver = { ...ok, decision: "DRIVER", reason: "driver took over" };
  assert.equal(buttonAt(driver, { ...ok, press: "give back" }).ready, true);
  assert.equal(buttonAt({ ...ok, decision: "DRIVER", reason: "sensors disagree" }, driver).label, "Give back control");
  assert.match(buttonAt({ ...ok, decision: "DRIVER", reason: "sensors disagree" }, driver).why, /fault is still there/);
  assert.equal(buttonAt(ok, driver).ready, false);
});

test("nothing published carries a time", () => {
  for (const s of run.cases.flatMap((c) => c.steps))
    assert.deepEqual(Object.keys(s).filter((k) => !["what", "press", "scene", "decision", "reason", "laser", "sound", "lost"].includes(k)), []);
  for (const page of [text, html, read("js/state.js")]) assert.doesNotMatch(page, /\d\s*(ms|milliseconds?|seconds?|s)\b|\d\d:\d\d|latency/i);
});

test("a simulated run says so, and the page is right before the script runs", () => {
  assert.ok(["simulated", "recorded"].includes(run.source.kind));
  if (run.source.kind === "simulated") assert.match(run.source.label, /simulated/i);
  const s = readState(run.cases[0].steps[0]);
  for (const part of [run.source.label, run.cases[0].steps[0].what, `id="word">${s.word}<`, `id="cause">${s.cause}<`, `${s.laser} mm`])
    assert.ok(html.includes(part), part);
});
