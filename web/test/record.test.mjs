// record.test.mjs: the rule that the record must keep, the words of each state, and no times in what gets published.
// Run: node --test web/test/record.test.mjs   Differs from check_page.py, which opens the page in a browser.
import assert from "node:assert/strict";
import { existsSync, readFileSync } from "node:fs";
import { test } from "node:test";
import { FAULT, NO_ANSWER, WARNING, allSteps, buttonAt, readState, recordLine } from "../site/js/state.js";

const read = (path) => readFileSync(new URL(`../site/${path}`, import.meta.url), "utf8");
const text = read("data/run.json"), run = JSON.parse(text), realText = read("data/real-run.json"), real = JSON.parse(realText);
const landing = read("index.html"), viewer = read("viewer.html");
const ok = { scene: "clear", decision: "AUTO", reason: "path clear", laser: 900, sound: 900, lost: [] };

test("every case starts driving and ends driving", () => {
  for (const c of [...run.cases, ...real.cases]) for (const s of [c.steps[0], c.steps.at(-1)]) assert.equal(readState(s).word, "AUTO", c.id);
});

test("after DRIVER, AUTO only comes back with a press; after STOP it needs none; after a fault, DRIVER first", () => {
  for (const c of [...run.cases, ...real.cases]) c.steps.slice(1).forEach((step, i) => {
    const before = readState(c.steps[i]), now = readState(step);
    if (now.word !== "AUTO") return;
    assert.equal(before.fault, false, `${c.id}: a press during a fault does not count`);
    if (before.word === "DRIVER") assert.equal(step.press, "give back", c.id);
    if (before.word === "STOP") assert.equal(step.press, undefined, c.id);
  });
});

test("without a fresh answer it says so, whatever the line says", () => {
  const said = (line) => [readState(line).word, readState(line).tone, readState(line).cause];
  assert.deepEqual(said({ ...ok, lost: ["wifi"] }), [NO_ANSWER.word, NO_ANSWER.tone, "No Wi-Fi"]);
  assert.deepEqual(said({ ...ok, lost: ["qnx"] }), [NO_ANSWER.word, NO_ANSWER.tone, "QNX lost"]);
  assert.deepEqual(said({ decision: null, lost: ["qnx"], gone: true }), [NO_ANSWER.word, NO_ANSWER.tone, "The page lost its source"], "nothing reaches the page: it does not know that QNX stopped");
  assert.equal(readState({ decision: null, lost: ["qnx"], gone: true, waiting: true }).cause, "Waiting for QNX", "and before the first answer it waits");
  assert.deepEqual(said({ ...ok, decision: "PROCEED" }), [NO_ANSWER.word, NO_ANSWER.tone, "The guard is not answering"]);
  assert.deepEqual(said({}), [NO_ANSWER.word, NO_ANSWER.tone, "The guard is not answering"]);
});

test("a guard that is gone is marked on the path as a lost link is", () => {
  const tags = (more) => readState({ ...ok, ...more }).tags;
  assert.deepEqual([tags({ decision: null }), tags({ decision: null, waiting: true }), tags({})], [{ qnx: "no answer" }, {}, {}]);
  assert.deepEqual([tags({ lost: ["wifi"] }), tags({ lost: ["qnx"] }), tags({ lost: ["can"] })], [{ bridge: "no Wi-Fi" }, { qnx: "lost" }, { can: "silent" }]);
});

test("before the first answer the person is at the wheel and nothing is a fault; an answer is never hidden by it", () => {
  for (const lost of [["wifi"], ["qnx"], []]) {
    const s = readState({ decision: null, lost, waiting: true });
    assert.deepEqual([s.word, s.tone, s.cause, s.fault, s.answered], ["DRIVER", "driver", "Waiting for QNX", false, false]);
  }
  assert.equal(readState({ ...ok, waiting: true }).word, "AUTO");
  assert.equal(readState({ ...ok, decision: null, waiting: false }).word, NO_ANSWER.word);
});

