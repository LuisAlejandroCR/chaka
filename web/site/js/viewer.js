// viewer.js: the viewer. It draws the state and moves the replay, event by event; at every press of the driver button it gives
// the person time to be the driver, because that is the rule it tells, and then goes on. Or the person drives: then drive.js has the car. With ?mode=live, on the computer that runs QNX, it reads live_server.py instead, and only
// reads; anywhere else it opens the card of connect.js, which leads to that server, to the car of the author, or to the recorded run, data/real-run.json. Live
// shows no scene: it is the small screen of the box in big (screen.js), its two distances, the wheels and the age of the data, with a LIVE that is red only
// for a real source (onAir of connect.js) and says SIMULATED for a made-up one. The parts of the path that can fail are
// buttons of the replay, as the cards are. What each state says is in state.js, the picture in scene.js, and the drawer with the record and its two files in panel.js.
import { LOCAL, askLocal, createCard, onAir } from "./connect.js";
import { SILENT, createDesk } from "./desk.js";
import { addEvents, isOther, newRecording, toRun } from "./data.js";
import { createPanel } from "./panel.js";
import { buildScene, el } from "./scene.js";
import { createScreen } from "./screen.js";
import { allSteps, buttonAt, readState } from "./state.js";

const $ = (id) => document.getElementById(id);
const BREAKS = { can: "can", bridge: "wifi", qnx: "qnx" };  // the case where each part of the path fails
// The reading pace of the page, nothing measured: a step, a press that the person can do first, and the clear road that opens
// a case, which is short because it looks the same in all of them.
const STEP_PAUSE = 4200, PRESS_PAUSE = 8000, OPENING = 600, OFFER = 3000;
const calm = matchMedia("(prefers-reduced-motion: reduce)");
const params = new URLSearchParams(location.search);
// On a phone the Demo runs inside a frame of this same page (turn). own: this is that frame, so its links and its address are of the page.
const own = (() => { try { return parent !== window && parent.document.documentElement.classList.contains("turns"); } catch { return false; } })();
if (own) document.head.append(Object.assign(document.createElement("base"), { target: "_top" }));
let entered = false;  // through the card
const mode = params.get("mode") === "live" ? "live" : "demo";
const atHome = ["localhost", "127.0.0.1"].includes(location.hostname);  // served by live_server.py

const getJson = async (path, options) => {
  const r = await fetch(path, { cache: "no-cache", ...options });
  if (!r.ok) throw new Error(`${path}: ${r.status}`);
  return r.json();
};

// ---- the card ----

let panel, drawScene, reel, box = null, limits = { stop: 300, range: 1200 };
const setText = (e, text) => { if (e.textContent !== text) e.textContent = text; };

function drawMeter(id, mm) {
  const m = $(id);
  m.classList.toggle("missing", mm === null);
  m.classList.toggle("near", mm !== null && mm < limits.stop);
  setText(m.querySelector(".value"), mm === null ? "no reading" : `${mm} mm`);
  m.querySelector("i").style.width = `${mm === null ? 0 : Math.min(mm / limits.range, 1) * 100}%`;
}

