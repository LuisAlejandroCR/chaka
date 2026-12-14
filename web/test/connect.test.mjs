// connect.test.mjs: what the public page takes for an answer of live_server.py, and the only addresses it may ask.
// Run: node --test web/test/*.test.mjs   Differs from test_live_server.py, which checks the server and its real answers.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { AGAIN, GRACE, LOCAL, askLocal, TRIES, choose, createCard, isLive, onAir, permission, rows } from "../site/js/connect.js";

const read = (path) => readFileSync(new URL(`../site/${path}`, import.meta.url), "utf8");
const source = { kind: "simulated", label: "Simulated source" };
const step = { scene: "clear", decision: "AUTO", reason: "path clear", laser: 900, sound: null, confidence: 90, lost: [] };
const answer = { server: 1, state: "live", label: "Live from QNX", date: "Simulated", note: "Connected.", source, step, last: 1, events: [{ n: 1, source, step: { ...step, press: "take" } }] };

test("an answer of the server passes, also with nothing recorded, without a source and with the warning before DRIVER", () => {
  for (const more of [{}, { events: [] }, { source: null }, { state: "off", step: { ...step, decision: null, reason: null, laser: null } }, { step: { ...step, decision: "TAKEOVER", reason: "sensors disagree" } }])
    assert.equal(isLive({ ...answer, ...more }), true, JSON.stringify(more));
});

test("another program on that port does not", () => {
  for (const other of [null, undefined, "ok", 1, [], {}, { state: "live" }]) assert.equal(isLive(other), false, JSON.stringify(other));
  for (const more of [{ state: "fine" }, { server: undefined }, { label: 3 }, { note: "x".repeat(300) }, { last: "1" }, { events: {} }, { events: [{}] }, { events: [{ n: 1, source: null, step }] },
    { source: { kind: "real", label: "x" } }, { step: null }, { step: { ...step, scene: "moon" } }, { step: { ...step, decision: "PROCEED" } }, { step: { ...step, laser: "900" } }, { step: { ...step, laser: -1 } }, { step: { ...step, lost: "qnx" } }])
    assert.equal(isLive({ ...answer, ...more }), false, JSON.stringify(more));
});

test("the page may ask one address, the one that live_server.py opens, and the server answers one page", () => {
  const policy = read("_headers").match(/connect-src ([^;]*);/)[1], server = readFileSync(new URL("../live_server.py", import.meta.url), "utf8");
  assert.equal(policy, `'self' ${LOCAL.slice(0, -1)}`);
  assert.equal(new URL(LOCAL).port, server.match(/"--port", type=int, default=(\d+)/)[1]);
  assert.equal(server.match(/^PUBLIC = "([^"]*)"/m)[1], "https://chaka-bridge.pages.dev");
});

