// scene.js: draws the picture of the car: what stands on the table, the two beams, the line to the card, the mark of
// a lost Wi-Fi and the icon on the small screen. Where each thing goes is in data/scene.json. Both pages use it; what a state says is in state.js.
const SVG = "http://www.w3.org/2000/svg";

const ICONS = {
  auto: "M42 78 47 22M58 78 53 22M50 70v-9M50 52v-7M50 37v-5",
  stop: "M38 20h24l17 17v24L62 78H38L21 61V37zM37 49h26",
  unsure: "M24 50h20M56 50h20",
  driver: "M50 20a29 29 0 1 0 .01 0zM22 44c18-8 38-8 56 0M50 56v22M44 50a6 6 0 1 0 12 0 6 6 0 1 0-12 0",
};

const LOST = "M4.5 19.5L19.5 4.5M12 18.2h.01M8.8 15.2a4.6 4.6 0 0 1 6.4 0M5.6 12a9 9 0 0 1 12.8 0M2.8 8.8a13.2 13.2 0 0 1 18.4 0";

const put = (e, attributes) => {
  for (const [k, v] of Object.entries(attributes)) e.setAttribute(k, v);
  return e;
};
export const el = (name, attributes) => put(document.createElementNS(SVG, name), attributes);

let frames = 0;

/** Adds the props and the drawing to the frame of the table. @returns the function that shows a state in one of the scenes. */
export function buildScene(frame, scene) {
  const [w, h] = scene.size, table = frame.querySelector("img");
  if (!table.src.endsWith(scene.table)) table.src = scene.table;
  const props = Object.entries(scene.props).map(([name, { src, box: [x, y, pw, ph] }]) => {
    const img = Object.assign(new Image(), { src, alt: "", className: "prop" });
    img.dataset.prop = name;
    Object.assign(img.style, { left: `${x / w * 100}%`, top: `${y / h * 100}%`, width: `${pw / w * 100}%`, height: `${ph / h * 100}%` });
    return img;
  });
  const svg = el("svg", { viewBox: `0 0 ${w} ${h}` }), glow = `glow-${frames++}`;
  svg.innerHTML = `<defs>
    <filter id="${glow}" x="-20%" y="-20%" width="140%" height="140%" filterUnits="userSpaceOnUse"><feGaussianBlur stdDeviation="7"/></filter></defs>`;
  const sound = el("g", { class: "beam sound" }), laser = el("g", { class: "beam laser" }), leader = el("g", { class: "leader" });
  const cone = el("g", { class: "cone" });
  cone.append(el("path", {}), el("ellipse", {}));
  sound.append(cone, el("ellipse", { class: "rim" }));
  laser.append(el("line", { class: "halo", filter: `url(#${glow})` }), el("line", { class: "core" }));
  const [dx, dy] = scene.leader[0];
  leader.append(el("polyline", { points: scene.leader.join(" ") }), el("circle", { cx: dx, cy: dy, r: 8 }));
  const lost = el("path", { class: "lost off", d: LOST, transform: `translate(${scene.lost}) scale(4.5) translate(-12 -12)` });
  svg.append(sound, laser, leader, lost);
  if (scene.screen) {
    const [a, b, c] = scene.screen;
    const m = [(b[0] - a[0]) / 100, (b[1] - a[1]) / 100, (c[0] - a[0]) / 100, (c[1] - a[1]) / 100, a[0], a[1]];
    const g = el("g", { class: "screen", transform: `matrix(${m.join(" ")})` });
    g.append(el("rect", { width: 100, height: 100 }), ...Object.entries(ICONS).map(([tone, d]) => el("path", { d, "data-icon": tone })));
    svg.append(g);
  }
  frame.append(...props, svg);
  // The only place where a state reaches the picture: the road and the clips of the small screen are told here too.
  return (state, name) => {
    lost.classList.toggle("off", !state.lost.includes("wifi"));
    for (const p of props) p.classList.toggle("on", p.dataset.prop === name);
    drawBeam(laser, scene.laser, state.laser, name, scene.reach);
    drawBeam(sound, scene.sound, state.sound, name, scene.reach);
  };
}

// Each beam is as long as its reading, and where something stands it ends there. The oval is the echo: no bounce, no oval.
function drawBeam(g, { from: [fx, fy], to }, mm, name, reach) {
  const end = to[name];
  g.classList.toggle("off", mm === null);
  g.classList.toggle("echo", Boolean(end.echo) && mm !== null);
  if (mm === null) return;
  const k = Math.max(.12, Math.min(mm / end.mm, end.echo ? 1 : reach / end.mm));
  const dx = (end.at[0] - fx) * k, dy = (end.at[1] - fy) * k, x = fx + dx, y = fy + dy;
  for (const line of g.querySelectorAll("line")) put(line, { x1: fx, y1: fy, x2: x, y2: y });
  if (!end.r) return;
  const r = end.r * k, d = Math.hypot(dx, dy), ox = dy / d * r, oy = dx / d * r;
  put(g.querySelector("path"), { d: `M${fx} ${fy}L${x - ox} ${y + oy}L${x + ox} ${y - oy}Z` });
  for (const oval of g.querySelectorAll("ellipse")) put(oval, { cx: x, cy: y, rx: r * .55, ry: r, transform: `rotate(${Math.atan2(dy, dx) * 180 / Math.PI} ${x} ${y})` });
}