function draw(step, pace) {
  const s = readState(step);
  $("show").dataset.tone = s.tone;
  if (box) box.show(s);
  else drawScene(s, step.scene ?? "clear", pace);
  setText($("word"), s.word);
  setText($("cause"), s.cause);
  const more = s.left !== null ? `${s.left} s to take over` : s.still ? `Still there: ${s.still[0].toLowerCase()}${s.still.slice(1)}` : "";
  setText($("more"), more);
  $("more").hidden = !more;
  $("show").classList.toggle("raised", s.raised);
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

let run, all, at = 0, timer = 0, playing = false, opening = false;  // opening: it came to the start of a case, and not with the page
const isLast = () => at === all.length - 1;

function render(say = true) {
  const { c, s: place, step } = all[at], { title, steps } = run.cases[c], s = draw(step), b = buttonAt(step, steps[place + 1]);
  setText($("press"), b.label);
  $("press").setAttribute("aria-disabled", String(!b.ready));
  $("show").classList.toggle("your-turn", b.ready);
  setText($("hint"), b.ready ? "Your turn: you are the driver of this replay." : "");
  setText($("count"), `${title}, step ${place + 1} of ${steps.length}`);
  $("segments").replaceChildren(...steps.map((_, i) => {
    const e = document.createElement("i");
    e.className = i < place ? "past" : i === place ? "here" : "";
    return e;
  }));
  setText($("what"), step.what);
  panel.now(step, run.source.label);
  panel.mark(at);
  $("back").disabled = at === 0;
  $("next").disabled = isLast();
  [...$("cases").children].forEach((e, i) => e.setAttribute("aria-pressed", String(i === c)));
  if (say) $("live").textContent = `${step.what} ${s.word}: ${s.cause}.`;
}

/** The amber film comes with the case that has it, so that it is there when its step comes. */
const announce = () => { if (run.cases[all[at].c].steps.some((s) => s.decision === "TAKEOVER")) reel.want(["takeover"]); };

function go(to) {
  if (!all[to]) return;
  at = to;
  announce();
  opening = all[to].s === 0;
  try { (own ? parent : window).history.replaceState(null, "", `?mode=${mode}&step=${at + 1}`); } catch {}  // Safari refuses many in a row: the replay goes on
  render();
  plan();
}

// While it plays, the next step comes by itself.
function plan() {
  clearTimeout(timer);
  if (isLast()) playing = false;
  if (playing) timer = setTimeout(go, opening ? OPENING : all[at + 1].step.press ? PRESS_PAUSE : STEP_PAUSE, at + 1);
  $("play").classList.toggle("on", playing);
  setText($("play-label"), playing ? "Pause" : isLast() ? "Play again" : "Play");
}

function stop() { playing = false; plan(); }

/** Plays the case i from its clear road, where the person can see it: on a phone the picture and the card are above the buttons. */
function play(i) {
  playing = true;
  go(all.findIndex((e) => e.c === i));
  if ($("what").getBoundingClientRect().top < 0 || $("word").getBoundingClientRect().bottom > innerHeight) $("show").scrollIntoView({ behavior: calm.matches ? "auto" : "smooth" });
}

async function startReplay(file, asked = false) {
  run = await getJson(file);
  all = allSteps(run);
  at = Math.min(Math.max(parseInt(params.get("step")) || 1, 1), all.length) - 1;
  limits = { stop: run.stop_mm, range: run.range_mm };
  $("show").style.setProperty("--limit", `${run.stop_mm / run.range_mm * 100}%`);
  setText($("source"), run.source.label);
  $("cases").append(...run.cases.map((c, i) => {
    const b = Object.assign(document.createElement("button"), { type: "button" });
    const icon = el("svg", { viewBox: "0 0 24 24", "aria-hidden": "true" });
    icon.append(el("use", { href: `#i-${c.id}` }));
    b.append(icon, c.title);
    b.dataset.tone = c.steps.map((s) => readState(s).tone).find((t) => t !== "auto");
    b.addEventListener("click", () => play(i));
    return b;
  }));
  for (const li of $("chain").children) {
    const i = run.cases.findIndex((c) => c.id === BREAKS[li.dataset.node]);
    if (i < 0) continue;  // the car is not a link: it is who waits for the answer
    const b = Object.assign(document.createElement("button"), { type: "button" });
    b.setAttribute("aria-label", `${li.textContent}: play ${run.cases[i].title}`);
    b.append(...li.childNodes);
    b.addEventListener("click", () => (hands ? smash(run.cases[i].id) : play(i)));
    li.append(b);
    $("break").hidden = false;
  }
  const move = (by) => { stop(); go(at + by); };
  $("back").addEventListener("click", () => move(-1));
  $("next").addEventListener("click", () => move(1));
  $("play").addEventListener("click", () => {
    if (playing) return stop();
    playing = true;
    go(isLast() ? 0 : at + 1);
  });
  $("press").addEventListener("click", () => {
    if (hands) return ask();
    const b = buttonAt(all[at].step, all[at + 1]?.step);
    if (b.ready) return go(at + 1);
    setText($("hint"), b.why);
    $("live").textContent = b.why;
  });
  $("show").addEventListener("keydown", (e) => {
    if (hands || e.altKey || e.ctrlKey || e.metaKey) return;
    if (e.key === "ArrowRight") move(1);
    else if (e.key === "ArrowLeft") move(-1);
  });
  // While somebody drives the keys are of the whole page: a button that the mouse left with the focus would take Enter from the give button.
  $("show").addEventListener("pointerup", () => { if (hands) document.activeElement?.closest?.("#show button")?.blur(); });
  panel = createPanel($("drawer"), $("record"), (to) => { stop(); go(to); });
  panel.record(run);
  playing = asked || !calm.matches && !params.has("step");
  calm.addEventListener("change", () => { if (calm.matches) stop(); });
  render(false);
  announce();
  plan();
  $("show").hidden = false;
  $("leave").addEventListener("click", leaveWheel);
  if (mode !== "demo") return void ($("drive").hidden = true);  // nobody drives a run that already happened
  $("drive").addEventListener("click", () => takeWheel());
  if (!params.has("step") && !location.hash.startsWith("#story")) takeWheel(false);  // the Demo opens with the controls: it is for driving
}

// ---- somebody drives: the game screen. The scene fills it, the control floats in its two bottom corners, and a short bar under
// it breaks things while the car goes on (game.css) ----

let hands = null, smash = () => {}, ask = () => {}, copy = null, clears = false;
const MAIN = ["obstacle", "laser", "qnx"];  // in the bar; the others in its list, and the path breaks three of them too

/** The button under the word says what it does now: take away what is in the way, which nothing else can do while it is there (STOP, and
 *  the DRIVER that follows when a person stopped in front of it), or take the car, or give it back. */
function asks(s, line, pace) {
  clears = line.scene === "block" || !!hands?.isBroken("obstacle");  // the scene is of the last fault, and the obstacle may be older
  const what = clears ? "Clear obstacle" : { AUTO: "Take control", DRIVER: "Return to auto" }[s.word] ?? "";
  setText($("press"), what);
  $("press").parentElement.hidden = !what;
  $("press").nextElementSibling.style.visibility = clears ? "hidden" : "";  // Enter is the button of the car, which clears nothing
  // While the car rolls, or a fault is there, nobody gives it back: the press would say nothing. The hint says why.
  $("press").setAttribute("aria-disabled", String(!clears && s.word === "DRIVER" && (s.fault || typeof pace === "number" && pace !== 0)));
}

/** The bar: Story, the faults that are tried most, and a list with the rest. */
function bar(breaks) {
  const make = (id, { title }) => {
    const b = Object.assign(document.createElement("button"), { type: "button" }), icon = el("svg", { viewBox: "0 0 24 24", "aria-hidden": "true" });
    icon.append(el("use", { href: `#i-${id}` }));
    b.append(icon, title);
    b.dataset.id = id;
    b.addEventListener("click", () => { smash(id); more(false); });
    return b;
  };
  const rest = Object.entries(breaks).filter(([id]) => !MAIN.includes(id));
  const open = Object.assign(document.createElement("button"), { type: "button", id: "more-faults", className: "more-faults" });
  open.append(`+${rest.length} faults`);
  open.setAttribute("aria-expanded", "false");
  open.setAttribute("aria-controls", "faults");
  const list = Object.assign(document.createElement("div"), { id: "faults", className: "faults", hidden: true });
  list.setAttribute("role", "group");
  list.setAttribute("aria-label", "More faults");
  list.append(...rest.map(([id, b]) => make(id, b)));
  const more = (on = list.hidden) => { list.hidden = !on; open.setAttribute("aria-expanded", String(on)); };
  open.addEventListener("click", () => more());
  addEventListener("pointerdown", (e) => { if (!list.hidden && !e.target.closest?.(".others")) more(false); });
  addEventListener("keydown", (e) => { if (e.key === "Escape" && !list.hidden) { more(false); open.focus(); } });
  const wrap = Object.assign(document.createElement("div"), { className: "others" });
  wrap.append(open, list);
  $("breaks").append(...MAIN.map((id) => make(id, breaks[id])), wrap);
}

/** As many of the three faults in the bar as fit between the two corners, QNX lost first out and then Obstacle: the others are in its
 *  list. The path at the top breaks QNX too. */
function fitBar() {
  const bar = $("breaks"), list = $("faults"), others = bar.querySelector(".others"), game = $("wheel").querySelector(".rc-screen");
  if (!hands || !list || !game) return;
  for (const id of MAIN) bar.insertBefore(bar.querySelector(`[data-id="${id}"]`) ?? list.querySelector(`[data-id="${id}"]`), others);
  const show = $("show"), corner = (s) => game.querySelector(s).getBoundingClientRect();
  const room = show.clientHeight > show.clientWidth ? show.clientWidth - 24 : corner(".rc-centre").left - corner(".rc-left").right - 56;
  for (const id of ["qnx", "obstacle"]) if (bar.getBoundingClientRect().width > room) list.prepend(bar.querySelector(`[data-id="${id}"]`));
  setText($("more-faults"), `+${list.children.length} faults`);
}
new ResizeObserver(() => fitBar()).observe($("show"));

/** @param pressed by the person, so the keyboard goes to the control; the keys work without it too. */
async function takeWheel(pressed = true) {
  stop();
  $("drive").disabled = true;
  reel.want(["driver", "takeover", "back"]);
  try {
    const { BREAKS, startDriving } = await import("./drive.js");
    const { toRun } = await import("./data.js");
    const mark = (id) => $("breaks").querySelector(`[data-id="${id}"]`)?.setAttribute("aria-pressed", String(hands.isBroken(id)));
    if ($("breaks").children.length === 1) bar(BREAKS);
    smash = (id) => { hands.toggle(id); mark(id); };
    $("wheel").hidden = $("breaks").hidden = false;
    $("show").classList.add("driving");
    $("show").classList.remove("your-turn");
    try { (own ? parent : window).history.replaceState(null, "", `?mode=${mode}`); } catch {}  // the Demo opens with the game
    let word = "";
    hands = await startDriving($("wheel"), reel, {
      told(line, pace, isNew) {
        if (!isNew) return void (typeof pace === "number" && reel.drive(readState(line).tone, pace));
        const s = draw(line, pace);
        asks(s, line, pace);
        panel.now(line, run.source.label);
        if (word !== `${s.word}: ${s.cause}.`) $("live").textContent = word = `${s.word}: ${s.cause}.`;
      },
      recorded: (recording) => panel.record(toRun(recording), false),
      mended: mark,
    });
    for (const id of Object.keys(BREAKS)) mark(id);
    fitBar();
    document.fonts?.ready.then(fitBar);
    // What the control says to do next goes under the button, where it is read.
    const cause = $("wheel").querySelector(".rc-cause"), say = () => { setText($("hint"), cause.textContent); setText($("what"), cause.textContent); };
    copy = new MutationObserver(say);
    copy.observe(cause, { childList: true, characterData: true, subtree: true });
    say();
    // The button is the one of the car where that one gives or takes it; in STOP it takes away what is in the way.
    ask = () => {
      if ($("press").getAttribute("aria-disabled") === "true") return;
      if (clears) return smash("obstacle");
      $("wheel").querySelector(".rc-give").click();
    };
    if (pressed) $("wheel").querySelector("[role=slider]")?.focus({ preventScroll: true });
    if (pressed) scrollTo({ top: 0, behavior: "instant" });  // the picture, the control and the buttons fit together
  } catch (e) {
    leaveWheel();
    $("live").textContent = "This browser cannot run the car of the demo.";
    setText($("what"), "This browser cannot run the car of the demo. The replay still works.");
  }
  $("drive").disabled = false;
}

function leaveWheel() {
  hands?.end();
  hands = null;
  copy?.disconnect();
  copy = null;
  $("wheel").hidden = $("breaks").hidden = true;
  $("show").classList.remove("driving");
  $("press").parentElement.hidden = false;
  panel.record(run);
  render(false);
  try { (own ? parent : window).history.replaceState(null, "", `?mode=${mode}#story`); } catch {}  // a reload opens the story again
  $("drive").focus({ preventScroll: true });
}

/** Shows the view. From the card, the keyboard goes on from here, because the button that was pressed is not there any more. */
function arrive() {
  $("show").hidden = false;
  if (!entered) return;
  $("show").tabIndex = -1;
  $("show").focus({ preventScroll: true });
}

// ---- on a phone the Demo is always drawn lying down: there is no upright way to drive it ----

const WIDE = 667;        // px: the smallest phone lying down that the layout is made for, an iPhone SE. A smaller one gets it scaled
const NOTE_MS = 2000;    // of the notice, each time the phone stands upright
// A phone: a finger is the pointer, and its screen is too narrow for the stage while it stands. Not a tablet, and not a narrow window.
const isPhone = () => matchMedia("(pointer: coarse)").matches && Math.min(screen.width, screen.height) < 660;

/** The page becomes a frame of itself, as big as the screen lying down. While the phone stands upright, the frame is drawn turned a
 *  quarter to the right, so that whoever turns the phone by hand sees it straight, also with the rotation of the screen locked: a
 *  notice that waited for the screen to turn would leave those people outside. When the screen turns by itself, the frame only
 *  stops being turned, and the car goes on. Inside, the page is the one of a phone lying down: its layout, its touches and its
 *  scrolling are the browser's own, so nothing there knows that it is turned. */
function turn() {
  document.documentElement.classList.add("turns");
  const holder = Object.assign(document.createElement("div"), { className: "turn" });
  const frame = Object.assign(document.createElement("iframe"), { src: location.href, title: "The Demo, lying down" });
  const note = Object.assign(document.createElement("p"), { innerHTML: '<svg viewBox="0 0 96 96" aria-hidden="true"><rect x="31" y="14" width="34" height="68" rx="8"/><path d="M43 21h10"/></svg><b>Turn your phone</b>' });
  note.setAttribute("role", "status");
  holder.append(frame, note);
  document.body.append(holder);
  let upright = false, timer = 0, k = 1;
  // Drawn smaller than it is, the frame gets its buttons taller by as much, so that a finger still has 44 px of the glass (viewer.css).
  const tap = () => {
    const page = frame.contentDocument?.documentElement;
    page?.classList.toggle("scaled", k < 1);
    page?.style.setProperty("--tap", `${44 / k}px`);
  };
  frame.addEventListener("load", tap);
  const fit = () => {
    const pad = getComputedStyle(holder), w = holder.clientWidth - parseFloat(pad.paddingLeft) - parseFloat(pad.paddingRight);
    const h = holder.clientHeight - parseFloat(pad.paddingTop) - parseFloat(pad.paddingBottom), stands = h > w;
    const long = Math.max(w, h), short = Math.min(w, h);
    k = Math.min(1, long / WIDE);
    tap();
    Object.assign(frame.style, { width: `${long / k}px`, height: `${short / k}px`,
      transform: stands ? `translateX(${w}px) rotate(90deg) scale(${k})` : k < 1 ? `scale(${k})` : "" });
    if (stands && !upright) {
      note.classList.add("on");
      clearTimeout(timer);
      timer = setTimeout(() => note.classList.remove("on"), NOTE_MS);
    } else if (!stands) note.classList.remove("on");
    upright = stands;
  };
  new ResizeObserver(fit).observe(holder);
  fit();
}

// ---- live: the box in big ----

const FRESH = 2000;  // ms: an answer older than this is not called live any more

/** The small screen of the box at the size of the stage, in the place of the scene, with what the box does not say in words. */
function buildBox() {
  const view = Object.assign(document.createElement("div"), { className: "boxview", id: "box" });
  const air = Object.assign(document.createElement("p"), { className: "onair", id: "onair" });
  air.append(document.createElement("i"), Object.assign(document.createElement("b"), { textContent: "LIVE" }), " ", Object.assign(document.createElement("span"), { id: "age" }));
  const canvas = Object.assign(document.createElement("canvas"), { className: "device big", width: 640, height: 480 });
  canvas.setAttribute("role", "img");
  const wheels = Object.assign(document.createElement("p"), { className: "wheels", id: "wheels" });
  view.append(air, canvas, wheels);
  document.querySelector(".stage").prepend(view);
  const screen = createScreen(canvas, { still: calm.matches, sharp: true });
  calm.addEventListener("change", () => screen.setStill(calm.matches));
  return {
    show(s) {
      screen.show(s);
      canvas.setAttribute("aria-label", `The screen of the box: ${s.word}, ${s.cause}`);
      setText(wheels, s.drives ? "Wheels turning" : s.word === "STOP" ? "Wheels stopped" : s.answered && s.word === "DRIVER" ? "Wheels: in the hands of the driver" : "Wheels: no word from QNX");
    },
    /** @param age ms since the last answer, or null before the first one. @param said what onAir() says of it: red only for a real
     *  source that is fresh, and SIMULATED in its place for a made-up one. */
    age(age, said) {
      air.classList.toggle("fresh", said === "live" && age !== null && age < FRESH);
      setText(air.querySelector("b"), said === "simulated" ? "SIMULATED" : "LIVE");
      setText(air.querySelector("span"), age === null ? "no data yet" : `${(age / 1000).toFixed(1)} s ago`);
    },
  };
}

// ---- live, on the computer that runs QNX ----

/** @param silent what to say when nothing answers. */
async function watch(ask, silent = "The page gets no answer from the server on this computer.") {
  $("show").classList.add("live");
  box ??= buildBox();
  $("press").setAttribute("aria-disabled", "true");
  setText($("press"), "Use the button on the car");
  setText($("hint"), "This page only watches. It sends nothing to the car.");
  let before = "", decided = false, lost = 0, got = null, said = "", recording = newRecording();
  panel = createPanel($("drawer"), $("record"));
  panel.record(toRun(recording));
  for (;;) {
    let step = { decision: null, lost: ["qnx"], gone: true };  // nothing reached the page: state.js says so, and not that QNX stopped
    let note = silent, label = "Live: no connection", state = "gone";
    if (said === "live") said = "";  // no answer is never red; a made-up source keeps its name
    try {
      let answer = await ask(`?after=${recording.last}`, 1000);  // an old AUTO must not stay
      if (isOther(recording, answer)) answer = await ask("?after=0", 1000);
      step = answer.step;
      got = performance.now();
      ({ note, label, state } = answer);
      said = onAir(answer);
      recording = addEvents(recording, answer);
      if (answer.events.length) panel.record(toRun(recording));
    } catch {}  // what it already recorded stays, and can be downloaded
    decided ||= readState(step).answered;
    step = { ...step, waiting: !decided };
    const s = draw(step);
    box.age(got === null ? null : performance.now() - got, said);
    setText($("source"), label);
    setText($("count"), label);
    panel.now(step, label, state);
    setText($("what"), note);
    if (before !== s.word + s.cause) $("live").textContent = `${s.word}: ${s.cause}.`;
    before = s.word + s.cause;
    lost = state === "live" ? 0 : lost || performance.now();  // when it stopped: then the recorded run is there too
    $("offer").hidden = !lost || performance.now() - lost < OFFER;
    if ($("show").hidden) arrive();
    await new Promise((r) => setTimeout(r, 500));
  }
}

if (mode === "live") {
  $("show").hidden = true;  // until there is something to show: what the HTML carries is the demo
  $("demo-link").removeAttribute("aria-current");
  $("live-link").setAttribute("aria-current", "page");
}
addEventListener("popstate", () => location.reload());  // Back and Forward between the card and what it opened
({ show: drawScene, reel } = buildScene($("frame"), await getJson("data/scene.json")));
const REAL = "data/real-run.json";
if (mode === "demo" && !own && window === top && isPhone()) turn();
else if (mode === "demo") startReplay("data/run.json");
else if (params.has("step") || location.hash === "#run") startReplay(REAL);
else if (atHome && await fetch("live.json?after=0").then((r) => r.status !== 404, () => true)) watch((query, wait) => getJson(`live.json${query}`, { signal: AbortSignal.timeout(wait) }));
else {
  const desk = createDesk(), leave = (to) => {  // "back" comes back to the card, and "forward" to what it opened
    $("connect").hidden = entered = true;
    history.pushState(null, "", `?mode=live${to}`);
  };
  createCard($("connect"), {
    desk: desk.reach,
    live() { leave(""); watch(desk.ask, SILENT); },
    own() { leave(""); watch(askLocal); },
    async recorded() {
      await getJson(REAL);  // without it there is nothing to open, and the card says so
      leave("#run");
      $("notice").hidden = false;
      startReplay(REAL, true).then(arrive);
    },
  });
}
