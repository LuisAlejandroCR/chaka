// app.js: draws the state on the page and moves the replay. The replay goes event by event and waits at every press of the
// driver button, because that is the rule it tells. On this computer "?live" reads live_server.py instead, and only reads.
// What each state says is in state.js.
import { buttonAt, readState, recordLine } from "./state.js";

const $ = (id) => document.getElementById(id);
const SVG = "http://www.w3.org/2000/svg";
const STEP_PAUSE = 4200;  // reading pace of the page, nothing measured
const calm = matchMedia("(prefers-reduced-motion: reduce)");
const live = new URLSearchParams(location.search).has("live") && ["localhost", "127.0.0.1"].includes(location.hostname);

const getJson = async (path, options) => {
  const r = await fetch(path, { cache: "no-cache", ...options });
  if (!r.ok) throw new Error(`${path}: ${r.status}`);
  return r.json();
};

// ---- the picture ----

const ICONS = {
  AUTO: "M42 78 47 22M58 78 53 22M50 70v-9M50 52v-7M50 37v-5",
  STOP: "M38 20h24l17 17v24L62 78H38L21 61V37zM37 49h26",
  DRIVER: "M50 20a29 29 0 1 0 .01 0zM22 44c18-8 38-8 56 0M50 56v22M44 50a6 6 0 1 0 12 0 6 6 0 1 0-12 0",
};

const el = (name, attributes) => {
  const e = document.createElementNS(SVG, name);
  for (const [k, v] of Object.entries(attributes)) e.setAttribute(k, v);
  return e;
};

function buildScene(scene) {
  const [w, h] = scene.size, frame = $("frame"), overlay = $("overlay");
  if (!$("table").src.endsWith(scene.table)) $("table").src = scene.table;
  $("credit").textContent = scene.credit;
  for (const [name, p] of Object.entries(scene.props)) {
    const img = new Image();
    img.src = p.src;
    img.alt = "";
    img.className = "prop";
    img.dataset.prop = name;
    const [x, y, pw, ph] = p.box;
    Object.assign(img.style, { left: `${x / w * 100}%`, top: `${y / h * 100}%`, width: `${pw / w * 100}%`, height: `${ph / h * 100}%` });
    frame.insertBefore(img, overlay);
  }
  overlay.setAttribute("viewBox", `0 0 ${w} ${h}`);
  overlay.innerHTML = `<defs>
    <filter id="glow" x="-20%" y="-20%" width="140%" height="140%" filterUnits="userSpaceOnUse"><feGaussianBlur stdDeviation="7"/></filter></defs>`;
  for (const [name, [x, y]] of Object.entries(scene.laser.to)) {
    const g = el("g", { class: "beam laser", "data-scene": name });
    const line = { x1: scene.laser.from[0], y1: scene.laser.from[1], x2: x, y2: y };
    g.append(el("line", { ...line, class: "halo" }), el("line", { ...line, class: "core" }));
    overlay.append(g);
  }
  for (const [name, [x, y, r]] of Object.entries(scene.sound.to)) {
    const [fx, fy] = scene.sound.from, d = Math.hypot(x - fx, y - fy), ux = (x - fx) / d, uy = (y - fy) / d;
    const g = el("g", { class: "beam sound", "data-scene": name });
    const turn = Math.atan2(uy, ux) * 180 / Math.PI;
    g.append(el("path", { class: "cone", d: `M${fx} ${fy}L${x - uy * r} ${y + ux * r}L${x + uy * r} ${y - ux * r}Z` }),
      el("ellipse", { class: "rim", cx: x, cy: y, rx: r * .55, ry: r, transform: `rotate(${turn} ${x} ${y})` }));
    overlay.append(g);
  }
  overlay.append(el("polyline", { class: "leader", points: scene.leader.join(" ") }));
  if (scene.screen) {
    const [a, b, c] = scene.screen;
    const m = [(b[0] - a[0]) / 100, (b[1] - a[1]) / 100, (c[0] - a[0]) / 100, (c[1] - a[1]) / 100, a[0], a[1]];
    const g = el("g", { class: "screen", transform: `matrix(${m.join(" ")})` });
    g.append(el("rect", { width: 100, height: 100 }));
    for (const [word, d] of Object.entries(ICONS)) g.append(el("path", { d, "data-word": word }));
    overlay.append(g);
  }
}

// ---- the card ----

let limits = { stop: 300, range: 1200 };
const setText = (e, text) => { if (e.textContent !== text) e.textContent = text; };

function drawMeter(id, mm) {
  const m = $(id);
  m.classList.toggle("missing", mm === null);
  m.classList.toggle("near", mm !== null && mm < limits.stop);
  setText(m.querySelector(".value"), mm === null ? "no reading" : `${mm} mm`);
  m.querySelector("i").style.width = `${mm === null ? 0 : Math.min(mm / limits.range, 1) * 100}%`;
}

function draw(step) {
  const s = readState(step), show = $("show");
  show.dataset.tone = s.word.toLowerCase();
  show.dataset.scene = step.scene ?? "clear";
  show.classList.toggle("silent", !s.answered);
  show.classList.toggle("no-laser", s.laser === null);
  show.classList.toggle("no-sound", s.sound === null);
  setText($("word"), s.word);
  setText($("cause"), s.cause);
  drawMeter("laser", s.laser);
  drawMeter("sound", s.sound);
  for (const li of $("chain").children) {
    const tag = s.tags[li.dataset.node];
    li.classList.toggle("lost", Boolean(tag));
    li.classList.toggle("decides", li.dataset.node === "qnx" && s.answered);
    li.querySelector("em")?.remove();
    if (tag) li.append(Object.assign(document.createElement("em"), { textContent: tag }));
  }
  return s;
}

