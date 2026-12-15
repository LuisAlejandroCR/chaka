// rules.js: what may go from the author's computer to the public page, and for how long it counts as "now". Pure checks, no
// storage: functions/live/send.js and state.js use them. Nothing here, or there, goes the other way: there is no field, no
// route and no answer that could carry an order to the car. Differs from site/js/desk.js, which reads the result in the page.

export const OLD = 4000;      // ms without a beat of the sender, and nothing is live any more
export const GAP = 200;       // ms between two writes, at least
export const MAX = 8000;      // characters of one message
export const STEPS = 20;      // the last ones that are kept
export const FORGET = 60000;  // ms after which a sender that died without a goodbye is deleted

const SCENES = ["clear", "block", "glass"], DECISIONS = ["AUTO", "STOP", "DRIVER", "TAKEOVER"], LINKS = ["qnx", "wifi", "can"];
const STATES = ["off", "no guard", "no bridge", "no wifi", "no can", "live"], SOURCES = ["real", "typed", "made up"];
const REASONS = ["path clear", "obstacle ahead", "driver took over", "car silent", "sensor missing", "sensors disagree", "pilot silent",
  "low confidence", "nobody took over"];  // every word of qnx/takeover_guard/takeover_policy.c, and no other

const whole = (most) => (v) => Number.isInteger(v) && v >= 0 && v <= most;
const or = (empty, rule) => (v) => v === empty || rule(v);
const of = (list) => (v) => list.includes(v);

/** Every field with its rule. One that is not here, or one that is missing without a rule for undefined, is a no. */
const fits = (rules) => (v) => v !== null && typeof v === "object" && !Array.isArray(v)
  && Object.keys(v).every((k) => Object.hasOwn(rules, k)) && Object.entries(rules).every(([k, rule]) => rule(v[k]));

const isStep = fits({
  scene: of(SCENES), decision: or(null, of(DECISIONS)), reason: or(null, of(REASONS)),
  laser: or(null, whole(65535)), sound: or(null, whole(65535)), confidence: or(null, whole(100)),
  lost: (v) => Array.isArray(v) && v.length <= LINKS.length && v.every(of(LINKS)),
  press: of([undefined, "take", "give back"]), left: or(undefined, whole(60)), raised: of([undefined, true]), still: or(undefined, of(REASONS)),
  blocked: of([undefined, true]),
});
const isEvent = fits({ n: whole(1e9), source: of(SOURCES), step: isStep });
const isWhole = fits({
  session: whole(2 ** 24), state: of(STATES), source: or(null, of(SOURCES)), step: isStep, last: whole(1e9),
  date: (v) => typeof v === "string" && /^(\d{4}-\d\d-\d\d|Simulated)$/.test(v),
  events: (v) => Array.isArray(v) && v.length <= STEPS && v.every(isEvent),
});
const isGoodbye = fits({ session: whole(2 ** 24), end: of([true]) });

/** What the sender said, or null when it is not exactly that. What is made up says so in its date too. */
export function readMessage(text) {
  let v;
  try { v = JSON.parse(text); } catch { return null; }
  if (isGoodbye(v)) return v;
  return isWhole(v) && (v.source === "made up") === (v.date === "Simulated") ? v : null;
}

/** Whether both are the same, in a time that does not depend on where they differ: two digests always have the same length. */
export async function sameKey(a, b) {
  const digest = async (v) => new Uint8Array(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(v)));
  const [x, y] = await Promise.all([digest(a), digest(b)]);
  return x.reduce((all, byte, i) => all | (byte ^ y[i]), 0) === 0;
}

/** The headers of every answer: _headers of the site does not reach what a Function says. */
export const HEADERS = { "Cache-Control": "no-store", "X-Content-Type-Options": "nosniff", "Content-Security-Policy": "default-src 'none'", "Referrer-Policy": "no-referrer" };
