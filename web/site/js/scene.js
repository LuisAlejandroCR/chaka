// scene.js: the picture of the car: what stands on the table, the two beams, the line to the card, the mark of a lost Wi-Fi, the
// small screen (screen.js) and, over the table while the car drives, its films (reel.js). Where each thing goes is in
// data/scene.json. Both pages use it; what a state says, and if the car drives in it, is in state.js.
import { createReel } from "./reel.js";
import { quadTransform } from "./quad.js";
import { createScreen } from "./screen.js";

const SVG = "http://www.w3.org/2000/svg";

const ICONS = {
  auto: "M42 78 47 22M58 78 53 22M50 70v-9M50 52v-7M50 37v-5",
  stop: "M38 20h24l17 17v24L62 78H38L21 61V37zM37 49h26",
  unsure: "M24 50h20M56 50h20",
  takeover: "M50 22a26 26 0 1 0 .01 0zM25 44c16-7 34-7 50 0M50 54v20M8 50V30M92 50V30M8 60v.1M92 60v.1",
  driver: "M50 20a29 29 0 1 0 .01 0zM22 44c18-8 38-8 56 0M50 56v22M44 50a6 6 0 1 0 12 0 6 6 0 1 0-12 0",
};

const LOST = "M4.5 19.5L19.5 4.5M12 18.2h.01M8.8 15.2a4.6 4.6 0 0 1 6.4 0M5.6 12a9 9 0 0 1 12.8 0M2.8 8.8a13.2 13.2 0 0 1 18.4 0";

const put = (e, attributes) => {
  for (const [k, v] of Object.entries(attributes)) e.setAttribute(k, v);
  return e;
};
export const el = (name, attributes) => put(document.createElementNS(SVG, name), attributes);

const calm = matchMedia("(prefers-reduced-motion: reduce)");
const deep = matchMedia("(-webkit-transform-3d)").matches;  // without perspective the screen shows an icon

const box = (className, ...inside) => {
  const e = Object.assign(document.createElement("div"), { className });
  e.append(...inside);
  return e;
};

/** The small screen on its four corners: what the board shows, with the same words, when its clips are here. */
function buildScreen(corners) {
  const canvas = Object.assign(document.createElement("canvas"), { className: "device", width: 220, height: 240 });
  canvas.style.transform = quadTransform(220, 240, corners);
  const { show, setStill } = createScreen(canvas, { still: calm.matches });
  calm.addEventListener("change", () => setStill(calm.matches));
  return { canvas, show };
}

/** And what is there until then: an icon on the still picture. The film has its own. */
function drawIcon({ size: [w, h], screen: [a, b, , d] }) {
  const svg = el("svg", { class: "screen", viewBox: `0 0 ${w} ${h}` });
  const g = el("g", { transform: `matrix(${[b[0] - a[0], b[1] - a[1], d[0] - a[0], d[1] - a[1]].map((n) => n / 100).join(" ")} ${a.join(" ")})` });
  g.append(el("rect", { width: 100, height: 100 }), ...Object.entries(ICONS).map(([tone, path]) => el("path", { d: path, "data-icon": tone })));
  svg.append(g);
  return svg;
}

// A fault that starts: the light of its state breathes twice around the car, and that is all.
const BREATH = [{ opacity: [0, .7, 0], easing: "ease-in-out" }, { duration: 1500, iterations: 2 }];
const faultOf = (state) => (state.fault ? `${state.word}: ${state.cause}` : "");

let frames = 0;

/** Adds to the frame what is missing: the table, the props, the drawing, and the film over them. From below: the picture of a car
 *  that stands still, the film that hides it whole while the car drives, and what both share: the line to the card, the mark of a
 *  lost Wi-Fi and the small screen. @returns show, for a state in one of the scenes, and the films. */