test("a fault that QNX answers says the word of a fault with its own cause, and a person who drives is not a fault", () => {
  const causes = ["car silent", "sensor missing", "sensors disagree", "pilot silent", "low confidence"].map((reason) => {
    const s = readState({ ...ok, decision: "DRIVER", reason });
    assert.deepEqual([s.word, s.tone, s.fault], [FAULT.word, FAULT.tone, true], reason);
    return s.cause;
  });
  const person = readState({ ...ok, decision: "DRIVER", reason: "driver took over" });
  assert.deepEqual([person.word, person.tone, person.fault], ["DRIVER", "driver", false]);
  assert.equal(new Set([...causes, person.cause]).size, 6, "the cause tells them apart");
  assert.match(recordLine({ ...ok, decision: "DRIVER", reason: "sensors disagree" }), /^QNX 8\.0 · DRIVER · sensors disagree · 900 mm \/ 900 mm$/);
  assert.equal(recordLine({ ...ok, lost: ["wifi"] }), "No answer from QNX · Wi-Fi lost", "QNX never says the word of no answer");
  assert.equal(recordLine({}), "No answer from QNX");
});

test("the landing repeats the words of a fault and of no answer, each with its colour", () => {
  const said = [...landing.matchAll(/([^>]*>\s*<b[^>]*) data-says="([\w-]+)"[^>]*>([^<]*)</g)];
  assert.deepEqual([...new Set(said.map((m) => m[2]))].sort(), ["fault", "no-answer"]);
  for (const [, tags, what, word] of said) {
    const want = { fault: FAULT, "no-answer": NO_ANSWER }[what];
    assert.deepEqual([word, tags.includes(`"${want.tone}"`)], [want.word, true]);
  }
});

test("the strip of the landing puts under DRIVER only what QNX answers with DRIVER", () => {
  const said = landing.match(/<p><b class="driver"[^>]*>DRIVER<\/b> ([^<]*)</)[1];
  assert.equal(said, "Sensor, bus, or pilot fails. Human takes back control.");
  assert.equal(readState({ ...ok, lost: ["qnx"] }).word, NO_ANSWER.word);
});