test("the only link of the card is the project, and one button is the way in", () => {
  const card = read("viewer.html").match(/<section class="connect"[^]*?<\/section>/)[0];
  // The server of this computer is not there for a visitor: no link to it. The project gives 404 to others until it is public.
  assert.deepEqual([...card.matchAll(/<a [^>]*href="([^"]*)"/g)].map((m) => m[1]), ["https://github.com/LuisAlejandroCR/chaka"]);
  assert.match(card, /<code>git clone https:\/\/github\.com\/LuisAlejandroCR\/chaka<\/code>/);
  assert.match(card, /data-part="recorded">Watch the last recorded run</);
  for (const row of ["page", "server", "qnx"]) assert.match(card, new RegExp(`data-part="rows" hidden>[^]*data-part="${row}"`));
  assert.match(card, /^[^]*?<button[^>]*data-part="connect">Connect live</);
  assert.equal(card.indexOf("<button"), card.indexOf('<button type="button" class="pill full" data-part="connect"'));
  assert.match(card, /id="own" data-part="own" hidden>[^]*GitHub[^]*python web\/live_server\.py --qnx/);
  for (const page of ["index.html", "viewer.html"]) for (const [, to] of read(page).matchAll(/href="(\/viewer[^"]*)"/g)) assert.match(to, /^\/viewer\?mode=(demo|live(#run)?)$/);
  assert.deepEqual([...read("index.html").matchAll(/href="([^"]*)">See the real run</g)].map((m) => m[1]), ["/viewer?mode=live", "/viewer?mode=live"]);
});

// ---- W2: Connect live says the truth ----

const off = { ...answer, state: "off", note: "QNX does not answer: start it on this computer." };
const desk = (state) => ({ reached: true, answer: state && { ...answer, state, note: `desk ${state}` } });

test("it opens the server of this computer first, then the car of the author, and nothing when neither has a car", () => {
  assert.equal(choose(answer, desk("live").answer), "own");
  assert.equal(choose({ ...answer, state: "no guard" }, null), "own");  // QNX is there: the box has something to say
  assert.equal(choose(off, desk("live").answer), "live");  // the server is there, its QNX is not
  assert.equal(choose(null, desk("no can").answer), "live");
  for (const [local, d] of [[null, null], [off, null], [null, desk("off").answer], [null, desk("no guard").answer], [off, desk("no wifi").answer]])
    assert.equal(choose(local, d), null, JSON.stringify([local?.state, d?.state]));
});

test("the three rows say what answers and what to start", () => {
  const all = rows({ local: "none", desk: desk(null), allowed: null });
  assert.deepEqual(all, { page: ["idle", "Online. The car of the author is off the air now"], server: ["bad", "Not running on this computer. Start the command below"],
    qnx: ["idle", "Nobody to ask: no server here, and nothing on the air"] });
  assert.deepEqual(rows({ local: "none", desk: { reached: false, answer: null }, allowed: "granted" }).page[0], "bad");
  assert.equal(rows({ local: "none", desk: desk(null), allowed: "granted" }).server[1], "Your browser let us in, but nothing answers here. Start the command below");
  assert.equal(rows({ local: "none", desk: desk(null), allowed: "denied" }).server[0], "bad");
  assert.deepEqual(rows({ local: "asking", desk: "asking", allowed: "prompt" }), { page: ["wait", "Looking for the car of the author"], server: ["wait", "Your browser asks first: choose Allow"], qnx: ["wait", "Asking"] });
  assert.deepEqual(rows({ local: off, desk: desk(null), allowed: "granted" }), { page: ["idle", "Online. The car of the author is off the air now"], server: ["ok", "Running"], qnx: ["bad", off.note] });
  assert.deepEqual(rows({ local: "none", desk: desk("live"), allowed: null }).qnx, ["ok", "desk live"]);
});

test("the permission of the browser, under any of its names, or null", async () => {
  assert.equal(await permission(async (name) => { if (name !== "local-network-access") throw new TypeError(name); return { state: "granted" }; }), "granted");
  assert.equal(await permission(async () => { throw new TypeError("unknown"); }), null);
});

/** Just enough of a page for the card: the parts by name, their text, and their clicks. */
function fakeCard() {
  const parts = {};
  const part = (name) => parts[name] ??= {
    hidden: ["rows", "own", "status"].includes(name), textContent: "", dataset: {}, attributes: {}, on: {},
    lastElementChild: { textContent: "" },
    setAttribute(k, v) { this.attributes[k] = v; }, getAttribute(k) { return this.attributes[k] ?? null; }, removeAttribute(k) { delete this.attributes[k]; },
    addEventListener(type, f) { this.on[type] = f; },
  };
  return { parts, root: { hidden: true, querySelector: (s) => part(s.match(/data-part="(\w+)"/)[1]) } };
}

test("with everything off it stays on the card, shows the rows, and never opens a car", async (t) => {
  t.mock.timers.enable({ apis: ["setTimeout"] });
  const { parts, root } = fakeCard(), opened = [];
  let asked = 0;
  createCard(root, {
    local: async () => { asked++; throw new TypeError("refused"); },
    desk: async () => ({ reached: true, answer: null }),
    allowed: async () => "granted",
    live: () => opened.push("live"), own: () => opened.push("own"), recorded: async () => opened.push("recorded"),
  });
  assert.equal(root.hidden, false);
  const done = parts.connect.on.click();
  for (let i = 0; i < TRIES; i++) {
    for (let j = 0; j < 20; j++) await Promise.resolve();
    t.mock.timers.tick(AGAIN);
  }
  await done;
  assert.deepEqual(opened, []);
  assert.equal(asked, TRIES);
  assert.equal(parts.rows.hidden, false);
  assert.deepEqual(["page", "server", "qnx"].map((n) => parts[n].dataset.tone), ["idle", "bad", "idle"]);
  assert.equal(parts.server.lastElementChild.textContent, "Your browser let us in, but nothing answers here. Start the command below");
  assert.equal(parts.own.hidden, false, "the command opens by itself when the server is missing");
  assert.equal(parts.connect.textContent, "Connect live");
  assert.match(parts.status.textContent, /stopped looking/);
  await parts.recorded.on.click();
  assert.deepEqual(opened, ["recorded"], "the recorded run only with its own button");
});

test("it opens the server of this computer when it answers, before the desk", async () => {
  const { parts, root } = fakeCard(), opened = [];
  createCard(root, {
    local: async () => answer, desk: async () => desk("live"), allowed: async () => null,
    live: (a) => opened.push(["live", a.note]), own: (a) => opened.push(["own", a.note]), recorded: async () => {},
  });
  await parts.connect.on.click();
  assert.deepEqual(opened, [["own", "Connected."]]);
});

const flush = async () => { for (let i = 0; i < 40; i++) await Promise.resolve(); };

test("a car on the air opens at once, while the browser still asks the person about this computer", async () => {
  for (const [first, which] of [["desk", "live"], ["local", "own"]]) {
    const { parts, root } = fakeCard(), opened = [], never = () => new Promise(() => {});
    createCard(root, {
      local: first === "local" ? async () => answer : never, desk: first === "desk" ? async () => desk("live") : never, allowed: async () => "prompt",
      live: (a) => opened.push(["live", a.note]), own: (a) => opened.push(["own", a.note]), recorded: async () => {},
    });
    parts.connect.on.click();
    await flush();
    assert.deepEqual(opened, [[which, which === "live" ? "desk live" : "Connected."]], `${first} first`);
    assert.equal(parts.connect.textContent, "Connect live");
  }
});

test("the recorded run stops the looking, and when it fails the card is at rest", async (t) => {
  t.mock.timers.enable({ apis: ["setTimeout"] });
  const { parts, root } = fakeCard(), opened = [];
  let asked = 0;
  createCard(root, {
    local: async () => { asked++; throw new TypeError("refused"); }, desk: async () => ({ reached: true, answer: null }), allowed: async () => "granted",
    live: () => opened.push("live"), own: () => opened.push("own"), recorded: async () => { throw new Error("no network"); },
  });
  parts.connect.on.click();
  await flush();
  assert.equal(parts.connect.textContent, "Look again now");
  await parts.recorded.on.click();
  t.mock.timers.tick(AGAIN * 2);
  await flush();
  assert.deepEqual([parts.connect.textContent, parts.connect.getAttribute("aria-busy"), asked], ["Connect live", null, 1]);
  assert.equal(parts.status.textContent, "No connection. Try again.");
  parts.connect.on.click();
  await flush();
  assert.equal(asked, 2, "and Connect live looks again");
});

test("a car that comes on the air while the browser still asks opens in a few seconds, and this computer is asked once", async (t) => {
  t.mock.timers.enable({ apis: ["setTimeout"] });
  const { parts, root } = fakeCard(), opened = [];
  let aired = false, asks = 0, desks = 0, ms = 0;
  createCard(root, {
    local: () => { asks++; return new Promise((_, no) => setTimeout(() => no(new Error("timeout")), 30000)); },  // the question stays open
    desk: async () => { desks++; return aired ? desk("live") : { reached: true, answer: null }; },
    allowed: async () => "prompt",
    live: () => opened.push(ms), own: () => opened.push("own"), recorded: async () => {},
  });
  parts.connect.on.click();
  await flush();
  for (; ms < 40000 && !opened.length; ms += 500) {
    if (ms === 1000) aired = true;  // the author starts the car 1 s after the click
    t.mock.timers.tick(500);
    await flush();
  }
  assert.equal(opened.length, 1);
  assert.ok(opened[0] <= 1000 + GRACE + AGAIN + 1000, `opened at ${opened[0]} ms`);
  assert.deepEqual([asks, desks >= 2], [1, true], "one question to this computer, and the desk asked again meanwhile");
});

test("once the car of the author is chosen, the question to this computer is called off", async () => {
  const { parts, root } = fakeCard(), signals = [];
  createCard(root, {
    local: (query, wait, stop) => { signals.push(stop); return new Promise(() => {}); },
    desk: async () => desk("live"), allowed: async () => "prompt",
    live: () => {}, own: () => {}, recorded: async () => {},
  });
  parts.connect.on.click();
  await flush();
  assert.deepEqual(signals.map((s) => s?.aborted), [true]);
});

test("the question to this computer stops when it is called off", async () => {
  const was = globalThis.fetch;
  let signal = null;
  globalThis.fetch = (url, options) => { signal = options.signal; return new Promise(() => {}); };
  try {
    const off = new AbortController();
    askLocal("", 30000, off.signal).catch(() => {});
    off.abort();
    assert.equal(signal.aborted, true);
  } finally {
    globalThis.fetch = was;
  }
});

test("the recorded run calls off the question to this computer", async () => {
  const { parts, root } = fakeCard(), signals = [];
  createCard(root, {
    local: (query, wait, stop) => { signals.push(stop); return new Promise(() => {}); },
    desk: async () => ({ reached: true, answer: null }), allowed: async () => "prompt",
    live: () => {}, own: () => {}, recorded: async () => {},
  });
  parts.connect.on.click();
  await flush();
  await parts.recorded.on.click();
  assert.deepEqual(signals.map((s) => s.aborted), [true]);
});

test("a question that was called off and answers late leaves the newer one alone", async (t) => {
  t.mock.timers.enable({ apis: ["setTimeout"] });
  const { parts, root } = fakeCard(), waiting = [];
  createCard(root, {
    local: () => new Promise((r) => waiting.push(r)), desk: async () => ({ reached: true, answer: null }), allowed: async () => "prompt",
    live: () => {}, own: () => {}, recorded: async () => {},
  });
  parts.connect.on.click();
  await flush();
  await parts.recorded.on.click();
  parts.connect.on.click();
  await flush();
  waiting[0]({ ...answer, state: "off" });  // the first one answers now, late
  await flush();
  t.mock.timers.tick(GRACE);  // the look ends
  await flush();
  t.mock.timers.tick(AGAIN);  // and the next one starts
  await flush();
  assert.equal(waiting.length, 2, "the next look waits on the same question");
});

test("this computer allowed after its look ended opens at once, without the pause between looks", async (t) => {
  t.mock.timers.enable({ apis: ["setTimeout"] });
  const { parts, root } = fakeCard(), opened = [], waiting = [];
  createCard(root, {
    local: () => waiting.length ? Promise.resolve(answer) : new Promise((r) => waiting.push(r)),
    desk: async () => ({ reached: true, answer: null }), allowed: async () => "prompt",
    live: () => opened.push("live"), own: () => opened.push("own"), recorded: async () => {},
  });
  parts.connect.on.click();
  await flush();
  t.mock.timers.tick(GRACE);  // the look ends without this computer
  await flush();
  waiting[0](answer);  // Allow, during the pause
  await flush();
  assert.deepEqual(opened, ["own"]);
});

test("a look that was left opens nothing, and does not hold the button", async () => {
  const { parts, root } = fakeCard(), opened = [], waiting = [];
  createCard(root, {
    local: () => new Promise((r) => waiting.push(r)), desk: async () => ({ reached: true, answer: null }), allowed: async () => "prompt",
    live: () => opened.push("live"), own: () => opened.push("own"), recorded: async () => { throw new Error("no network"); },
  });
  parts.connect.on.click();
  await flush();
  await parts.recorded.on.click();
  assert.equal(parts.connect.textContent, "Connect live");
  parts.connect.on.click();
  await flush();
  assert.equal(waiting.length, 2, "Connect live looks again at once");
  waiting[0](answer);
  await flush();
  assert.deepEqual([opened, parts.connect.textContent], [[], "Connecting"], "the look that was left opens nothing, and the new one goes on");
  waiting[1](answer);
  await flush();
  assert.deepEqual([opened, parts.connect.textContent], [["own"], "Connect live"]);
});

test("LIVE is said only of what the car measures while QNX decides, and a simulated source says so", () => {
  const real = { ...answer, source: { kind: "recorded", label: "Recorded from QNX" } };
  assert.equal(onAir(real), "live");
  assert.equal(onAir({ ...real, state: "no can" }), "live", "QNX decides, and says that the car is silent");
  for (const state of ["off", "no guard", "no bridge", "no wifi"]) assert.equal(onAir({ ...real, state }), "", state);
  assert.equal(onAir({ ...real, source: null }), "", "nobody knows yet where the distances come from");
  assert.equal(onAir(answer), "simulated");
  assert.equal(onAir({ ...answer, source: { kind: "simulated", label: "Real QNX, simulated distances" } }), "simulated");
  assert.equal(onAir({ ...answer, state: "off" }), "simulated");
  assert.equal(onAir(null), "");
});