export function buildScene(frame, scene) {
  const [w, h] = scene.size, table = frame.querySelector(".table") ?? Object.assign(new Image(), { className: "table", alt: "" });
  const film = frame.querySelector(".film") ?? box("film");
  if (!table.src.endsWith(scene.table)) table.src = scene.table;
  if (!table.isConnected) frame.prepend(table);
  const props = Object.entries(scene.props).map(([name, { src, box: [x, y, pw, ph] }]) => {
    const img = Object.assign(new Image(), { src, alt: "", className: "prop" });
    img.dataset.prop = name;
    Object.assign(img.style, { left: `${x / w * 100}%`, top: `${y / h * 100}%`, width: `${pw / w * 100}%`, height: `${ph / h * 100}%` });
    return img;
  });
  const beams = el("svg", { viewBox: `0 0 ${w} ${h}` }), marks = el("svg", { viewBox: `0 0 ${w} ${h}` }), glow = `glow-${frames++}`;
  beams.innerHTML = `<defs>
    <filter id="${glow}" x="-20%" y="-20%" width="140%" height="140%" filterUnits="userSpaceOnUse"><feGaussianBlur stdDeviation="7"/></filter></defs>`;
  const sound = el("g", { class: "beam sound" }), laser = el("g", { class: "beam laser" }), leader = el("g", { class: "leader" });
  const cone = el("g", { class: "cone" });
  cone.append(el("path", {}), el("ellipse", {}));
  sound.append(cone, el("ellipse", { class: "rim" }));
  laser.append(el("line", { class: "halo", filter: `url(#${glow})` }), el("line", { class: "core" }));
  beams.append(sound, laser);
  const [dx, dy] = scene.leader[0];
  leader.append(el("polyline", { points: scene.leader.join(" ") }), el("circle", { cx: dx, cy: dy, r: 8 }));
  const lost = el("path", { class: "lost off", d: LOST, transform: `translate(${scene.lost}) scale(4.5) translate(-12 -12)` });
  marks.append(leader, lost);
  const screen = deep && scene.screen ? buildScreen(scene.screen) : null, pulse = box("pulse");
  frame.append(...props, beams, ...(scene.screen ? [drawIcon(scene)] : []), film, pulse, marks);
  if (screen) frame.append(box("world", screen.canvas));
  // .world is in pixels of the picture, as the corners of the screen are, and one scale puts it on the frame.
  new ResizeObserver(() => frame.style.setProperty("--fit", frame.clientWidth / w)).observe(frame);
  const reel = createReel(film, { poster: scene.poster, below: table.decode().catch(() => {}) });

  let state, breath;
  // The only place where a state reaches the picture, so the card, the small screen and the car always say the same.
  // pace: while somebody drives, how fast the wheels turn (reel.drive); in the replay the state is enough.
  const show = (now, name, pace) => {
    const changes = state && faultOf(now) !== faultOf(state);  // the page that opens on a fault stays calm
    state = now;
    if (changes) {
      breath?.cancel();
      if (state.fault && !calm.matches) breath = pulse.animate(...BREATH);
    }
    lost.classList.toggle("off", !state.lost.includes("wifi"));
    screen?.show(state);
    drawBeam(laser, scene.laser, state.laser, name, scene.reach);
    drawBeam(sound, scene.sound, state.sound, name, scene.reach);
    for (const p of props) p.classList.toggle("on", p.dataset.prop === name);
    if (pace === undefined ? state.drives : typeof pace === "number") reel.drive(state.tone, pace);
    else if (pace === "brake") reel.stop(true);
    else reel.stop(pace === undefined && state.tone !== "stop");  // an obstacle stops it dead
  };
  return { show, reel };
}

// Each beam is as long as its reading, and where something stands it ends there. The oval is the echo: no bounce, no oval.
function drawBeam(g, { from: [fx, fy], to }, mm, name, reach) {
  const end = to[name], [ex, ey] = end.at;
  g.classList.toggle("off", mm === null);
  g.classList.toggle("echo", Boolean(end.echo) && mm !== null);
  if (mm === null) return;
  const k = Math.max(.12, Math.min(mm / end.mm, end.echo ? 1 : reach / end.mm));
  const dx = (ex - fx) * k, dy = (ey - fy) * k, x = fx + dx, y = fy + dy;
  for (const line of g.querySelectorAll("line")) put(line, { x1: fx, y1: fy, x2: x, y2: y });
  if (!end.r) return;
  const r = end.r * k, d = Math.hypot(dx, dy), ox = dy / d * r, oy = dx / d * r;
  put(g.querySelector("path"), { d: `M${fx} ${fy}L${x - ox} ${y + oy}L${x + ox} ${y - oy}Z` });
  for (const oval of g.querySelectorAll("ellipse")) put(oval, { cx: x, cy: y, rx: r * .55, ry: r, transform: `rotate(${Math.atan2(dy, dx) * 180 / Math.PI} ${x} ${y})` });
}