// ---- the replay ----

let run, at = { c: 0, s: 0 }, timer = 0, playing = false;
const steps = () => run.cases[at.c].steps;
const isLast = () => at.c === run.cases.length - 1 && at.s === steps().length - 1;

function render(say = true) {
  const c = run.cases[at.c], step = steps()[at.s], s = draw(step), b = buttonAt(step, steps()[at.s + 1]);
  setText($("press"), b.label);
  $("press").setAttribute("aria-disabled", String(!b.ready));
  $("show").classList.toggle("your-turn", b.ready);
  setText($("hint"), b.ready ? "Your turn: you are the driver of this replay." : "This button only moves the replay, not a real car.");
  setText($("count"), `${c.title}, step ${at.s + 1} of ${c.steps.length}`);
  setText($("what"), step.what);
  $("back").disabled = at.c === 0 && at.s === 0;
  $("next").disabled = isLast();
  [...$("cases").children].forEach((e, i) => e.setAttribute("aria-pressed", String(i === at.c)));
  drawLines();
  if (say) $("live").textContent = `${step.what} ${s.word}: ${s.cause}.`;
}

function drawLines() {
  const list = $("lines");
  if (list.dataset.case !== String(at.c)) {
    list.dataset.case = at.c;
    list.replaceChildren(...steps().map((step, i) => {
      const li = document.createElement("li"), b = document.createElement("button");
      b.type = "button";
      const press = step.press ? `driver button: ${step.press} | ` : "";
      b.append(Object.assign(document.createElement("code"), { textContent: press + recordLine(step) }));
      b.addEventListener("click", () => { stop(); go(at.c, i); });
      li.append(b);
      return li;
    }));
  }
  [...list.children].forEach((li, i) => li.firstChild.toggleAttribute("aria-current", i === at.s));
}

function go(c, s) {
  at = { c, s };
  render();
  plan();
}

function forward() {
  if (at.s + 1 < steps().length) go(at.c, at.s + 1);
  else if (!isLast()) go(at.c + 1, 0);
}

function backward() {
  if (at.s > 0) go(at.c, at.s - 1);
  else if (at.c > 0) go(at.c - 1, run.cases[at.c - 1].steps.length - 1);
}

// While it plays, the next step comes by itself, unless it is a press: a person has to do that one.
function plan() {
  clearTimeout(timer);
  if (isLast()) playing = false;
  const waits = Boolean(steps()[at.s + 1]?.press);
  if (playing && !waits) timer = setTimeout(forward, STEP_PAUSE);
  $("play").classList.toggle("on", playing);
  setText($("play-label"), playing ? "Pause" : isLast() ? "Play again" : "Play");
}

function stop() { playing = false; plan(); }

function startReplay() {
  limits = { stop: run.stop_mm, range: run.range_mm };
  $("show").style.setProperty("--limit", `${run.stop_mm / run.range_mm * 100}%`);
  setText($("source"), run.source.label);
  $("cases").append(...run.cases.map((c, i) => {
    const b = Object.assign(document.createElement("button"), { type: "button", textContent: c.title });
    b.addEventListener("click", () => go(i, 0));
    return b;
  }));
  $("record-section").hidden = false;
  $("back").addEventListener("click", () => { stop(); backward(); });
  $("next").addEventListener("click", () => { stop(); forward(); });
  $("play").addEventListener("click", () => {
    if (playing) return stop();
    playing = true;
    if (isLast()) return go(0, 0);
    if (steps()[at.s + 1]?.press) $("press").focus();
    else if (at.s + 1 === steps().length || at.s > 0) return forward();
    plan();
  });
  $("press").addEventListener("click", () => {
    const b = buttonAt(steps()[at.s], steps()[at.s + 1]);
    if (b.ready) return forward();
    setText($("hint"), b.why);
    $("live").textContent = b.why;
  });
  $("show").addEventListener("keydown", (e) => {
    if (e.altKey || e.ctrlKey || e.metaKey) return;
    if (e.key === "ArrowRight") stop(), forward();
    else if (e.key === "ArrowLeft") stop(), backward();
  });
  playing = !calm.matches;
  calm.addEventListener("change", () => { if (calm.matches) stop(); });
  render(false);
  plan();
}

// ---- live, on the computer that runs QNX ----

async function watch() {
  $("show").classList.add("live");
  $("press").setAttribute("aria-disabled", "true");
  setText($("press"), "Use the button on the car");
  setText($("hint"), "This page only watches. It sends nothing to the car.");
  setText($("count"), "Live from QNX");
  let before = "";
  for (;;) {
    let step = { decision: null, lost: ["qnx"] };
    let note = "The page gets no answer from the server on this computer.";
    try {
      const answer = await getJson("live.json", { signal: AbortSignal.timeout(1000) });  // an old AUTO must not stay
      step = answer.step;
      note = answer.note;
      setText($("source"), answer.label);
    } catch { setText($("source"), "Live: no connection"); }
    const s = draw(step);
    setText($("what"), note);
    if (before !== s.word + s.cause) $("live").textContent = `${s.word}: ${s.cause}.`;
    before = s.word + s.cause;
    await new Promise((r) => setTimeout(r, 500));
  }
}

buildScene(await getJson("data/scene.json"));
if (live) watch();
else {
  run = await getJson("data/run.json");
  startReplay();
}
