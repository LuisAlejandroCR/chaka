// panel.js: the record of the viewer, a drawer beside the picture: where the lines come from, the date, the readings of now,
// the steps of the case on screen and the two files to download, which have every case. It only draws what it gets, and it is
// the same for the demo and for live. What a line says is in state.js, what goes in the files in data.js, and where the lines
// come from in viewer.js. Steps have a number and never a time; the record has one date.
import { fileName, toCsv, toJson } from "./data.js";
import { allSteps, readState } from "./state.js";

// The states of /live.json. Without one of them the lines come from a file.
export const LINKS = {
  live: "Connected",
  off: "QNX does not answer",
  "no guard": "No guard in QNX",
  "no bridge": "No bridge in QNX",
  "no wifi": "No Wi-Fi",
  "no can": "The car is silent",
  gone: "Not connected",
};
const PRESSES = { take: "Take control", "give back": "Give back control" };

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

/** button opens and closes the drawer. @param jump goes to a step of the record; without it the steps are only text.
 *  @returns now(step, label, state) for the source and the readings, record(run) for the steps and the files, and mark(i) for
 *  the step of now, which is the last one until somebody says another. */
export function createPanel(root, button, jump) {
  const $ = (name) => root.querySelector(`[data-part="${name}"]`);
  let run, all = [], shown = null;

  function write(name, value, unit) {
    $(name).textContent = value === null ? "no reading" : `${value} ${unit}`;
    $(name).classList.toggle("none", value === null);
  }

  function now(step, label, state) {
    const { laser, sound } = readState(step);
    $("link").hidden = !state;
    $("link").textContent = LINKS[state] ?? "";
    $("from").dataset.tone = state === "live" ? "auto" : state ? "unsure" : "";
    $("label").textContent = label;
    write("laser", laser, "mm");
    write("sound", sound, "mm");
    write("pilot", pilot(step), "%");
  }

  function row(step, place, at) {
    const s = readState(step);
    const inside = [make("span", { className: "number" }, `Step ${place + 1}`), make("b", {}, s.word), make("span", {}, PRESSES[step.press] ?? s.cause)];
    const line = jump ? make("button", { type: "button" }, ...inside) : make("p", {}, ...inside);
    line.dataset.tone = s.tone;
    if (jump) line.addEventListener("click", () => jump(at));
    return make("li", {}, line);
  }

  function record(next) {
    [run, all, shown] = [next, allSteps(next), null];
    const { cases, date } = run, empty = cases.length === 0;
    $("date").textContent = date;
    $("date").hidden = date === "Simulated";  // the label says it
    $("csv").disabled = $("json").disabled = $("steps").hidden = empty;
    $("empty").hidden = !empty;
    $("pilot").parentElement.hidden = all.every(({ step }) => pilot(step) === null);
    if (empty) $("steps").replaceChildren();
    else mark(all.length - 1);
  }

  function mark(i) {
    const { c, s } = all[i], { title, steps } = run.cases[c], list = $("steps");
    if (shown !== c) {
      shown = c;
      list.setAttribute("aria-label", `Steps of ${title}`);
      list.replaceChildren(...steps.map((step, place) => row(step, place, i - s + place)));
    }
    [...list.children].forEach((li, place) => {
      if (place === s) li.firstChild.setAttribute("aria-current", "step");
      else li.firstChild.removeAttribute("aria-current");
    });
    const box = $("list"), { top, bottom } = box.getBoundingClientRect(), r = list.children[s].getBoundingClientRect();
    if (r.top < top || r.bottom > bottom) box.scrollTop += r.top - top - 8;  // only the list moves, never the page
  }

  function open(on) {
    root.hidden = !on;
    document.body.classList.toggle("recording", on);
    button.setAttribute("aria-expanded", String(on));
    if (on) $("title").focus({ preventScroll: true });
    else button.focus({ preventScroll: true });
  }

  button.addEventListener("click", () => open(root.hidden));
  $("close").addEventListener("click", () => open(false));
  addEventListener("keydown", (e) => { if (e.key === "Escape" && !root.hidden) open(false); });
  $("csv").addEventListener("click", () => save(toCsv(run), "text/csv", fileName(run, "csv")));
  $("json").addEventListener("click", () => save(toJson(run), "application/json", fileName(run, "json")));
  button.hidden = false;
  return { now, record, mark };
}
