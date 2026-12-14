// player.test.mjs: the order of the player of the landing, with the clock in hand.
// Run: node --test web/test/player.test.mjs   Differs from check_page.py, which presses its buttons in a browser.
import assert from "node:assert/strict";
import { test } from "node:test";
import { createPlayer, drawn } from "../site/js/player.js";

const states = ["stop", "driver", "unsure"].map((name) => ({ name, before: "clear", event: name }));

test("the scene goes through the three states, stays on the one picked, and stops when asked", ({ mock }) => {
  mock.timers.enable({ apis: ["setTimeout"] });
  const seen = [], player = createPlayer(drawn((step) => seen.push(step)), states, { playing: true, changed() {} });
  const wait = (times) => { seen.length = 0; for (let i = 0; i < times * 10; i++) mock.timers.tick(100); return seen.join(" "); };
  player.go();
  assert.equal(wait(20), "", "nothing runs out of sight");
  player.see(true);
  assert.equal(seen.join(" "), "clear");
  assert.equal(wait(22), "stop clear driver clear unsure clear stop");
  player.pick(1, true);
  assert.equal(wait(14), "driver clear driver clear");
  player.toggle();
  assert.equal(wait(20), "");
  player.pick(2, false);
  assert.equal(seen.join(" "), "unsure", "without motion a pick only shows what happens");
  assert.equal(wait(20), "");
});
