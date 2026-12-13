// quad.test.mjs: the four corners of the rectangle land on the four corners of the picture. Run: node --test web/test/*.test.mjs
import assert from "node:assert/strict";
import { test } from "node:test";
import { homography, land, quadTransform } from "../site/js/quad.js";

test("each corner of the rectangle lands on its corner of the picture", () => {
  const corners = [[359, 508], [470, 566], [380, 705], [268, 632]], m = homography(320, 240, corners);
  [[0, 0], [320, 0], [320, 240], [0, 240]].forEach(([x, y], i) =>
    land(m, x, y).forEach((v, k) => assert.ok(Math.abs(v - corners[i][k]) < 1e-6)));
  assert.match(quadTransform(320, 240, corners), /^matrix3d\((-?[\d.e-]+,){15}1\)$/);
});
