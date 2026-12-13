// data.js: the recording of the live view and its two files: a JSON that the demo replays as data/run.json, and a CSV.
// Pure functions, no page. It keeps the words of QNX, and only adds to each line its sentence and its case.
// Differs from state.js, which turns one line into the words of the card. No times anywhere: lines only have an order, and
// the whole record has one date, or "Simulated" in its place.

// The limits of the guard (qnx/takeover_guard/takeover_limits.h).
const LIMITS = { stop_mm: 300, range_mm: 1200 };
const KEEP = 1000;

/** An empty recording that will take all the events the server still has; or, given an answer of /live.json, one that starts there. */
export function newRecording(answer) {
  const lines = answer?.source ? [{ ...answer.step, source: answer.source }] : [];
  return { server: answer?.server, last: answer?.last ?? 0, date: answer?.date, dropped: false, lines };
}

/** Whether the server started again after this recording: its count did too, so it has to be asked for everything. */
export const isOther = (recording, { server }) => recording.last > 0 && server !== recording.server;

/** The recording with what one answer of /live.json?after=<recording.last> adds to it, or of ?after=0 when isOther. */
export function addEvents(recording, answer) {
  const { server, events, last, date } = answer, from = isOther(recording, answer) ? 0 : recording.last;
  const lines = [...recording.lines, ...events.map((e) => ({ ...e.step, source: e.source }))];
  const missed = events.length > 0 && events[0].n > from + 1;
  return { server, last, date: recording.date ?? date, dropped: recording.dropped || missed || lines.length > KEEP, lines: lines.slice(-KEEP) };
}

const same = (a, b) => a?.decision === b.decision && a?.reason === b.reason && a?.still === b.still && a?.raised === b.raised && a?.moving === b.moving && a?.blocked === b.blocked;
const driving = (line) => ["AUTO", "STOP", "TAKEOVER"].includes(line?.decision);  // not the driver

// A press comes with the answer from before it, and the demo wants it on the line that it led to.
// The car also asks for the driver by itself when it stops hearing QNX, and the frame does not say which. So "take" only stays
// when nothing else explains it: the next thing is a driver at the wheel, or one who gives the car back.
function placePresses(lines) {
  const placed = [];
  let press;
  lines.forEach((line, i) => {
    const before = lines[i - 1], next = lines[i + 1];
    const alone = line.press && next && !next.press;
    if (alone && line.press === "give back" && driving(next)) press = line.press;
    else if (alone && line.press === "take" && driving(line) && next.reason === "driver took over") press = line.press;
    else if (line.press !== "take" || (driving(before) && next?.press === "give back")) {
      placed.push(press ? { ...line, press } : line);
      press = undefined;
    }
  });
  return placed;
}

// The same answer again is the same event. The bridge notices that the Wi-Fi is gone later than the guard notices that the
// car is silent, so what counts is the lost link that is nearest to QNX.
function joinRepeated(lines) {
  const depth = (line) => ["can", "wifi", "qnx"].indexOf(line.lost[0]);
  const joined = [];
  for (const line of lines) {
    const before = joined.at(-1);
    if (line.press || !before || !same(before, line)) joined.push(line);
    else if (depth(line) > depth(before)) joined[joined.length - 1] = before.press ? { ...line, press: before.press } : line;
  }
  return joined;
}

const isFault = (line) => !line.decision || line.lost.length > 0 || line.decision === "TAKEOVER" || (line.decision === "DRIVER" && (line.reason !== "driver took over" || Boolean(line.still)));

const FAULTS = {
  "car silent": ["can", "Car silent", "QNX no longer hears the car, and calls the driver."],
  "sensor missing": ["sensors", "Sensor missing", "A sensor gives no reading, and QNX calls the driver."],
  "sensors disagree": ["sensors", "Sensors disagree", "The two sensors do not agree, so one of them is wrong. QNX calls the driver."],
  "pilot silent": ["button", "Autopilot silent", "The autopilot went silent, and QNX calls the driver."],
  "low confidence": ["button", "Autopilot not sure", "The autopilot is not sure enough, and QNX calls the driver."],
};

/** The icon (an id of data/run.json), the title and the sentence of a fault. */
function fault(line) {
  if (line.lost.includes("wifi")) return ["wifi", "Wi-Fi lost", "The Wi-Fi is gone. No answer from QNX reaches the car."];
  if (line.lost.includes("qnx") && line.decision) return ["qnx", "Bridge lost", "The bridge in QNX is gone. No answer reaches the car."];
  if (line.lost.includes("qnx")) return ["qnx", "QNX lost", "QNX does not answer."];
  return FAULTS[line.still ?? line.reason] ?? ["qnx", "Guard lost", "Nobody decides in QNX: the guard is not there."];
}

function sentence(line, before) {
  if (line.press && same(before, line)) return "The driver pressed the button, and QNX still says the same.";
  if (line.blocked) return "There is an obstacle ahead, and the car does not go towards it. Reverse gets it out.";
  if (line.moving) return `A person drives${isFault(line) ? ", and the fault is still there" : ""}.`;
  if (line.decision === "TAKEOVER") return line.raised ? "Nobody answers, and QNX insists." : `${fault(line)[2].split(".")[0].replace(/, and QNX calls the driver$/, "")}. The car goes on, and QNX asks the driver to take over.`;
  if (line.reason === "nobody took over") return before?.reason === line.reason ? "The fault is gone. QNX still waits for the driver." : "Nobody took over in time. The car slows down and stops.";
  if (line.decision === "DRIVER" && line.still) return before?.decision === "TAKEOVER" ? "The driver took over. The fault is still there." : "The driver has the car, and the fault is still there.";
  if (line.reason === "pilot silent" && before && (before.reason === "car silent" || !before.decision)) return "QNX hears the car again, and its autopilot comes last.";
  if (isFault(line)) return fault(line)[2];
  if (line.press === "take") return "The car asked for the driver: somebody pressed the button, or it stopped hearing QNX.";
  if (line.decision === "DRIVER") return before && isFault(before) ? "The fault is gone. QNX still waits for the driver." : "The driver has the car.";
  if (line.decision === "STOP") return `${line.press ? "The driver pressed the button, but there" : "There"} is an obstacle ahead, and QNX stops the car.`;
  if (line.press) return "The driver pressed the button, and the autopilot may drive again.";
  if (!before) return "The way is clear, and the autopilot may drive.";
  return `The ${before.decision === "STOP" ? "way is clear again" : "fault is gone"}, and the autopilot may drive again.`;
}

