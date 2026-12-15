// screen.js: the small screen of the car on a canvas: the clips of the real device with the word, its cause and the links
// on top, as the board draws them. The words change at once; the picture follows at the next frame where it can leave
// without a jump, or goes through a short blackout. Without clips the words stay on black. scene.js says what to show.

/** The clip that stays on for each word, and the clips that join two words. Any other change is a blackout. */
// TAKE OVER is the road of AUTO in amber and with less light, under its seconds: the car goes on driving, as on the board.
export const LOOPS = { AUTO: "auto_loop", STOP: "stop_loop", DRIVER: "home_loop", UNSURE: "unsure_loop", "TAKE OVER": "auto_loop" };
export const BRIDGES = {
  AUTO: { STOP: "auto_to_stop", UNSURE: "to_unsure", DRIVER: "auto_to_driver" },
  STOP: { AUTO: "stop_to_auto", DRIVER: "stop_to_driver" },
  DRIVER: { AUTO: "home_to_auto" },
  "TAKE OVER": { DRIVER: "auto_to_driver", STOP: "auto_to_stop", UNSURE: "to_unsure" },
};
export const FADE = [0, 0, 0, 12, 38, 76, 128, 190];  // light of the blackout, read backwards
export const START = { clip: null, frame: 0, scene: null, dark: 1 };

const WORD = "700 30px Inter, sans-serif", CAUSE = "500 15px Inter, sans-serif", TAG = "700 10px Inter, sans-serif", SECONDS = "800 88px Inter, sans-serif";
const W = 320, H = 240, DIM = .3, AHEAD = 4, BEHIND = .45;  // the light of the road under the seconds

/** Reads a .clip file (its format is in web/make_clips.py). Throws when it is not whole. */
export function readPack(buffer) {
  const v = new DataView(buffer);
  if (v.byteLength < 8 || v.getUint32(0) !== 0x434c4950) throw new Error("not a clip");
  const count = v.getUint16(6, true);
  let end = 8 + 4 * count;
  if (!count || end > v.byteLength) throw new Error("clip without frames");
  const frames = Array.from({ length: count }, (_, i) => {
    const n = v.getUint32(8 + 4 * i, true), size = n & 0x7fffffff, at = end;
    end += size;
    return { at, size, exit: n >>> 31 === 1 };
  });
  if (end !== v.byteLength) throw new Error("clip cut short");
  return { buffer, fps: v.getUint8(4), frames };
}

/** The next picture. s: the clip and frame on screen, the scene where that clip ends, and the steps left of a blackout.
 *  word: the scene wanted now. packs: the clips that are here. Returns s itself when there is nothing to do but wait. */
export function step(s, word, packs) {
  const loop = LOOPS[word], play = (clip) => ({ clip, frame: 0, scene: word, dark: 0 });
  if (s.dark > 1) return { ...s, dark: s.dark - 1 };
  if (s.dark) return packs[loop] ? play(loop) : s;
  const { frames, fps } = packs[s.clip], last = frames.length - 1, looping = s.clip === LOOPS[s.scene];
  if (s.scene === word) {
    if (s.frame < last) return { ...s, frame: s.frame + 1 };
    return packs[loop] ? play(loop) : s;
  }
  if (looping && loop === s.clip) return { ...s, scene: word, frame: (s.frame + 1) % frames.length };  // the same road, in another light
  // It has to leave: at double pace up to a frame that looks like the first one of the next clip.
  const next = BRIDGES[s.scene]?.[word];
  const left = looping ? frames.findIndex((_, i) => frames[(s.frame + i) % frames.length].exit) : last - s.frame;
  if (!packs[next] || left < 0 || left > fps) return { ...s, dark: FADE.length };
  return left < 2 ? play(next) : { ...s, frame: (s.frame + 2) % frames.length };
}

/** Puts the screen on a canvas. 320 x 240 is the whole frame of the board; a narrower canvas keeps the proportions, cuts the
 *  sides of the picture and holds the links at its right edge. still: one fixed picture per word, nothing moves.
 *  sharp: the canvas has as many pixels as it takes on the screen, so the words stay crisp at any size. */
