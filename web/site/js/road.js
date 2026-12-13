// road.js: the cardboard that runs backward under the car. A flat strip of marks lies on the cardboard in perspective and one
// animation moves it; the picture of the table never moves. Each change of speed is a short ramp with a known length, so an
// obstacle can come with the road and stop exactly in its place.
import { homography, land, quadTransform } from "./quad.js";

const SPEED = 205;  // pixels of the strip in a second: about one car in a second and a half
const LEAD = .7;    // seconds that the road still runs when an obstacle comes, before the brake
export const MODES = { drive: { speed: SPEED, time: .9 }, brake: { speed: 0, time: .38 }, settle: { speed: 0, time: 1.8 } };

// How the car leans, from the wheel in front: the nose goes down, comes back a little too far and rests.
const lean = (x, y, turn) => `translate(${x}px,${y}px) rotate(${turn}deg)`, REST = lean(0, 0, 0);
const NODS = {
  drive: [[REST, lean(-3, 1.9, -.45), lean(.6, -.4, .08), REST], 1000],
  brake: [[REST, lean(6, -3.7, 1.15), lean(-2, 1.2, -.4), lean(.8, -.5, .14), REST], 780],
  settle: [[REST, lean(1.2, -.7, .2), lean(-.4, .2, -.05), REST], 1100],
};
const SHAKE = [REST, lean(.1, -.7, .03), lean(0, .2, -.02), lean(-.2, -.5, .02), lean(.1, .1, -.03), REST];

/** From one speed to another: `hold` seconds as it was, then `time` seconds of change. Says the speed and the distance at any moment. */
export function ramp(from, to, time, hold = 0) {
  const part = (t) => Math.min(1, Math.max(0, (t - hold) / time));
  return {
    to, hold, end: hold + time,
    speed: (t) => { const u = part(t); return from + (to - from) * u * u * (3 - 2 * u); },
    distance: (t) => { const u = part(t); return from * t + (to - from) * (time * (u ** 3 - u ** 4 / 2) + Math.max(0, t - hold - time)); },
  };
}

/** Where something that stands on `foot` (picture) is when the road still has `gap` pixels to run: [move x, move y, scale]. */
export function approach(matrix, back, foot, gap) {
  const depth = ([x, y]) => matrix[6] * x + matrix[7] * y + matrix[8];
  const place = land(back, ...foot), before = [place[0], place[1] - gap], [x, y] = land(matrix, ...before);
  return [x - foot[0], y - foot[1], depth(place) / depth(before)];
}

/** The last call always wins, also in the middle of a ramp. `clock` gives the frames, so the tests can give their own. */
export function createDrive(onMove, clock = { next: (f) => requestAnimationFrame(f), stop: (id) => cancelAnimationFrame(id), now: () => performance.now() }) {
  let run = null, at = 0, time = 0, last = 0, id = 0, speed = 0;
  const step = (now) => {
    const before = time;
    time += Math.min(50, Math.max(0, now - last)) / 1000;
    last = now;
    const { end, hold, to } = run, done = time >= end, here = at + run.distance(Math.min(time, end));
    speed = done ? to : run.speed(time);
    const gap = at + run.distance(end) - here;
    if (done) { at = here; run = null; } else id = clock.next(step);
    onMove({ at: here, speed, gap, done, turning: before <= hold && time > hold });
  };
  return {
    get speed() { return speed; },
    get gap() { return run ? run.distance(run.end) - run.distance(time) : 0; },
    /** @param from where the road is now, in pixels */
    go(to, seconds, hold, from) {
      clock.stop(id);
      run = ramp(speed, to, seconds, hold);
      at = from; time = 0; last = clock.now();
      id = clock.next(step);
    },
    halt() { clock.stop(id); run = null; speed = 0; },
  };
}

