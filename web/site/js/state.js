// state.js: what the card says about one line of the record or one live answer. Pure functions, no page.
// It never decides who drives: it repeats the answer of QNX. Any fault, or no fresh answer, reads UNKNOWN with its cause: QNX
// says DRIVER there, and this is the only place that changes the word. Differs from app.js, which draws it.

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
  can: { node: "can", tag: "no cable" },
  wifi: { node: "bridge", tag: "no Wi-Fi" },
  qnx: { node: "qnx", tag: "lost" },
};

/** @returns what to show: the word, its cause, whether QNX answered, if it is a fault, the two readings and the lost links. */
export function readState(step) {
  const lost = Array.isArray(step.lost) ? step.lost.filter((l) => l in LINKS) : [];
  const answered = WORDS.includes(step.decision) && !lost.includes("wifi") && !lost.includes("qnx");
  const tags = {};
  for (const l of lost) tags[LINKS[l].node] = LINKS[l].tag;
  const fault = !answered || (step.decision === "DRIVER" && step.reason !== "driver took over");
  return {
    word: fault ? "UNKNOWN" : step.decision,
    cause: answered ? CAUSES[step.reason] ?? "You are driving" : lostCause(lost),
    answered,
    fault,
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

/** The line of the record as text, with the words that QNX uses in /dev/chaka/decision. */
export function recordLine(step) {
  const s = readState(step);
  const mm = (v) => (v === null ? "missing" : `${v} mm`);
  if (!s.answered) return `no fresh decision in the car | ${Object.values(s.tags).join(", ") || "guard silent"}`;
  return `decision: ${step.decision} | reason: ${step.reason} | laser ${mm(s.laser)}, ultrasonic ${mm(s.sound)}`;
}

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