test("the colours are in one place", () => {
  const base = read("base.css"), root = base.match(/:root \{[^}]*\}/)[0];
  for (const css of [base.replace(root, ""), read("viewer.css"), read("game.css"), read("landing.css")])
    assert.doesNotMatch(css, /:[^;{}]*(#[0-9a-f]{3,8}\b|\b(rgba?|hsla?|white|black)\b)/i);
  for (const js of ["scene", "screen", "film", "player", "state", "data", "viewer", "panel", "landing"])
    assert.doesNotMatch(read(`js/${js}.js`), /["'`](#(?!000["'`])[0-9a-f]{3,8}\b|rgba?\(|hsla?\()/i, js);
  const night = root.match(/--night: (#\w+)/)[1];
  for (const page of [landing, viewer]) assert.ok(page.includes(`name="theme-color" content="${night}"`));
});

test("the picture has a place for everything that a line can name, and nothing stands in the way in AUTO", () => {
  const scene = JSON.parse(read("data/scene.json")), files = [scene.table, scene.poster, ...Object.values(scene.props).map((p) => p.src), ...read("js/film.js").match(/assets\/[\w-]+\.\w+/g)];
  for (const file of files) assert.ok(existsSync(new URL(`../site/${file}`, import.meta.url)), file);
  assert.equal(scene.screen.length, 4);
  for (const { scene: name, decision } of [...run.cases, ...real.cases].flatMap((c) => c.steps)) {
    assert.ok(name in scene.laser.to && name in scene.sound.to, name);
    if (decision === "AUTO") assert.equal(name in scene.props, false, "the car drives: it would go through it");
  }
});

test("a warning has its own word, its cause, its seconds and whether it insists; how it ended and what is still wrong come after it", () => {
  const warned = { ...ok, decision: "TAKEOVER", reason: "sensor missing", left: 6, raised: true, laser: null };
  const s = readState(warned);
  assert.deepEqual([s.word, s.tone, s.cause, s.left, s.raised, s.fault, s.drives], [WARNING.word, WARNING.tone, "A sensor is missing", 6, true, true, true]);
  assert.notEqual(WARNING.word, NO_ANSWER.word);
  assert.equal(recordLine(warned), "QNX 8.0 \u00b7 TAKEOVER \u00b7 sensor missing \u00b7 missing / 900 mm \u00b7 6 s left");
  const nobody = { ...ok, decision: "DRIVER", reason: "nobody took over", still: "sensor missing", laser: null }, n = readState(nobody);
  assert.deepEqual([n.word, n.cause, n.still, n.fault, n.left, n.drives], ["DRIVER", "Nobody took over", "A sensor is missing", true, null, false]);
  assert.equal(recordLine(nobody), "QNX 8.0 \u00b7 DRIVER \u00b7 nobody took over \u00b7 still sensor missing \u00b7 missing / 900 mm");
  assert.equal(readState({ ...ok, decision: "DRIVER", reason: "driver took over", still: "sensor missing" }).fault, true, "the button gives nothing back yet");
  const { left, raised } = readState({ ...ok, decision: "TAKEOVER", reason: "low confidence" });
  assert.deepEqual([left, raised], [null, false], "a server that says no seconds");
});

test("the car drives in AUTO, and with a person only when the line says that it moves; in everything else it stands still", () => {
  const person = { ...ok, decision: "DRIVER", reason: "driver took over" };
  for (const [line, want] of [[ok, true], [person, false], [{ ...person, moving: true }, true], [{ ...ok, lost: ["wifi"] }, false], [{ ...ok, decision: "STOP", moving: true }, false],
    [{ ...person, reason: "sensors disagree" }, false], [{ ...person, lost: ["qnx"] }, false], [{ decision: null, waiting: true }, false], [{}, false],
    // As manual_drive.h: by hand it moves with any fault and with no QNX at all, but never towards an obstacle. And in a warning the autopilot goes on.
    [{ ...person, reason: "sensors disagree", moving: true }, true], [{ ...person, moving: true, lost: ["qnx"] }, true], [{ ...person, moving: true, blocked: true }, false],
    [{ ...ok, decision: "TAKEOVER", reason: "sensor missing", left: 10 }, true], [{ ...ok, decision: "TAKEOVER", reason: "sensor missing", left: 10, lost: ["wifi"] }, false]])
    assert.equal(readState(line).drives, want, JSON.stringify(line));
  for (const { decision, ...line } of [...run.cases, ...real.cases].flatMap((c) => c.steps)) assert.equal(readState({ decision, ...line }).drives, decision === "AUTO" || decision === "TAKEOVER", line.what);
});

test("both pages open on the first frame of the film, and say that it is an illustration", () => {
  const { poster } = JSON.parse(read("data/scene.json"));
  for (const page of [landing, viewer]) {
    assert.ok(page.includes(`rel="preload" href="${poster}" as="image"`) && page.includes(`class="film"`) && page.includes(`<img src="${poster}"`));
    assert.doesNotMatch(page, /<video|hero-(loop|brake)/, "the film comes after the page");
    assert.match(page, /class="(tag|badge)">(<span class="illustration">)?Illustration/);
  }
  const hero = landing.slice(landing.indexOf('id="photo"'), landing.indexOf('class="strip"')), s = readState(ok);
  assert.ok(s.drives && hero.startsWith(`id="photo" data-tone="${s.tone}"`) && hero.includes(`id="word">${s.word}<`) && hero.includes(`id="cause">${s.cause}<`), "the card of the first screen says what its film does");
});

test("a missing reading is not a zero", () => {
  assert.equal(readState({ ...ok, laser: null }).laser, null);
  assert.equal(readState({ ...ok, laser: 0 }).laser, 0);
  assert.match(recordLine({ ...ok, laser: null }), /missing \/ 900 mm/);
});

test("the button is ready only where the record has a press", () => {
  const driver = { ...ok, decision: "DRIVER", reason: "driver took over" };
  assert.equal(buttonAt(driver, { ...ok, press: "give back" }).ready, true);
  assert.equal(buttonAt({ ...ok, decision: "DRIVER", reason: "sensors disagree" }, driver).label, "Give back control");
  assert.match(buttonAt({ ...ok, decision: "DRIVER", reason: "sensors disagree" }, driver).why, /fault is still there/);
  assert.equal(buttonAt(ok, driver).ready, false);
});

test("nothing published carries a time", () => {
  for (const s of [...run.cases, ...real.cases].flatMap((c) => c.steps))
    assert.deepEqual(Object.keys(s).filter((k) => !["what", "press", "scene", "decision", "reason", "laser", "sound", "confidence", "lost", "left", "raised", "still"].includes(k)), []);  // left is a number of the rule, not a measure
  const files = ["index.html", "viewer.html", "404.html", "js/state.js", "js/scene.js", "js/film.js", "js/viewer.js", "js/landing.js", "js/player.js", "js/panel.js", "data/hardware.json"];
  for (const page of [text, realText, ...files.map(read)]) assert.doesNotMatch(page, /\d\s*(ms|milliseconds?|seconds?|s)\b|\d\d:\d\d|latency/i);
});

test("the real run says what was real and what was typed, has its date once, and only words that the guard of QNX can say", () => {
  assert.deepEqual([real.source, real.date], [{ kind: "recorded", label: "Recorded on the real boards and QNX, events typed by hand" }, "2026-12-13"]);
  assert.ok(real.cases.some((c) => c.steps.some((s) => s.press)) && real.about.includes("the distances, the presses of the button and the faults were typed"));
  assert.match(viewer, /A recorded run\.<\/b> This is the last run of the car, not what it does now\./);  // and the label beside it, real.source, says what was typed
  assert.equal(realText.split(real.date).length, 2);
  assert.deepEqual([real.stop_mm, real.range_mm, real.cases.map((c) => c.id)], [run.stop_mm, run.range_mm, run.cases.map((c) => c.id).filter((id) => !["laser", "nobody"].includes(id))], "it was recorded before those two");
  const policy = readFileSync(new URL("../../qnx/takeover_guard/takeover_policy.c", import.meta.url), "utf8");
  for (const s of real.cases.flatMap((c) => c.steps)) {
    if (s.decision === null) { assert.equal(s.reason, null); continue; }
    assert.ok(policy.includes(`"${s.decision}"`) && policy.includes(`"${s.reason}"`), s.reason);
  }
});

test("a simulated run says so, and the viewer is right before the script runs", () => {
  assert.ok(["simulated", "recorded"].includes(run.source.kind));
  if (run.source.kind === "simulated") assert.match(run.source.label, /simulated/i);
  assert.equal(/simulated record/.test(landing), run.source.kind === "simulated");
  const s = readState(run.cases[0].steps[0]);
  for (const part of [run.source.label, run.cases[0].steps[0].what, `id="word">${s.word}<`, `id="cause">${s.cause}<`, `${s.laser} mm`])
    assert.ok(viewer.includes(part), part);
  assert.ok(landing.includes(JSON.parse(read("data/scene.json")).credit));
  assert.match(viewer, /class="badge"><span class="illustration">Illustration \u00b7 <\/span></, "the label stays on the picture, and Live, which has none, hides it");
});

test("the landing is right before the script runs, and says what the player shows", () => {
  const { video, states } = JSON.parse(read("data/hardware.json"));
  const event = ({ case: id, step }) => run.cases.find((c) => c.id === id).steps[step - 1];
  assert.deepEqual(Object.values(states).map((s) => readState(event(s)).tone), ["stop", FAULT.tone, NO_ANSWER.tone]);
  assert.ok(landing.includes(`<code id="said">${recordLine(event(states.driver))}<`));
  assert.match(landing, /id="tag">Simulated preview</, "until the film is there, whatever the label says");
  if (video) assert.ok(existsSync(new URL(`../site/${video}`, import.meta.url)), video);
});

test("the notes have their seven stops, and a line and the bar lead to them", () => {
  const notes = landing.match(/<dialog[^>]*id="honesty"[^]*<\/dialog>/)[0];
  assert.deepEqual([...notes.matchAll(/<h3>([^<]*)</g)].map((m) => m[1]), ["Car", "Laser", "Autopilot", "Boards", "QNX", "Answer", "Demo"]);
  assert.ok(notes.includes(JSON.parse(read("data/scene.json")).credit));
  assert.deepEqual([...landing.matchAll(/href="#honesty">([^<]*)/g)].map((m) => m[1].trim()), ["What is real", "Simulated autopilot \u00b7 Real QNX 8.0 VM \u00b7 Single-point laser"]);
  for (const page of [landing, viewer]) assert.doesNotMatch(page.replace("It is not a LiDAR and it makes no map.", ""), /lidar|self-driving|autonomous/i);
});

test("the steps count in a row over the whole file", () => {
  const all = allSteps(run);
  assert.equal(all.length, run.cases.reduce((n, c) => n + c.steps.length, 0));
  assert.deepEqual([all[3].c, all[3].s, all[3].step], [1, 0, run.cases[1].steps[0]]);
});
