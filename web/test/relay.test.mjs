// relay.test.mjs: what may be sent to the public page, how its two routes answer, and how the page reads it. The table is a real
// SQLite in memory behind the two methods of D1 that the routes use, so that their SQL runs here too.
// Run: node --test web/test/*.test.mjs   Differs from test_relay.py, which does it with wrangler and the real sender.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { DatabaseSync } from "node:sqlite";
import { test } from "node:test";
import { onRequest as onSend } from "../functions/live/send.js";
import { onRequest as onState } from "../functions/live/state.js";
import { FORGET, MAX, OLD, readMessage, sameKey } from "../relay/rules.js";
import { createDesk, readDesk } from "../site/js/desk.js";
import { readState } from "../site/js/state.js";

const KEY = "k".repeat(40), step = { scene: "clear", decision: "AUTO", reason: "path clear", laser: 900, sound: null, confidence: 90, lost: [] };
const said = { session: 5, state: "live", source: "real", date: "2026-12-13", last: 2, step, events: [{ n: 1, source: "real", step }, { n: 2, source: "real", step: { ...step, press: "take" } }] };
const full = (more) => ({ live: true, said: { ...said, ...more } });

function table() {
  const db = new DatabaseSync(":memory:");
  db.exec(readFileSync(new URL("../relay/table.sql", import.meta.url), "utf8"));
  const prepare = (sql) => {
    let values = [];
    const s = { bind: (...v) => { values = v; return s; }, first: async () => db.prepare(sql).get(...values) ?? null, run: async () => ({ meta: { changes: db.prepare(sql).run(...values).changes } }) };
    return s;
  };
  return { prepare, db };
}
const env = () => ({ LIVE: table(), CHAKA_LIVE_KEY: KEY });
const send = async (env, what, { key = KEY, ...headers } = {}) => {
  const body = typeof what === "string" ? what : JSON.stringify(what);
  const request = new Request("https://x.example/live/send", { method: "POST", body, headers: { Authorization: `Bearer ${key}`, "Content-Length": String(body.length), ...headers } });
  return (await onSend({ request, env })).status;
};
const state = async (env, later = []) => (await onState({ request: new Request("https://x.example/live/state"), env, waitUntil: (p) => later.push(p) })).json();

test("only the known fields and values pass", () => {
  assert.deepEqual(readMessage(JSON.stringify(said)), said);
  assert.deepEqual(readMessage('{"session":5,"end":true}'), { session: 5, end: true });
  const takeover = { ...said, step: { ...step, decision: "TAKEOVER", reason: "sensors disagree", left: 7, raised: true, still: "sensors disagree" } };
  assert.ok(readMessage(JSON.stringify(takeover)), "the warning before DRIVER");
  const held = { ...said, step: { ...step, decision: "DRIVER", reason: "driver took over", blocked: true } };
  assert.deepEqual(readMessage(JSON.stringify(held)), held, "a person held by an obstacle: STOP on the page too");
  for (const more of [{ note: "x" }, { state: "ok" }, { source: "qnx" }, { date: "now" }, { date: "Simulated" }, { last: -1 }, { last: 1.5 }, { events: {} }, { session: undefined },
    ...[{ laser: "900" }, { laser: 1e9 }, { lost: ["home"] }, { lost: ["qnx", "qnx", "qnx", "qnx"] }, { reason: "constructor" }, { press: "go" }, { left: 1e3 }, { still: "x" }, { blocked: false }, { blocked: "yes" }, { path: "/dev" }, { scene: undefined }].map((s) => ({ step: { ...step, ...s } }))])
    assert.equal(readMessage(JSON.stringify({ ...said, ...more })), null, JSON.stringify(more));
  assert.equal(readMessage(JSON.stringify(said).replace("{", '{"__proto__":{"a":1},')), null);
});

test("every word that the guard can say is there, and no other", () => {
  const policy = readFileSync(new URL("../../qnx/takeover_guard/takeover_policy.c", import.meta.url), "utf8");
  for (const [, reason] of policy.matchAll(/return "([a-z ]+)"/g))
    if (!["unknown", "none"].includes(reason)) assert.ok(readMessage(JSON.stringify({ ...said, step: { ...step, reason } })), reason);
});

test("the key is compared whole", async () => {
  assert.equal(await sameKey(KEY, KEY), true);
  for (const other of ["", KEY.slice(1), `${KEY}k`, `j${KEY.slice(1)}`, `${KEY.slice(1)}j`]) assert.equal(await sameKey(other, KEY), false);
});

test("without its key or its table the receiver is closed, and the reader sees a car that is off", async () => {
  for (const missing of [{}, { CHAKA_LIVE_KEY: KEY }, { LIVE: table() }, { LIVE: table(), CHAKA_LIVE_KEY: "short" }]) {
    assert.equal(await send(missing, said, { key: missing.CHAKA_LIVE_KEY ?? "" }), 503);
    assert.deepEqual(await state(missing), { live: false });
  }
  const broken = { LIVE: { prepare() { throw new Error("the limit of the day"); } }, CHAKA_LIVE_KEY: KEY };
  const { error } = console;
  console.error = () => {};
  assert.deepEqual([await send(broken, said), await state(broken)], [503, { live: false }]);
  console.error = error;
});