function nameOf(steps) {
  const wrong = steps.find(isFault);
  const [id, title] = wrong ? fault(wrong)
    : steps.some((s) => s.reason === "driver took over" || s.press) ? ["button", "Driver steps in"]
    : steps.some((s) => s.decision === "STOP") ? ["obstacle", "Obstacle"]
    : ["obstacle", "Path clear"];
  return [id, steps[0].decision === "AUTO" ? title : "At the start"];
}

function toStep(line, before) {
  const { press, scene, decision, reason, left, raised, still, laser, sound, confidence, lost, moving, blocked } = line;
  return {
    what: sentence(line, before), ...(press && { press }), scene, decision, reason, ...(Number.isFinite(left) && { left }), ...(raised && { raised }), ...(still && { still }),
    laser, sound, confidence, lost, ...(moving && { moving }), ...(blocked && { blocked }),
  };
}

// A case goes from AUTO to the next AUTO, which also opens the case after it. The first and the last one may be cut: they
// stay as they were recorded.
function cutCases(lines) {
  const cases = [[]];
  lines.forEach((line, i) => {
    const open = cases.at(-1);
    open.push(toStep(line, lines[i - 1]));
    if (open.length > 1 && line.decision === "AUTO" && line.press !== "take") cases.push([toStep({ ...line, press: undefined })]);
  });
  if (cases.length > 1 && cases.at(-1).length === 1 || lines.length === 0) cases.pop();
  const seen = {};
  return cases.map((steps) => {
    const [id, title] = nameOf(steps);
    seen[title] = (seen[title] ?? 0) + 1;
    return { id, title: seen[title] > 1 ? `${title} ${seen[title]}` : title, steps };
  });
}

/** The recording as the object of data/run.json. One simulated line makes all of it simulated. Without lines it has no cases. */
export function toRun({ lines, dropped, date }) {
  const source = lines.find((l) => l.source.kind !== "recorded")?.source ?? lines[0]?.source;
  return {
    about: "The record of the live view of chaka, as data/run.json: one line per change in what QNX says. No times on purpose."
      + (dropped ? " It was too long: the oldest lines are missing." : ""),
    source,
    date: date ?? "Simulated",
    ...LIMITS,
    cases: cutCases(joinRepeated(placePresses(lines))),
  };
}

/** The text of the JSON file, one line per step, so that a person can change it. */
export function toJson(run) {
  const { cases, ...head } = run, line = JSON.stringify;
  const top = Object.entries(head).map(([key, value]) => `  ${line(key)}: ${line(value)},\n`).join("");
  const blocks = cases.map(({ steps, ...c }) =>
    `    ${line(c).slice(0, -1)},"steps":[\n${steps.map((s) => `      ${line(s)}`).join(",\n")}\n    ]}`);
  return `{\n${top}  "cases": [\n${blocks.join(",\n")}\n  ]\n}\n`;
}

const COLUMNS = ["case", "step", "decision", "reason", "laser_mm", "ultrasonic_mm", "pilot_confidence", "lost", "button", "source", "date"];
const MORE = ["seconds_left", "raised", "still_wrong", "wheels"];  // only in a record that has them: the others keep the columns they had

/** The text of the CSV file (RFC 4180), one row per step. A missing reading is an empty cell, never a zero. The date of
 *  the record is only in the first row. */
export function toCsv(run) {
  const more = run.cases.some((c) => c.steps.some((s) => Number.isFinite(s.left) || s.still || s.moving || s.blocked));
  const rows = run.cases.flatMap((c) => c.steps.map((s, i) => [c.title, i + 1, s.decision, s.reason, number(s.laser),
    number(s.sound), number(s.confidence), (s.lost ?? []).join(" "), s.press, run.source.label, "",
    ...(more ? [number(s.left), s.raised ? "yes" : "", s.still, s.blocked ? "blocked" : s.moving ? "by hand" : ""] : [])]));
  if (rows.length) rows[0][COLUMNS.indexOf("date")] = run.date;
  return [[...COLUMNS, ...(more ? MORE : [])], ...rows].map((row) => `${row.map(cell).join(",")}\r\n`).join("");
}

const number = (n) => (Number.isFinite(n) && n >= 0 ? n : null);

function cell(value) {
  if (typeof value === "number") return String(value);
  let text = String(value ?? "");
  if (/^[=+\-@\t\r\n]/.test(text)) text = `'${text}`;  // a spreadsheet would run it as a formula
  return /[",\r\n]/.test(text) ? `"${text.replaceAll('"', '""')}"` : text;
}

/** The name of a file, which also says what it is: chaka-recorded.csv or chaka-simulated.json. */
export const fileName = (run, ending) => `chaka-${run.source.kind === "recorded" ? "recorded" : "simulated"}.${ending}`;
