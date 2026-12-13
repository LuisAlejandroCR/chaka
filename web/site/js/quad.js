// quad.js: puts a flat rectangle on four corners of the picture, in perspective, as the text of a CSS matrix3d().
// The screen of the car and the road use it. Pure: no page. The corners go top left, top right, bottom right, bottom left.

/** @returns {number[]} the nine numbers of the homography (by rows) from a w x h rectangle to the four corners. */
export function homography(w, h, [[x0, y0], [x1, y1], [x2, y2], [x3, y3]]) {
  const sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3;
  const dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2, det = dx1 * dy2 - dx2 * dy1;
  const g = (sx * dy2 - dx2 * sy) / det, i = (dx1 * sy - sx * dy1) / det;
  return [(x1 - x0 + g * x1) / w, (x3 - x0 + i * x3) / h, x0, (y1 - y0 + g * y1) / w, (y3 - y0 + i * y3) / h, y0, g / w, i / h, 1];
}

/** Where a point of the rectangle lands in the picture. */
export function land([a, b, c, d, e, f, g, h, i], x, y) {
  const k = g * x + h * y + i;
  return [(a * x + b * y + c) / k, (d * x + e * y + f) / k];
}

/** The same, for element.style.transform, with transform-origin 0 0. */
export function quadTransform(w, h, corners) {
  const [a, b, c, d, e, f, g, i, j] = homography(w, h, corners);
  return `matrix3d(${[a, d, 0, g, b, e, 0, i, 0, 0, 1, 0, c, f, 0, j].map((n) => +n.toPrecision(9)).join(",")})`;
}