export function createScreen(canvas, { base = "assets/clips/", still = false, sharp = false } = {}) {
  if (!canvas.hasAttribute("width")) Object.assign(canvas, { width: W, height: H });
  const colour = (name) => getComputedStyle(document.documentElement).getPropertyValue(`--${name}`);  // they live in base.css
  const INK = colour("ink"), COLORS = Object.fromEntries(Object.keys(LOOPS).map((word) => [word, colour(word.toLowerCase().replace(" ", ""))]));
  const ctx = canvas.getContext("2d", { alpha: false }), packs = {}, asked = {}, images = new Map();
  let now = START, said = null, scene = "UNSURE", seen = true, resting = false, amber = false, request = 0, due = 0, beat = 0;

  // ---- files ----

  const load = (name) => asked[name] ??= fetch(`${base}${name}.clip`)
    .then((r) => { if (!r.ok) throw new Error(r.status); return r.arrayBuffer(); })
    .then((b) => { packs[name] = readPack(b); if (still) pose(); })
    .catch(() => { delete asked[name]; });  // the words are enough; the next change to this clip asks again

  async function loadRest() {
    if (still || resting) return;
    resting = true;
    const bridges = Object.values(BRIDGES).flatMap((b) => Object.values(b));
    for (const name of new Set([...Object.values(LOOPS), ...bridges])) {
      await new Promise((r) => (window.requestIdleCallback ?? setTimeout)(r));
      await load(name);
    }
  }

  // ---- pictures ----

  const key = (s) => `${s.clip} ${s.frame}`;

  function decode(s) {
    const { buffer, frames } = packs[s.clip], { at, size } = frames[s.frame], image = { done: false, bitmap: null };
    images.set(key(s), image);
    createImageBitmap(new Blob([new Uint8Array(buffer, at, size)], { type: "image/webp" })).then((bitmap) => {
      if (images.get(key(s)) !== image) return bitmap.close();
      image.bitmap = bitmap;
      if (!request) paint();
    }, () => {}).finally(() => { image.done = true; });
  }

  // Keeps the picture on screen and the next few; closes the others.
  function prepare() {
    const keep = new Set();
    for (let s = now, i = still ? AHEAD : 0; i <= AHEAD; ++i, s = step(s, scene, packs)) {
      if (!s.clip) continue;
      keep.add(key(s));
      if (!images.has(key(s))) decode(s);
    }
    for (const [k, image] of images) if (!keep.has(k)) image.bitmap?.close(), images.delete(k);
  }

  // ---- drawing ----

  function drawLinks(right) {
    const fps = packs[now.clip]?.fps ?? 24, blink = !still && beat % fps < fps / 2 ? 1 : DIM;
    const lit = !said.lost.includes("wifi") ? 4 : still ? 1 : 1 + Math.floor(beat * 3 / fps) % 4;
    ctx.save();
    ctx.translate(right - W, 0);
    ctx.fillStyle = ctx.strokeStyle = INK;
    ctx.textAlign = "center";
    ctx.font = TAG;
    for (const [link, x, w] of [["can", 214, 31], ["qnx", 277, 32]]) {
      const light = said.lost.includes(link) ? blink : 1;
      ctx.globalAlpha = light;
      ctx.fillText(link.toUpperCase(), x + w / 2, 19.6);
      ctx.globalAlpha = light * .66;
      ctx.beginPath();
      ctx.roundRect(x, 9, w, 14, 4);
      ctx.stroke();
    }
    ctx.lineWidth = 2;
    [0, 3.6, 7.2, 10.8].forEach((r, i) => {
      ctx.globalAlpha = i < lit ? 1 : DIM;
      ctx.beginPath();
      ctx.arc(261, 21.4, r || 1.7, r ? -2.3 : 0, r ? -.84 : 7);
      r ? ctx.stroke() : ctx.fill();
    });
    ctx.restore();
  }

  function paint() {
    const k = canvas.height / H, w = canvas.width / k, light = now.dark ? FADE[now.dark - 1] : 255, image = images.get(key(now));
    ctx.setTransform(k, 0, 0, k, 0, 0);
    ctx.fillStyle = "#000";
    ctx.fillRect(0, 0, w, H);
    const warns = said.word === "TAKE OVER";
    amber = warns || (amber && /^(auto_|to_unsure)/.test(now.clip));  // it never turns green again on its way out
    if (image?.bitmap && light) {
      ctx.globalAlpha = light / 255 * (warns ? BEHIND : 1);
      ctx.imageSmoothingQuality = "high";  // the clips are the 320 x 240 of the board: in big, smooth and not in blocks
      ctx.drawImage(image.bitmap, (w - W) * .4, 0, W, H);
      ctx.globalAlpha = 1;
      if (amber) {
        ctx.globalCompositeOperation = "color";
        ctx.fillStyle = COLORS["TAKE OVER"];
        ctx.fillRect(0, 0, w, H);
        ctx.globalCompositeOperation = "source-over";
      }
    }
    if (warns && said.left !== null) {
      ctx.fillStyle = INK;
      ctx.font = SECONDS;
      ctx.textAlign = "center";
      ctx.fillText(said.left, w / 2, 138);
      ctx.textAlign = "start";
    }
    ctx.fillStyle = COLORS[said.word] ?? INK;
    ctx.font = WORD;
    ctx.fillText(said.word, 14, 210, w - 24);
    ctx.fillStyle = INK;
    ctx.font = CAUSE;
    ctx.fillText(said.cause, 15, 229, w - 24);
    drawLinks(w);
    if (canvas.dataset.clip !== (now.clip ?? "")) canvas.dataset.clip = now.clip ?? "";
  }

  // ---- time ----

  function pose() {
    if (!said) return;
    now = packs[LOOPS[scene]] ? { clip: LOOPS[scene], frame: 0, scene, dark: 0 } : START;
    prepare();
    paint();
  }

  function tick(t) {
    request = requestAnimationFrame(tick);
    if (t < due) return;
    prepare();
    const next = step(now, scene, packs), period = 1000 / (packs[next.clip]?.fps ?? 24);
    if (next.clip && !images.get(key(next))?.done) return;  // the picture is not ready: the last one stays
    due = t - due > period ? t + period : due + period;
    ++beat;
    if (next === now && !said.lost.length) return;
    now = next;
    paint();
  }

  function wake() {
    const moves = said && !still && seen && !document.hidden;
    if (moves) request ||= requestAnimationFrame(tick);
    else cancelAnimationFrame(request), request = 0;
  }

  function show({ word, cause = "", lost = [], left = null }) {
    said = { word, cause, lost, left };
    scene = word in LOOPS ? word : "UNSURE";
    Object.assign(canvas.dataset, { word, cause, left: left ?? "" });
    request ? paint() : pose();  // out of sight it goes straight to the new picture: nobody comes back to the old one
    const bridge = !still && BRIDGES[now.scene]?.[scene];
    if (bridge) load(bridge);
    load(LOOPS[scene]).then(loadRest);
    wake();
  }

  function setStill(on) {
    still = on;
    if (!said) return;
    if (still) pose();
    else loadRest();
    wake();
  }

  new IntersectionObserver((entries) => { seen = entries.at(-1).isIntersecting; wake(); }).observe(canvas);
  if (sharp) new ResizeObserver(([e]) => {
    const width = Math.round(e.contentRect.width * devicePixelRatio), height = Math.round(e.contentRect.height * devicePixelRatio);
    if (width < 1 || height < 1 || (width === canvas.width && height === canvas.height)) return;
    Object.assign(canvas, { width, height });  // this clears it: paint again at once
    if (said) paint();
  }).observe(canvas);
  document.addEventListener("visibilitychange", wake);
  Promise.all([WORD, CAUSE].map((font) => document.fonts.load(font))).then(() => said && paint(), () => {});
  return { show, setStill };
}
