// reel.js: the films of the car in the viewer, over the still picture: green while the autopilot drives, amber while it asks for a
// person, blue while a person drives, and the blue one backwards for reverse. They are renders with one camera and the same 192
// frames, so a change of colour is a change of film at the same frame, and nobody sees a jump. The film goes as fast as the wheels.
// Each one comes when it is needed, in one format. A car that stands still for an obstacle or a fault is the picture below,
// which is where the two clips that brake end. With reduced motion, data saving or a missing file there are only still pictures.
// The four loops have a key frame each second (ffmpeg -g 24), so that a film is found at any frame at once; driver-back is driver-loop
// with ffmpeg -vf reverse.
// Differs from film.js, the single film of the landing, which also has what both share. Which state drives is in state.js.
import { calm, file, quiet, ready } from "./film.js";

const film = (name) => [[`assets/${name}.webm`, 'video/webm; codecs="vp9"'], [`assets/${name}.mp4`, 'video/mp4; codecs="avc1.640028"']];
const LOOPS = { auto: film("hero-loop"), takeover: film("take-over-loop"), driver: film("driver-loop"), back: film("driver-back") };
const BRAKES = { auto: film("hero-brake").slice(1), takeover: film("take-over-stop") };
const POSTERS = { takeover: "assets/take-over-loop-poster.webp", driver: "assets/driver-loop-poster.webp" };
const OF_TONE = { unsure: "takeover" };  // amber too
const FPS = 24, ROUND = 192 / FPS, REST = 18 / FPS;  // the two clips and the still picture end where the loops are at frame 18
const STOPPED = 1.5;   // seconds of both clips: from here the car stands still
const LEAD = .2, MOST = 1.5;  // seconds: what the next film gets to be ready before the one on screen reaches its frame
const SLOWEST = .1, FASTEST = 2;

/** Fills the box, which can carry the poster already. data-film says what it shows: drive, brake, or off, when the picture below
 *  shows; data-loop, which film it is. @param below a promise: the picture below is there, so the film can go. */
