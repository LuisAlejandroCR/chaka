// panel.js: the data of the viewer: the connection, the readings of now, every step in a table and the two files to download.
// It only draws what it gets, and it is the same for the demo and for live. What a line says is in state.js, what goes in the
// files in data.js, and where the lines come from in viewer.js. Steps have a number and never a time; the
// record has one date, in the header.
import { fileName, toCsv, toJson } from "./data.js";
import { readState } from "./state.js";

// The states of /live.json. Without one of them there is no connection.
const LINKS = {
  live: "Connected",
  off: "QNX does not answer",
  "no guard": "No guard in QNX",
  "no bridge": "No bridge in QNX",
  "no wifi": "No Wi-Fi",
  "no can": "The car is silent",
};

const make = (tag, more = {}, ...inside) => {
  const e = Object.assign(document.createElement(tag), more);
  e.append(...inside);
  return e;
};
const pilot = ({ confidence }) => (Number.isFinite(confidence) ? confidence : null);

function save(text, type, name) {
  const a = make("a", { href: URL.createObjectURL(new Blob([text], { type })), download: name });
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}

/** @returns now(step, label, state) for the connection and the readings, table(run) for the steps and the files, and mark(i) for the
 *  row of now, which is the last one until somebody says another. */
export function createPanel(root) {
  const $ = (name) => root.querySelector(`[data-part="${name}"]`);
  const box = $("steps"), table = box.querySelector("table");
  let run, rows = [], at = 0;

  const write = (name, value, unit) => {
    $(name).textContent = value === null ? "no reading" : `${value} ${unit}`;
    $(name).classList.toggle("none", value === null);
  };

  function now(step, label, state) {
    const { laser, sound } = readState(step);
    $("link").textContent = LINKS[state] ?? "Not connected";
    $("link").dataset.tone = state === "live" ? "auto" : state ? "unsure" : "";
    $("label").textContent = label;
    write("laser", laser, "mm");
    write("sound", sound, "mm");
    write("pilot", pilot(step), "%");
  }

  function row(step, i) {
    const s = readState(step), cell = (value) => make("td", { className: "number" }, value === null ? "–" : String(value));
    const why = make("td", {}, s.cause, ...(step.press ? [make("small", {}, `Button: ${step.press}`)] : []));
    const tr = make("tr", {}, make("th", { scope: "row" }, String(i + 1)), make("td", {}, make("b", {}, s.word)), why, cell(s.laser), cell(s.sound), cell(pilot(step)));
    tr.dataset.tone = s.tone;
    return tr;
  }

  function show(next) {
    const { scrollTop } = box, atEnd = box.scrollHeight - box.clientHeight - scrollTop < 40;
    run = next;
    $("date").textContent = run.date;
    for (const b of root.querySelectorAll("button")) b.disabled = run.cases.length === 0;
    $("empty").hidden = run.cases.length > 0;
    box.hidden = run.cases.length === 0;
    table.classList.toggle("no-pilot", run.cases.every((c) => c.steps.every((s) => pilot(s) === null)));
    rows = [];
    for (const body of [...table.tBodies]) body.remove();
    table.append(...run.cases.map(({ title, steps }) => {
      const lines = steps.map(row);
      rows.push(...lines);
      return make("tbody", {}, make("tr", { className: "case" }, make("th", { colSpan: 6, scope: "rowgroup" }, title)), ...lines);
    }));
    mark(rows.length - 1);
    if (!atEnd) box.scrollTop = scrollTop;  // somebody reads an older line
  }

  // Only the table scrolls, never the page: who reads the card stays there.
  function mark(i) {
    rows[at]?.removeAttribute("aria-current");
    const r = rows[at = i];
    if (!r) return;
    r.setAttribute("aria-current", "step");
    box.scrollTop = r.offsetTop - box.clientHeight / 2;
  }

  $("csv").addEventListener("click", () => save(toCsv(run), "text/csv", fileName(run, "csv")));
  $("json").addEventListener("click", () => save(toJson(run), "application/json", fileName(run, "json")));
  root.addEventListener("toggle", () => mark(at));
  return { now, table: show, mark };
}
