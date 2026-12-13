// player.js: the player of the landing. It goes through the three states by itself, or stays on the one that was picked. It
// knows no words and no page: landing.js shows each step.
const BEFORE = 1600, EVENT = 5000;  // reading pace of the page, nothing measured: a fault takes two seconds to brake

/** How a state is told: first the clear road, then what happens. */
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
    go,
  };
}
