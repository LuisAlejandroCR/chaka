// film.js: the film of the landing: the story of the states, which says at each moment where it is. It is a render, and the page
// says so. The poster is its first frame and comes first; the film comes when the page is ready. With reduced motion, data saving or
// a missing file the poster stays. The viewer has several films and changes from one to another: that is reel.js, which takes from
// here how a file is loaded and when nothing should move.

// The first format that the browser plays is the only one that it loads.
export const STORY = [["assets/story.webm", 'video/webm; codecs="vp9"'], ["assets/story.mp4", 'video/mp4; codecs="avc1.640028"']];

export const calm = matchMedia("(prefers-reduced-motion: reduce)");
export const quiet = () => calm.matches || Boolean(navigator.connection?.saveData);
export const ready = new Promise((done) => (document.readyState === "complete" ? done() : addEventListener("load", done, { once: true })));

/** A whole file, once for every film of the page. The public host sends no ranges, and without them Safari plays nothing. */
const asked = {};
export function file(formats) {
  const [src, type] = formats.find(([, type]) => document.createElement("video").canPlayType(type)) ?? [];
  if (!src) return Promise.reject(new Error("no format"));
  return asked[src] ??= fetch(src).then(async (r) => {
    if (!r.ok) throw new Error(`${src}: ${r.status}`);
    return URL.createObjectURL(new Blob([await r.arrayBuffer()], { type }));
  });
}

/** Fills the box, which carries the poster already.
 *  @param from seconds: where the first round starts, so that a film that comes out of the dark does not hide the poster.
 *  @param told called with the second that shows, several times each second. */
export function createFilm(box, { film = STORY, from = 0, changed, told } = {}) {
  const loop = Object.assign(document.createElement("video"), { className: "loop on", muted: true, playsInline: true, preload: "auto", loop: true });
  if (told) loop.addEventListener("timeupdate", () => told(loop.currentTime));
  box.append(loop);
  let seen = false, held = false, begun = false;
  box.dataset.film = "drive";

  function run() {
    const on = seen && !held && !document.hidden && !quiet();
    if (on && !begun) begin();
    loop.hidden = quiet();
    if (!loop.src) return;
    if (!on) loop.pause();
    else if (loop.paused) loop.play().catch(() => {});
  }
  async function begin() {
    begun = true;
    await ready;
    try {
      loop.src = await file(film);
      if (from) loop.currentTime = from;
      for (const event of ["loadeddata", "playing"]) loop.addEventListener(event, () => changed?.());  // at the first one Firefox is still looking for "from"
      run();
    } catch {}  // the poster
  }

  new IntersectionObserver((entries) => { seen = entries.at(-1).isIntersecting; run(); }).observe(box);
  document.addEventListener("visibilitychange", run);
  calm.addEventListener("change", () => { run(); changed?.(); });

  return {
    /** The button of who looks: it stays where it is until the same button lets it go. */
    hold(on) { held = on; run(); },
    get plays() { return Boolean(loop.src) && loop.readyState > 1 && !quiet(); },
  };
}
