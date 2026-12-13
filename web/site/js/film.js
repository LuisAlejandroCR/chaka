// film.js: the film of the car that drives, over the still picture of the table. It is a render, and each page says so. The poster
// is the first frame of the loop and comes first; the loop comes when the page is ready, and after it the clip that brakes the
// car. With reduced motion, data saving or a missing file the poster stays. Which state drives is in state.js, who asks in scene.js.
// The landing plays another film in its place: the story of the states, which says at each moment where it is.

// The first format that the browser plays is the only one that it loads.
const LOOP = [["assets/hero-loop.webm", 'video/webm; codecs="vp9"'], ["assets/hero-loop.mp4", 'video/mp4; codecs="avc1.640028"']];
export const STORY = [["assets/story.webm", 'video/webm; codecs="vp9"'], ["assets/story.mp4", 'video/mp4; codecs="avc1.640028"']];
const BRAKE = [["assets/hero-brake.mp4", 'video/mp4; codecs="avc1.640028"']];
const STOPPED = 1.5;  // seconds of the brake clip: from here the car stands still

const calm = matchMedia("(prefers-reduced-motion: reduce)");
const quiet = () => calm.matches || Boolean(navigator.connection?.saveData);
const ready = new Promise((done) => (document.readyState === "complete" ? done() : addEventListener("load", done, { once: true })));

/** A whole file, once for every film of the page. The public host sends no ranges, and without them Safari plays nothing. */
const asked = {};
function file(formats) {
  const [src, type] = formats.find(([, type]) => document.createElement("video").canPlayType(type)) ?? [];
  if (!src) return Promise.reject(new Error("no format"));
  return asked[src] ??= fetch(src).then(async (r) => {
    if (!r.ok) throw new Error(`${src}: ${r.status}`);
    return URL.createObjectURL(new Blob([await r.arrayBuffer()], { type }));
  });
}

/** Fills the box, which can carry the poster already. data-film says what it shows: drive, brake, or off, when the picture below shows.
 *  @param below a promise: the picture below is there, so the film can go.
 *  @param from seconds: where the first round starts, so that a film that comes out of the dark does not hide the poster.
 *  @param told called with the second that shows, several times each second. */
export function createFilm(box, { poster, film = LOOP, from = 0, brakes = false, below = Promise.resolve(), changed, told } = {}) {
  if (!box.firstElementChild) box.append(Object.assign(new Image(), { src: poster, alt: "" }));
  const clip = (className) => Object.assign(document.createElement("video"), { className, muted: true, playsInline: true, preload: "auto" });
  const loop = clip("loop"), brake = brakes ? clip("brake") : null;
  loop.loop = true;
  if (told) loop.addEventListener("timeupdate", () => told(loop.currentTime));
  box.append(...[loop, brake].filter(Boolean));
  let mode = "drive", seen = false, held = false, begun = false;
  box.dataset.film = mode;

  const play = (video, on) => { if (!on) video.pause(); else if (video.paused) video.play().catch(() => {}); };
  function run() {
    const on = seen && !held && !document.hidden && !quiet();
    if (on && !begun) begin();
    for (const v of [loop, brake]) if (v) v.hidden = quiet();
    if (loop.src) play(loop, on && mode !== "off");  // below the brake clip it goes on until the car is still, so the change has no hole
    if (brake?.src) play(brake, on && mode === "brake");
  }
  async function begin() {
    begun = true;
    await ready;
    try {
      loop.src = await file(film);
      if (from) loop.currentTime = from;
      for (const event of ["loadeddata", "playing"]) loop.addEventListener(event, () => changed?.());  // at the first one Firefox is still looking for "from"
      run();
      if (brake) brake.src = await file(BRAKE);
    } catch {}  // the poster, or a stop without the brake clip
  }
  async function off() {
    if (mode === "off") return;
    mode = "off";
    run();
    await below;
    if (mode === "off") box.dataset.film = "off";
  }
  if (brake) for (const event of ["timeupdate", "ended", "error"]) brake.addEventListener(event, () => {
    if (mode === "brake" && (event !== "timeupdate" || brake.currentTime >= STOPPED)) off();
  });

  new IntersectionObserver((entries) => { seen = entries.at(-1).isIntersecting; run(); }).observe(box);
  document.addEventListener("visibilitychange", run);
  calm.addEventListener("change", () => { if (mode === "brake") off(); run(); changed?.(); });

  return {
    drive() {
      mode = box.dataset.film = "drive";
      run();
    },
    /** The car stands still. @param softly it brakes before, when it was driving on screen. */
    stop(softly) {
      if (mode === "off" || (mode === "brake" && softly)) return;
      if (!softly || !brake || brake.readyState < 2 || loop.paused) return void off();
      mode = "brake";
      brake.currentTime = 0;
      run();
      brake.addEventListener("seeked", () => { if (mode === "brake") box.dataset.film = "brake"; }, { once: true });
    },
    /** The button of who looks: it stays where it is until the same button lets it go. */
    hold(on) { held = on; run(); },
    get plays() { return Boolean(loop.src) && loop.readyState > 1 && !quiet(); },
  };
}