/** For a browser without depth (a WebKit without graphics card forgets the perspective): the same strip, drawn in thin slices. */
function slices({ size: [w, h], fade: [from, to], length, tile }, matrix) {
  const canvas = document.createElement("canvas"), g = canvas.getContext("2d"), image = new Image(), by = 6;
  let at = 0;
  canvas.width = 1000; canvas.height = 563;
  Object.assign(canvas.style, { position: "absolute", left: "0", top: "0", width: "2000px", height: "1126px" });
  const draw = (now = at) => {
    at = now;
    g.resetTransform();
    g.clearRect(0, 0, canvas.width, canvas.height);
    for (let y = from + at % by; y < h && image.naturalWidth; y += by) {  // the slices run with the marks, so their edges do not show
      const [a, b, c] = [[0, y], [w, y], [0, y + by]].map((p) => land(matrix, ...p));
      g.setTransform((b[0] - a[0]) / w / 2, (b[1] - a[1]) / w / 2, (c[0] - a[0]) / by / 2, (c[1] - a[1]) / by / 2, a[0] / 2, a[1] / 2);
      g.globalAlpha = Math.min(1, (y - from) / (to - from));
      g.drawImage(image, 0, ((y - at) % length + length) % length, w, by + .4, 0, 0, w, by + .4);
    }
  };
  image.onload = () => draw();
  image.src = tile;
  return { canvas, draw };
}

