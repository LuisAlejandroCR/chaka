// player.js: the player of the landing. It goes through the three states by itself, or stays on the one that was picked. The
// stretch of a state comes from one of two sources that work alike: the drawn scene, or the film of the real car when
// data/hardware.json has one. It knows no words: landing.js shows each step.
const BEFORE = 1600, EVENT = 3800;  // reading pace of the page, nothing measured

/** The scene: first the clear road, then what happens. */
export function drawn(show) {
  let timer;
  return {
    start({ before, event }, done) {
      show(before);
      timer = setTimeout(() => { show(event); timer = setTimeout(done, EVENT); }, BEFORE);
    },
    still: ({ event }) => show(event),
    stop: () => clearTimeout(timer),
  };
}

/** The film: each state is the stretch from start to end. */
export function filmed(video, show) {
  const enter = ({ event, start, end }) => {
    show(event);
    if (video.currentTime < start || video.currentTime >= end) video.currentTime = start;
  };
  return {
    start(state, done) {
      enter(state);
      video.ontimeupdate = () => { if (video.currentTime < state.start || video.currentTime >= state.end) done(); };
      video.play().catch(() => {});  // a pause that comes first is not an error
    },
    still: enter,
    stop() { video.ontimeupdate = null; video.pause(); },
  };
}

/** @param changed called with the state on screen and whether it plays. @returns what the buttons need. */
export function createPlayer(source, states, { playing, changed }) {
  let at = 0, picked = false, seen = false;
  const go = () => {
    source.stop();
    if (!playing) source.still(states[at]);
    else if (seen) source.start(states[at], next);
    changed(states[at], playing);
  };
  const next = () => {
    if (!picked) at = (at + 1) % states.length;
    go();
  };
  return {
    pick(i, play) { at = i; picked = true; playing ||= play; go(); },
    toggle() { playing = !playing; go(); },
    see(now) { seen = now; if (playing) go(); },
    use(other) { source.stop(); source = other; go(); },
    go,
  };
}
