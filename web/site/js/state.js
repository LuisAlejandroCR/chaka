// state.js: what the card says about one line of the record or one live answer. Pure functions, no page.
// It never decides who drives: it repeats the answer of QNX. Any fault, or no fresh answer, shows its cause next to the word.
// Differs from viewer.js and landing.js, which draw it.

// What a fault says. When QNX answers it is the word of QNX, DRIVER, as when a person drives: the cause tells them apart. When
// no fresh answer comes from QNX, the page says UNSURE, a word that QNX never uses. To say something else, change it here;
// record.test.mjs then names the texts of the HTML that have to follow.
export const FAULT = { word: "DRIVER", tone: "driver" };
export const NO_ANSWER = { word: "UNSURE", tone: "unsure" };
// Before its first answer nothing was lost: the person starts at the wheel, as on the screen of the car.
export const WAITING = { word: "DRIVER", tone: "driver" };

const WORDS = ["AUTO", "STOP", "DRIVER"];

const CAUSES = {
  "driver took over": "You are driving",
  "car silent": "The car is not answering",
  "sensor missing": "A sensor is missing",
  "sensors disagree": "The sensors disagree",
  "pilot silent": "The pilot is not answering",
  "low confidence": "The pilot is not sure",
  "obstacle ahead": "Obstacle ahead",
  "path clear": "Path clear",
};

const LINKS = {
  can: { node: "can", tag: "silent" },
  wifi: { node: "bridge", tag: "no Wi-Fi" },
  qnx: { node: "qnx", tag: "lost" },
};

/** @returns what to show: the word, its tone (the name of a colour), its cause, whether QNX answered, if it is a fault, if the car drives, the two readings and the lost links. */
export function readState(step) {
  const lost = Array.isArray(step.lost) ? step.lost.filter((l) => l in LINKS) : [];
  const answered = WORDS.includes(step.decision) && !lost.includes("wifi") && !lost.includes("qnx");
  const tags = {};
  for (const l of lost) tags[LINKS[l].node] = LINKS[l].tag;
  const waiting = !answered && step.waiting === true;
  if (!answered && !waiting && !lost.length) tags.qnx = "no answer";  // QNX is there, and its guard is not
  const fault = !waiting && (!answered || (step.decision === "DRIVER" && step.reason !== "driver took over"));
  // A person can drive or just have the wheel: the car only goes by when the line says so, and no line of today does.
  const drives = answered && !fault && (step.decision === "AUTO" || (step.decision === "DRIVER" && step.moving === true));
  return {
    ...(waiting ? WAITING : !answered ? NO_ANSWER : fault ? FAULT : { word: step.decision, tone: step.decision.toLowerCase() }),
    cause: waiting ? "Waiting for QNX" : answered ? CAUSES[step.reason] ?? "You are driving" : lostCause(lost),
    answered,
    fault,
    drives,
    lost,
    laser: reading(step.laser),
    sound: reading(step.sound),
    tags,
  };
}

function lostCause(lost) {
  if (lost.includes("wifi")) return "No Wi-Fi";
  if (lost.includes("qnx")) return "QNX lost";
  return "The guard is not answering";
}

const reading = (mm) => (Number.isFinite(mm) && mm >= 0 ? mm : null);

/** The line of the record in one short text, with the words that QNX uses in /dev/chaka/decision. */
export function recordLine(step) {
  const s = readState(step), mm = (v) => (v === null ? "missing" : `${v} mm`);
  if (!s.answered) return ["No answer from QNX", s.lost.includes("wifi") ? "Wi-Fi lost" : s.lost.includes("qnx") ? "QNX lost" : []].flat().join(" \u00b7 ");
  return ["QNX 8.0", step.decision, step.reason, `${mm(s.laser)} / ${mm(s.sound)}`].join(" \u00b7 ");
}

/** All the steps of the file in a row, each with its case (c) and its place in it (s). The "step" of the address counts here, from 1. */
export const allSteps = (run) => run.cases.flatMap((c, i) => c.steps.map((step, s) => ({ c: i, s, step })));

/** What the driver button does at this point: the press that the record has next, or why there is none. */
export function buttonAt(step, next) {
  const s = readState(step);
  const mine = s.fault || s.word === "DRIVER";
  const label = mine ? "Give back control" : "Take control", wanted = mine ? "give back" : "take";
  if (next?.press === wanted) return { label, ready: true, why: "" };
  return {
    label,
    ready: false,
    why: s.fault ? "Not yet: the fault is still there, so the press does not count."
      : s.word === "STOP" ? "No need: nothing failed. The car goes on when the way is clear."
      : "Nobody presses the button at this point of the replay.",
  };
}