test("a wrong key, something huge, something without a size and something unknown are refused, and nothing is kept", async () => {
  const e = env();
  assert.deepEqual([await send(e, said, { key: "x" }), await send(e, " ".repeat(MAX + 1)), await send(e, { ...said, more: 1 }), await send(e, said, { "Content-Length": "a lot" })], [401, 413, 400, 413]);
  assert.deepEqual(await state(e), { live: false });
});

test("one row, whoever sends; an old one is not live, and then it goes", async (t) => {
  const e = env(), rows = () => e.LIVE.db.prepare("SELECT count(*) AS n FROM now").get().n;
  t.mock.timers.enable({ apis: ["Date"], now: 1e12 });
  assert.equal(await send(e, said), 204);
  assert.equal(await send(e, said), 429);
  t.mock.timers.tick(1000);
  assert.deepEqual([await send(e, { ...said, last: 3 }), await send(e, { ...said, session: 6 }), rows()], [204, 409, 1]);
  assert.deepEqual(await Promise.all([state(e), state(e)]), [full({ last: 3 }), full({ last: 3 })], "two readers at once");
  t.mock.timers.tick(OLD + 1);
  assert.deepEqual([await state(e), rows()], [{ live: false }, 1]);
  t.mock.timers.tick(FORGET);
  const later = [];
  assert.deepEqual(await state(e, later), { live: false });
  await Promise.all(later);
  assert.equal(rows(), 0);
  assert.equal(await send(e, { ...said, session: 6 }), 204);
  assert.equal(await send(e, { session: 6, end: true }), 204);
  assert.equal(rows(), 0);
});

test("the page reads it with words for a visitor, and what is simulated says so everywhere", () => {
  const real = readDesk(full()), made = readDesk(full({ source: "made up", date: "Simulated", events: [{ n: 1, source: "made up", step }] })), typed = readDesk(full({ source: "typed" }));
  assert.deepEqual([real.label, real.source.kind, real.events.length], ["Live from the author's desk", "recorded", 2]);
  for (const a of [made, typed]) assert.deepEqual([/simulated/i.test(a.label), a.source.kind], [true, "simulated"]);
  assert.deepEqual([made.date, made.events[0].source.kind], ["Simulated", "simulated"]);
  for (const bad of [null, {}, { live: false }, { live: true }, { live: true, said: null }, full({ state: "fine" }), full({ source: "new" }), full({ events: [null] }), full({ step: null }), full({ session: "1" }), { said }])
    assert.equal(readDesk(bad), null, JSON.stringify(bad));
  for (const s of ["off", "no guard", "no bridge", "no wifi", "no can", "live"]) assert.doesNotMatch(readDesk(full({ state: s })).note, /start|check|this computer|undefined/, s);
});

test("the card opens the car only when QNX decides there, and a stop is never an old AUTO", async () => {
  let now = full();
  const desk = createDesk({ get: async () => now, visible: async () => {} });
  assert.equal((await desk.look()).step.decision, "AUTO");
  assert.deepEqual((await desk.ask("?after=1", 1)).events.map((e) => e.n), [2]);
  now = { live: false };
  await new Promise((r) => setTimeout(r, 450));
  await assert.rejects(desk.ask("?after=2", 1));
  await assert.rejects(desk.ask("?after=2", 1));
  for (const s of ["off", "no guard", "no bridge", "no wifi"]) { now = full({ state: s }); assert.equal(await desk.look(), null, s); }
  now = full({ state: "no can", step: { ...step, decision: "DRIVER", reason: "car silent", lost: ["can"] } });
  assert.equal(readState((await desk.look()).step).word, "DRIVER");
  const gone = createDesk({ get: async () => { throw new Error("no network"); } });
  assert.equal(await gone.look(), null);
});

test("nothing goes from the page to the car: no route, no field, no code for it", () => {
  const read = (path) => readFileSync(new URL(`../${path}`, import.meta.url), "utf8"), code = (path) => read(path).replace(/\/\/.*|\/\*[^]*?\*\//g, "");
  for (const path of ["site/js/desk.js", "site/js/connect.js", "site/js/viewer.js"]) assert.doesNotMatch(code(path), /method\s*:|body\s*:|sendBeacon|WebSocket|XMLHttp/, path);
  assert.doesNotMatch(code("functions/live/state.js"), /request\.(url|text|json|body|headers)/);
  assert.match(code("functions/live/send.js"), /new Response\(null,/);
  assert.equal(code("functions/live/send.js").match(/new Response\(/g).length, 1);
  assert.match(read("share.py"), /r\.read\(1024\)  # thrown away/);
});
