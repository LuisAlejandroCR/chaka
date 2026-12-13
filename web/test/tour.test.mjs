// tour.test.mjs: what the stops of "What is real" say, against the record of the real run, and the small sums of js/tour.js.
// How it moves in a browser is in check_tour.py.
import assert from "node:assert/strict";
import { readdirSync, readFileSync, statSync } from "node:fs";
import test from "node:test";
import { keyTo, runs } from "../site/js/tour.js";

const at = (path) => new URL(`../site/${path}`, import.meta.url);
const tour = readFileSync(at("index.html"), "utf8").match(/<div class="tour"[^]*?<\/dialog>/)[0];
const stops = tour.split('<section class="leg"').slice(1).map((html) => ({
  html, name: html.match(/<h3>(.*?)</)[1], tag: html.match(/data-tag="(\w+)"/)[1], said: html.match(/class="kind" data-tag="(\w+)"><span class="mark"><\/span>(\w+)</).slice(1),
}));

test("each stop has one tag, the same in its shape and in its word, and one short sentence", () => {
  assert.deepEqual(stops.map(({ name, tag }) => `${name}: ${tag}`),
    ["Car: Illustration", "Laser: Simulated", "Autopilot: Simulated", "Boards: Real", "QNX: Real", "Answer: Real", "Demo: Simulated"]);
  for (const { html, tag, said, name } of stops) {
    assert.deepEqual(said, [tag, tag], name);
    assert.ok(html.match(/class="says">([^<]*)</)[1].length <= 62, name);
    assert.equal(html.match(/class="rest">/g).length, 1, name);
  }
});

test("a drawing of the car or of its screen is never shown as real", () => {
  for (const { html, tag, name } of stops) if (/<img|id="esp32"/.test(html) && tag !== "Illustration") assert.match(html, /class="note" data-tag="Illustration">Illustration/, name);
});

test("the terminal shows lines of the recorded run, in their order", () => {
  const { cases } = JSON.parse(readFileSync(at("data/real-run.json"), "utf8"));
  const recorded = cases.flatMap((c) => c.steps).map((s) => `${s.decision} ${s.reason} ${s.laser} mm ${s.sound} mm`);
  const shown = tour.match(/<pre id="run">([^]*?)<\/pre>/)[1].replace(/<[^>]*>/g, "").split(/\r?\n/).slice(1).map((l) => l.trim().replace(/ +/g, " "));
  assert.equal(shown.length, 6);
  let from = 0;
  for (const line of shown) assert.ok(from = recorded.indexOf(line, from) + 1, line);
});

test("the old text is still there, and what was not tested says so", () => {
  for (const fact of ["simulated", "Nothing here drives by itself", "not for a real vehicle", "process on that QNX", "virtual machine on a laptop", "The boards in the car do not run QNX.",
    "QNX answers AUTO, STOP, TAKE OVER or DRIVER.", "UNSURE means that no answer came from QNX.", "It measures the distance to one point. It is not a LiDAR and it makes no map.", "The picture is an illustration.",
    "It is not a photo or a film of the real car.", "replays a simulated record, event by event", "It does not show how fast anything is, and its button sends nothing to a real car.",
    "wheels have not been tested yet", "distance sensors have not been tested yet", "What happened to the car was typed by hand, and every answer is from QNX."]) assert.ok(tour.includes(fact), fact);
  assert.doesNotMatch(tour, /certified|autonomous|self-driving/i);
});

test("the pictures weigh less than 200 KB and wait for the dialog", () => {
  assert.ok(readdirSync(at("assets/tour")).reduce((n, f) => n + statSync(at(`assets/tour/${f}`)).size, 0) < 200 * 1024);
  for (const [img] of tour.matchAll(/<img[^>]*>/g)) assert.match(img, /loading="lazy".*alt="/);
});

test("neighbours with the same tag share one word, and the keys stop at both ends", () => {
  assert.deepEqual(runs(["a", "b", "b", "a"]), [{ tag: "a", from: 0, span: 1 }, { tag: "b", from: 1, span: 2 }, { tag: "a", from: 3, span: 1 }]);
  assert.deepEqual([keyTo("ArrowLeft", 0, 7), keyTo("ArrowRight", 0, 7), keyTo("ArrowRight", 6, 7), keyTo("Home", 4, 7), keyTo("End", 4, 7), keyTo("a", 4, 7)], [0, 1, 6, 0, 6, null]);
});
