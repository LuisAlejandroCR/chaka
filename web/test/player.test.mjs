// player.test.mjs: the order of the player of the landing, with the clock in hand and a made-up film.
// Run: node --test web/test/player.test.mjs   Differs from check_page.py, which presses its buttons in a browser.
import assert from "node:assert/strict";
import { test } from "node:test";
import { createPlayer, drawn, filmed } from "../site/js/player.js";

const states = ["stop", "driver", "unsure"].map((name, i) => ({ name, before: "clear", event: name, start: i * 4, end: i * 4 + 3 }));

test("the scene goes through the three states, stays on the one picked, and stops when asked", ({ mock }) => {
  mock.timers.enable({ apis: ["setTimeout"] });
  const seen = [], player = createPlayer(drawn((step) => seen.push(step)), states, { playing: true, changed() {} });
  const wait = (times) => { seen.length = 0; for (let i = 0; i < times * 10; i++) mock.timers.tick(100); return seen.join(" "); };
  player.go();
  assert.equal(wait(20), "", "nothing runs out of sight");
  player.see(true);
  assert.equal(seen.join(" "), "clear");
  assert.equal(wait(18), "stop clear driver clear unsure clear stop");
  player.pick(1, true);
  assert.equal(wait(12), "driver clear driver clear");
  player.toggle();
  assert.equal(wait(20), "");
  player.pick(2, false);
  assert.equal(seen.join(" "), "unsure", "without motion a pick only shows what happens");
  assert.equal(wait(20), "");
});

test("the film repeats the stretch of the state, or goes on to the next", () => {
  const video = { currentTime: 0, paused: true, play() { this.paused = false; return Promise.resolve(); }, pause() { this.paused = true; } };
  const at = (time) => { video.currentTime = time; video.ontimeupdate(); return [video.currentTime, seen.at(-1)]; };
  const seen = [], player = createPlayer(filmed(video, (step) => seen.push(step)), states, { playing: true, changed() {} });
  player.see(true);
  assert.equal(video.paused, false);
  assert.deepEqual(at(2), [2, "stop"]);
  assert.deepEqual(at(3), [4, "driver"]);
  player.pick(2, true);
  assert.deepEqual([video.currentTime, seen.at(-1)], [8, "unsure"]);
  assert.deepEqual(at(11.1), [8, "unsure"]);
  assert.deepEqual(at(0), [8, "unsure"], "the film went round");
  video.currentTime = 9;
  player.toggle();
  assert.deepEqual([video.paused, video.ontimeupdate], [true, null]);
  player.toggle();
  assert.deepEqual([video.paused, video.currentTime], [false, 9], "it goes on where it was");
});
