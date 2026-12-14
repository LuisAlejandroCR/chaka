// connect.test.mjs: what the public page takes for an answer of live_server.py, and the only addresses it may ask.
// Run: node --test web/test/*.test.mjs   Differs from test_live_server.py, which checks the server and its real answers.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { LOCAL, isLive } from "../site/js/connect.js";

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

test("no link of the card can end in an error, and one button is the way in", () => {
  const card = read("viewer.html").match(/<section class="connect"[^]*?<\/section>/)[0];
  assert.equal(/<a /.test(card), false);  // the server of this computer is not there for a visitor, and the project is not public yet
  assert.match(card, /^[^]*?<button[^>]*data-part="connect">Connect live</);
  assert.equal(card.indexOf("<button"), card.indexOf('<button type="button" class="pill full" data-part="connect"'));
  assert.match(card, /id="own" data-part="own" hidden>[^]*GitHub[^]*python web\/live_server\.py --qnx/);
  for (const page of ["index.html", "viewer.html"]) for (const [, to] of read(page).matchAll(/href="(\/viewer[^"]*)"/g)) assert.match(to, /^\/viewer\?mode=(demo|live(#run)?)$/);
  assert.deepEqual([...read("index.html").matchAll(/href="([^"]*)">See the real run</g)].map((m) => m[1]), ["/viewer?mode=live", "/viewer?mode=live"]);
});