/** `follow` hears where a point of the obstacle is, at every frame while it comes. */
export function createRoad({ road, riders, data, follow, still = false }) {
  const [w, h] = data.size, matrix = homography(w, h, data.quad), px = (n) => `${n}px`;
  const back = inverse(matrix), plane = document.createElement("div"), strip = document.createElement("div");
  Object.assign(road.style, { position: "absolute", inset: "0", overflow: "hidden", pointerEvents: "none",
    clipPath: `polygon(${data.outline.map(([x, y]) => `${x}px ${y}px`).join(",")})` });
  const far = `linear-gradient(transparent ${data.fade[0]}px,#000 ${data.fade[1]}px)`;
  Object.assign(plane.style, { position: "absolute", left: "0", top: "0", width: px(w), height: px(h), overflow: "hidden",
    transformOrigin: "0 0", transform: quadTransform(w, h, data.quad), webkitMaskImage: far, maskImage: far });
  Object.assign(strip.style, { position: "absolute", left: "0", top: px(-data.length), width: px(w), height: px(h + data.length),
    backgroundImage: `url("${data.tile}")`, backgroundSize: `${w}px ${data.length}px` });
  plane.append(strip);
  const drawn = matchMedia("(-webkit-transform-3d)").matches ? null : slices(data, matrix);
  if (drawn) plane.style.visibility = "hidden";
  road.replaceChildren(plane, ...(drawn ? [drawn.canvas] : []));
  for (const r of riders) r.style.transformOrigin = `${data.origin[0]}px ${data.origin[1]}px`;

  let mode = null, move = null, rest = 0, shakes = [], nods = [], guest = null, seen = true;
  const where = () => move.currentTime / 1000 * SPEED;
  const resume = (a) => { a.startTime = document.timeline.currentTime - a.currentTime / a.playbackRate; };  // at once: play() waits a frame
  const say = (moving) => {
    const before = road.dataset.motion;
    road.dataset.motion = moving ? "moving" : "still";
    if (drawn && moving && before !== "moving") redraw();
  };
  const redraw = () => { if (!move) return; drawn.draw(where()); if (road.dataset.motion === "moving") requestAnimationFrame(redraw); };

  const drive = createDrive(({ at, speed, gap, done, turning }) => {
    move.currentTime = at / SPEED * 1000;
    for (const s of shakes) s.playbackRate = .35 + .65 * speed / SPEED;
    if (turning) nod();
    if (guest) stand(gap);
    if (!done) return;
    if (speed) return watch();
    for (const s of shakes) s.cancel();
    shakes = [];
    say(false);
  });

  function nod() {
    nods = riders.map((r) => r.animate({ transform: NODS[mode][0], easing: "ease-in-out" }, { duration: NODS[mode][1], composite: "add" }));
  }
  function stand(gap) {
    const [x, y, size] = approach(matrix, back, guest.foot, gap), [fx, fy] = guest.foot;
    follow?.(([px, py]) => [fx + x + (px - fx) * size, fy + y + (py - fy) * size]);
    guest.element.style.transform = gap > .01 ? `translate(${x}px,${y}px) scale(${size})` : "";
  }
  function go(next, hold = 0) {
    const { speed, time } = MODES[mode = next];
    if (still || (!speed && !drive.speed)) return;
    const from = where();
    move.pause();
    move.currentTime = from / SPEED * 1000;
    if (!shakes.length) shakes = riders.map((r) => r.animate({ transform: SHAKE }, { duration: 520, iterations: Infinity }));
    say(true);
    drive.go(speed, time, hold, from);
  }
  // At a constant speed only the browser works; with the page or the picture out of sight, nobody does.
  function watch() {
    if (still || !move || MODES[mode]?.speed !== drive.speed || !drive.speed) return;
    for (const a of [move, ...shakes]) if (document.hidden || !seen) a.pause(); else if (a.playState !== "running") resume(a);
  }
  document.addEventListener("visibilitychange", watch);
  new IntersectionObserver(([e]) => { seen = e.isIntersecting; watch(); }).observe(road);

  function set(next) {
    if (next === mode || !MODES[next]) return;
    if (guest && next === "drive") leave(guest.element);
    if (guest && drive.gap) mode = next;  // the obstacle already says where the road stops
    else go(next);
  }
  function start() {
    move = strip.animate({ transform: ["translate3d(0,0,0)", `translate3d(0,${data.length}px,0)`] }, { duration: data.length / SPEED * 1000, iterations: Infinity });
    move.pause();
    move.currentTime = rest / SPEED * 1000;
  }
  function setStill(on) {
    if (on === still) return;
    still = on;
    const now = mode;
    if (on) {
      rest = where() % data.length;
      strip.style.transform = `translate3d(0,${rest}px,0)`;
      for (const a of [move, ...shakes, ...nods]) a?.cancel();
      drive.halt();
      if (guest) stand(0);
      shakes = []; nods = []; move = null;
    } else {
      start();
      mode = null;
      if (now) set(now);
    }
    if (on) say(false);
  }

  /** The obstacle comes with the road, which brakes: call it when the element gets visible. `foot`: the point where it stands. */
  function arrive(element, foot = [element.offsetLeft + element.offsetWidth * .4, element.offsetTop + element.offsetHeight * .55]) {
    guest = { element, foot };
    element.style.transformOrigin = `${foot[0] - element.offsetLeft}px ${foot[1] - element.offsetTop}px`;
    if (!still) element.animate({ opacity: [0, 1] }, 200);
    if (still || !drive.speed) { mode = "brake"; return; }
    go("brake", LEAD * drive.speed / SPEED);
    stand(drive.gap);
  }
  /** Someone takes it away. The promise ends when it is gone: the page hides it with the same call, without a transition. */
  function leave(element) {
    if (guest?.element === element) guest = null;
    const from = element.style.transform || "none";
    element.style.transform = "";
    if (still) return Promise.resolve();
    return element.animate({ opacity: [1, 0], transform: [from, `${from === "none" ? "" : from} translate(10px,-70px) scale(1.05)`], easing: "ease-in" }, 260).finished.catch(() => {});
  }

  say(false);
  if (!still) start();
  return { set, setStill, arrive, leave, get state() { return road.dataset.motion; } };
}

/** The way back: from the picture to the strip. */
export function inverse([a, b, c, d, e, f, g, h, i]) {
  const m = [e * i - f * h, c * h - b * i, b * f - c * e, f * g - d * i, a * i - c * g, c * d - a * f, d * h - e * g, b * g - a * h, a * e - b * d];
  return m.map((n) => n / m[8]);
}
