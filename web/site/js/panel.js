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
 *  @returns now(step, label, state) for the source and the readings, record(run, jumps) for the steps and the files, and mark(i) for
 *  the step of now, which is the last one until somebody says another. In live, when what is true now is not the last step,
 *  as without a connection, no step is marked and the word goes above them. */
export function createPanel(root, button, jump) {
  const $ = (name) => root.querySelector(`[data-part="${name}"]`);
  let run, all = [], shown = null, jumps = Boolean(jump);

  function write(name, value, unit) {
    $(name).textContent = value === null ? "no reading" : `${value} ${unit}`;
    $(name).classList.toggle("none", value === null);
  }

  function now(step, label, state) {
    const { laser, sound, word, cause, tone } = readState(step), last = all.length ? readState(all.at(-1).step) : {};
    if (!jumps) {
      const past = last.word !== word || last.cause !== cause, marked = $("steps").querySelector("[aria-current]");
      $("verdict").hidden = !past;
      $("verdict").dataset.tone = tone;
      $("word").textContent = word;
      $("cause").textContent = cause;
      if (past) marked?.removeAttribute("aria-current");
      else if (!marked) mark(all.length - 1);
    }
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
    const line = jumps ? make("button", { type: "button" }, ...inside) : make("p", {}, ...inside);
    line.dataset.tone = s.tone;
    if (jumps) line.addEventListener("click", () => jump(at));
    return make("li", {}, line);
  }

  function record(next, mayJump = Boolean(jump)) {
    jumps = mayJump;
    [run, all, shown] = [next, allSteps(next), null];
    const { cases, date } = run, empty = cases.length === 0;
    $("date").textContent = date;
    $("date").hidden = date === "Simulated";  // the label says it
    $("csv").disabled = $("json").disabled = $("steps").hidden = empty;
    $("empty").hidden = !empty;
    if (jumps) $("verdict").hidden = true;
    $("pilot").parentElement.hidden = all.every(({ step }) => pilot(step) === null);
    if (empty) $("steps").replaceChildren();
    else mark(all.length - 1);
  }

  function mark(i) {
    const { c, s } = all[i], { title, steps } = run.cases[c], list = $("steps"), focused = list.contains(document.activeElement);
    if (shown !== c) {
      shown = c;
      list.setAttribute("aria-label", `Steps of ${title}`);
      list.replaceChildren(...steps.map((step, place) => row(step, place, i - s + place)));
    }
    [...list.children].forEach((li, place) => {
      if (place === s) li.firstChild.setAttribute("aria-current", "step");
      else li.firstChild.removeAttribute("aria-current");
    });
    if (focused && !list.contains(document.activeElement)) list.children[s].firstChild.focus({ preventScroll: true });  // its step went with the case before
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

  // On a phone the drawer is a sheet over the page: what gets the focus out of sight goes above it, before the browser moves it.
  addEventListener("focusin", ({ target }) => {
    const sheet = root.getBoundingClientRect(), { top, bottom } = target.getBoundingClientRect(), under = bottom + 8 - sheet.top;
    if (!root.hidden && sheet.left === 0 && (under > 0 || top < 0) && !root.contains(target)) scrollBy(0, under);
  });

  button.addEventListener("click", () => open(root.hidden));
  $("close").addEventListener("click", () => open(false));
  addEventListener("keydown", (e) => { if (e.key === "Escape" && !root.hidden) open(false); });
  $("csv").addEventListener("click", () => save(toCsv(run), "text/csv", fileName(run, "csv")));
  $("json").addEventListener("click", () => save(toJson(run), "application/json", fileName(run, "json")));
  button.hidden = false;
  return { now, record, mark };
}