export function createReel(box, { poster, below = Promise.resolve() }) {
  const still = box.querySelector("img") ?? Object.assign(new Image(), { src: poster, alt: "" });
  if (!still.isConnected) box.append(still);
  POSTERS.auto = poster;
  const clips = {}, loops = {}, brakes = {};
  const clip = (className) => {
    const v = Object.assign(document.createElement("video"), { className, muted: true, playsInline: true, preload: "auto" });
    box.append(v);
    return v;
  };
  for (const key of Object.keys(LOOPS)) loops[key] = Object.assign(clip("loop"), { loop: true });
  for (const key of Object.keys(BRAKES)) brakes[key] = clip("brake");
  let mode = "drive", seen = false, begun = false;
  let wanted = "auto", on = "auto", speed = 1, braking = null, turns = 0, opening = false;
  box.dataset.film = mode;
  look("auto");

  function look(key) {
    on = key;
    box.dataset.loop = key;
    for (const [k, v] of Object.entries(loops)) v.classList.toggle("on", k === key);
  }
  const play = (video, go) => { if (!go) video.pause(); else if (video.paused && video.src) video.play().catch(() => {}); };
  const moves = () => seen && !document.hidden && !quiet();

  // Where a film is on the road, in seconds of the loops that go forward.
  const place = (key) => (key === "back" ? ROUND - 1 / FPS - loops.back.currentTime + ROUND : loops[key].currentTime) % ROUND;
  const timeAt = (key, at) => ((key === "back" ? ROUND - 1 / FPS - at + ROUND : at) % ROUND) + .004;  // inside the frame, not on its edge

  function run() {
    const go = moves();
    if (go && !begun) begin();
    for (const v of [...Object.values(loops), ...Object.values(brakes)]) v.hidden = quiet();
    const first = POSTERS[quiet() || !loops[on].src ? wanted : "auto"] ?? POSTERS.driver;
    if (!still.src.endsWith(first)) still.src = first;
    for (const [key, v] of Object.entries(loops)) {
      if (!v.src) continue;
      if (key === on) v.playbackRate = Math.min(FASTEST, Math.max(SLOWEST, speed));
      play(v, go && mode !== "off" && key === on && speed > 0 && !opening);  // below a clip that brakes it goes on until the car is still, so the change has no hole
    }
    for (const [key, v] of Object.entries(brakes)) if (v.src) play(v, go && mode === "brake" && key === braking);
  }

  /** The film with its first frame there, once; null when it does not come. */
  function load(kind, key) {
    const [all, sources] = kind === "loop" ? [loops, LOOPS] : [brakes, BRAKES];
    return clips[kind + key] ??= ready.then(() => file(sources[key])).then((src) => new Promise((done) => {
      const v = all[key];
      v.addEventListener("loadeddata", () => done(v), { once: true });
      v.addEventListener("error", () => done(null), { once: true });
      v.src = src;
    })).catch(() => null);
  }
  async function begin() {
    begun = true;
    const first = await load("loop", "auto");
    run();
    if (first) await load("brake", "auto");
    run();
    if (first) bring();
  }

  // The films that were announced, one after the other, when those of the page are there.
  const soon = new Set();
  async function bring() {
    for (const key of soon) {
      soon.delete(key);
      await load("loop", key);
      if (BRAKES[key]) await load("brake", key);
    }
  }

  const seek = (v, to) => new Promise((done) => {
    v.addEventListener("seeked", done, { once: true });
    v.currentTime = to;
  });
  const frame = (v) => new Promise((done) => {
    const late = setTimeout(done, 120);
    (v.requestVideoFrameCallback ?? requestAnimationFrame).call(v.requestVideoFrameCallback ? v : window, () => { clearTimeout(late); done(); });
  });

  /** Changes the film at the same frame of the road: the next one waits, still, where the one on screen is about to be. */
  async function turn(key) {
    const mine = ++turns;
    if (key === on) return;
    const next = quiet() ? null : await load("loop", key), gone = () => mine !== turns;
    if (gone()) return;
    if (!next) { look(key); return void run(); }  // its first frame, still
    for (let lead = LEAD, again = false; ; again = true) {
      const since = performance.now();
      const now = loops[on], running = !now.paused && mode === "drive";
      const at = (place(on) + (running ? lead * now.playbackRate * (on === "back" ? -1 : 1) : 0) + ROUND) % ROUND;
      await seek(next, timeAt(key, Math.floor(at * FPS) / FPS + .5 / FPS));
      const took = performance.now() - since;
      if (gone()) return;
      const left = () => (((on === "back" ? -1 : 1) * (Math.floor(at * FPS) - Math.floor(place(on) * FPS)) + 288) % 192) - 96;  // frames to go; below zero it is past
      while (running && !now.paused && left() > 1) { await frame(now); if (gone()) return; }
      // One that came too late tries again, with the time that this computer took. After that the colour matters more than the road.
      if (!running || left() > -3 || again) break;
      lead = Math.min(MOST, (took / 1000) * 1.3);
    }
    const before = loops[on];
    look(key);
    run();
    before.pause();
  }

  /** From the still picture: the film starts at its place on the road. */
  async function open(key) {
    const mine = ++turns;
    opening = true;
    const v = quiet() ? null : await load("loop", key);
    if (mine === turns && v && moves()) await seek(v, timeAt(key, REST));
    if (mine !== turns) return;
    opening = false;
    look(key);
    box.dataset.film = "drive";
    run();
  }

  async function off() {
    if (mode === "off") return;
    mode = "off";
    opening = false;
    ++turns;
    run();
    await below;
    if (mode === "off") box.dataset.film = "off";
  }
  for (const v of Object.values(brakes)) for (const event of ["timeupdate", "ended", "error"]) v.addEventListener(event, () => {
    if (mode === "brake" && v === brakes[braking] && (event !== "timeupdate" || v.currentTime >= STOPPED)) off();
  });

  new IntersectionObserver((entries) => { seen = entries.at(-1).isIntersecting; run(); }).observe(box);
  document.addEventListener("visibilitychange", run);
  calm.addEventListener("change", () => { if (mode === "brake") off(); run(); });

  return {
    /** The car goes by, in the film of this colour. @param pace 1 is the autopilot's; 0 stands still where it is, and below zero is reverse. */
    drive(tone = "auto", pace = 1) {
      const rests = mode === "off" || opening, key = pace < 0 ? "back" : pace === 0 && wanted === "back" && tone === "driver" ? "back" : OF_TONE[tone] ?? tone;
      speed = Math.abs(pace);
      const other = wanted !== key;
      wanted = key;
      mode = "drive";
      if (rests) { if (other || !opening) open(key); }
      else {
        if (other) turn(key);
        box.dataset.film = "drive";
      }
      run();
    },
    /** The car stands still. @param softly it brakes before, when it was driving on screen. */
    stop(softly) {
      if (mode === "off" || (mode === "brake" && softly)) return;
      const v = brakes[on], loop = loops[on];
      if (!softly || !v || v.readyState < 2 || loop.paused) return void off();
      [mode, braking] = ["brake", on];
      for (const b of Object.values(brakes)) b.classList.toggle("on", b === v);
      v.currentTime = 0;
      run();
      v.addEventListener("seeked", () => { if (mode === "brake") box.dataset.film = "brake"; }, { once: true });
    },
    /** These films will be needed soon. */
    want(tones) {
      if (quiet()) return;
      for (const key of tones) soon.add(key);
      clips.brakeauto?.then(bring);
    },
    /** The pace at which the film on screen comes to its first frame in that many seconds: the clip that brakes starts there. */
    paceToSeam(seconds) {
      const left = ROUND - place(on), far = left + ROUND, close = (s) => Math.abs(s / seconds - 1);
      return (close(far) < close(left) ? far : left) / Math.max(seconds, .05);
    },
    get drives() { return mode === "drive"; },
    /** Frames between the film on screen and its first frame. */
    get fromSeam() { const f = place(on) * FPS; return Math.min(f, 192 - f); },
  };
}
