// screen.test.mjs: the car screen without a browser: the clip files that ship, and which picture follows which.
// Run: node --test web/test/*.test.mjs
import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import { test } from "node:test";
import { BRIDGES, FADE, LOOPS, START, readPack, step } from "../site/js/screen.js";

const DIR = new URL("../site/assets/clips/", import.meta.url), BUDGET = 1.2 * 1024 * 1024;
const WORDS = Object.keys(LOOPS), NAMES = [...Object.values(LOOPS), ...Object.values(BRIDGES).flatMap((b) => Object.values(b))];
const bytes = (file) => { const b = readFileSync(new URL(file, DIR)); return b.buffer.slice(b.byteOffset, b.byteOffset + b.length); };
const packs = Object.fromEntries(NAMES.map((n) => [n, readPack(bytes(`${n}.clip`))]));
const only = (...names) => Object.fromEntries(names.map((n) => [n, packs[n]]));
const at = (word, frame = 0) => ({ clip: LOOPS[word], frame, scene: word, dark: 0 });

// Steps until the loop of the word is on; returns every state on the way.
function walk(s, word, have = packs) {
  const seen = [];
  while (!(s.clip === LOOPS[word] && s.scene === word && !s.dark)) {
    s = step(s, word, have);
    seen.push(s);
    assert.ok(seen.length < 200, `stuck on the way to ${word}`);
  }
  return seen;
}
const clips = (states) => [...new Set(states.map((s) => s.clip))];

test("every clip that ships is whole, WebP, and used; together they fit the budget", () => {
  assert.deepEqual(readdirSync(DIR).sort(), [...new Set(NAMES)].map((n) => `${n}.clip`).sort());
  let total = 0;
  for (const [name, { buffer, fps, frames }] of Object.entries(packs)) {
    total += buffer.byteLength;
    assert.equal(fps, 24, name);
    for (const { at: from, size } of frames) {
      const head = Buffer.from(buffer, from, 12);
      assert.equal(head.toString("latin1", 0, 4) + head.toString("latin1", 8, 12), "RIFFWEBP", name);
      assert.equal(head.readUInt32LE(4) + 8, size, name);
    }
  }
  assert.ok(total <= BUDGET, `${total} bytes`);
  for (const loop of Object.values(LOOPS)) assert.ok(packs[loop].frames[0].exit, `${loop} can be left at its first frame`);
});

test("a file that is not a whole clip is refused", () => {
  const good = bytes("auto_loop.clip");
  assert.throws(() => readPack(new TextEncoder().encode("<!doctype html><title>404</title>").buffer), /not a clip/);
  assert.throws(() => readPack(new ArrayBuffer(3)), /not a clip/);
  assert.throws(() => readPack(good.slice(0, 40)), /without frames/);
  assert.throws(() => readPack(good.slice(0, -1)), /cut short/);
});

test("two words with a clip between them use it; the others go through black", () => {
  for (const from of WORDS) for (const to of WORDS) {
    if (from === to) continue;
    const way = walk(at(from), to), bridge = BRIDGES[from]?.[to];
    if (LOOPS[from] === LOOPS[to]) { assert.ok(way.every((s) => s.clip === LOOPS[to] && !s.dark), "the same road goes on in another light"); continue; }
    assert.deepEqual(clips(way), bridge ? [bridge, LOOPS[to]] : [LOOPS[from], LOOPS[to]], `${from} > ${to}`);
    assert.equal(way.filter((s) => s.dark).length, bridge ? 0 : FADE.length, `${from} > ${to}`);
  }
});

test("a loop is left only where it looks like its first frame, and soon", () => {
  for (const from of WORDS) for (const to of Object.keys(BRIDGES[from] ?? {})) {
    const { frames, fps } = packs[LOOPS[from]];
    frames.forEach((_, i) => {
      const way = walk(at(from, i), to), wait = way.findIndex((s) => s.clip === BRIDGES[from][to]);
      const near = (way[wait - 1] ?? at(from, i)).frame;
      assert.ok(frames[near].exit || frames[(near + 1) % frames.length].exit, `${from} ${i} > ${to}`);
      assert.ok(wait <= fps / 2, `${from} ${i} > ${to} waits ${wait}`);
    });
  }
});

test("a change in the middle of another one starts soon and ends in the last word", () => {
  for (const from of WORDS) for (const mid of WORDS) for (const to of WORDS) {
    const way = from === mid ? [at(from)] : walk(at(from), mid);
    way.forEach((s, i) => {
      const rest = walk(s, to);
      const start = rest.findIndex((x) => x.dark || x.scene === to);
      assert.ok(start <= 12, `${from} > ${mid} at ${i} > ${to}: ${start}`);
    });
  }
});

test("missing clips never block: black instead of a bridge, and the words alone without a loop", () => {
  assert.deepEqual(clips(walk(at("AUTO"), "STOP", only("auto_loop", "stop_loop"))), ["auto_loop", "stop_loop"]);
  assert.equal(step(START, "AUTO", {}), START);
  let s = at("AUTO");
  for (let i = 0; i < 100; ++i) s = step(s, "STOP", only("auto_loop"));
  assert.equal(s.dark, 1);
  s = at("AUTO");
  for (let i = 0; i < 100; ++i) s = step(s, "STOP", only("auto_loop", "auto_to_stop"));
  assert.equal(s.clip, "auto_to_stop");
  assert.equal(walk(s, "AUTO").at(-1).clip, "auto_loop");
});
