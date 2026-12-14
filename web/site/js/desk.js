// desk.js: what the author's computer says now, as the public page gets it from /live/state. It only reads, and it asks for
// nothing by name. It turns that short answer into the one of live_server.py, with words for a visitor, so that viewer.js
// draws both in the same way. No recent answer, or one that is not right, is no answer: an old AUTO never looks like now.
// Differs from connect.js, the card, and from relay/rules.js, which decides what may get here.
import { isLive } from "./connect.js";

export const STATE = "/live/state";
export const SILENT = "Nothing comes from the author's desk any more.";
const PACE = 1000, PATIENCE = 2000, FRESH = 400;  // ms: between two questions, for an answer, and while the last one still counts

const MADE_UP = "Simulated source";
const SOURCES = {
  real: { kind: "recorded", label: "Recorded from QNX" },
  typed: { kind: "simulated", label: "Real QNX, simulated distances" },
  "made up": { kind: "simulated", label: MADE_UP },
};
const LABELS = { real: "Live from the author's desk", typed: "Live from the author's desk, simulated distances", "made up": `${MADE_UP}, not the car` };
const NOTES = {
  off: "QNX stopped answering on the author's desk.",
  "no guard": "QNX is there, but its guard is not running.",
  "no bridge": "The guard lost its way to the car.",
  "no wifi": "The box that joins QNX and the car lost its Wi-Fi.",
  "no can": "The car stopped answering.",
  live: "This is what the guard says now.",
};

/** The answer as live_server.py gives it, or null when nothing is live or it is not right. */
export function readDesk(v) {
  if (v?.live !== true || !Array.isArray(v.said?.events)) return null;
  const { session, state, source, date, step, last, events } = v.said;
  const answer = {
    server: session, state, date, step, last,
    label: LABELS[source] ?? LABELS.real,
    note: source === null ? "Waiting for the first words of the car." : NOTES[state],
    source: source === null ? null : SOURCES[source],
    events: events.map((e) => ({ n: e?.n, source: SOURCES[e?.source], step: e?.step })),
  };
  return isLive(answer) ? answer : null;
}

async function fetchState() {
  const r = await fetch(STATE, { cache: "no-store", credentials: "omit", signal: AbortSignal.timeout(PATIENCE) });
  return r.ok ? r.json() : null;
}

/** Nobody looks at a hidden tab, and every question counts for what is free in a day. */
const looked = () => new Promise((r) => {
  if (!document.hidden) return r();
  document.addEventListener("visibilitychange", r, { once: true });
});

const pause = (ms) => new Promise((r) => setTimeout(r, ms));

/** look: the answer when the car can be seen live, or null. reach: for the rows of the card, whether the desk was reached at all
 *  and its answer, live or not. ask: for watch() of viewer.js, at most one question per second. */
export function createDesk({ get = fetchState, visible = looked } = {}) {
  let last = null, at = -Infinity;

  async function fresh() {
    last = null;
    try { last = readDesk(await get()); } finally { at = performance.now(); }
    return last;
  }

  return {
    async look() {
      const answer = await fresh().catch(() => null);
      return ["live", "no can"].includes(answer?.state) ? answer : null;  // QNX decides, and its word reaches the desk
    },
    async reach() {
      try {
        return { reached: true, answer: await fresh() };
      } catch {
        return { reached: false, answer: null };  // no network, or the browser refused
      }
    },
    async ask(query) {
      if (!last || performance.now() - at > FRESH) {
        await pause(at + PACE - performance.now());
        await visible();
        await fresh();
      }
      if (!last) throw new Error("nothing is live");
      const after = Number(/after=(\d+)/.exec(query)?.[1] ?? 0);
      return { ...last, events: last.events.filter((e) => e.n > after) };
    },
  };
}
