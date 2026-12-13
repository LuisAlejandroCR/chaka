// landing.js: draws the fault of the glass on the first screen and runs the player of the second one with its three buttons.
// Without it the page still reads whole. What each state says is in state.js, the picture in scene.js, the loop in player.js.
import { createPlayer, drawn, filmed } from "./player.js";
import { buildScene } from "./scene.js";
import { readState, recordLine } from "./state.js";

const $ = (id) => document.getElementById(id);
const calm = matchMedia("(prefers-reduced-motion: reduce)");

function openLimits() { if (location.hash === "#honesty") $("honesty").open = true; }
openLimits();
addEventListener("hashchange", openLimits);
document.querySelector('a[href="#honesty"]').addEventListener("click", () => { $("honesty").open = true; });

const getJson = async (path) => (await fetch(path, { cache: "no-cache" })).json();
const [scene, run, hardware] = await Promise.all(["data/scene.json", "data/run.json", "data/hardware.json"].map(getJson));
const states = Object.entries(hardware.states).map(([name, { case: id, step, start, end }]) => {
  const { steps } = run.cases.find((c) => c.id === id);
  return { name, start, end, before: steps[0], event: steps[step - 1] };
});

// ---- the first screen ----

const fault = states.find((s) => s.name === "driver").event, said = readState(fault);
// The rest of the line to the card is the border of .path: here the card is a small pill.
buildScene($("photo").querySelector(".frame"), { ...scene, leader: scene.leader.slice(0, 2) })(said, fault.scene);
$("photo").dataset.tone = said.tone;
$("word").textContent = said.word;
$("cause").textContent = said.cause;

// ---- the player ----

const drawScene = buildScene($("player").querySelector(".frame"), scene);
const say = (step) => {
  $("player").dataset.tone = readState(step).tone;
  $("said").textContent = recordLine(step).split(" \u00b7 ").map((part) => part.replaceAll(" ", "\u00a0")).join(" \u00b7 ");  // a reading is never cut in two
};
const buttons = [...$("rules").querySelectorAll(".state")].map((text) => {
  const b = Object.assign(document.createElement("button"), { type: "button", className: "state" });
  Object.assign(b.dataset, text.dataset);
  b.append(...text.childNodes);
  text.replaceWith(b);
  return b;
});
const player = createPlayer(drawn((step) => { drawScene(readState(step), step.scene); say(step); }), states, {
  playing: !calm.matches,
  changed(state, playing) {
    for (const b of buttons) b.setAttribute("aria-pressed", String(b.dataset.state === state.name));
    $("play").classList.toggle("on", playing);
    $("play").setAttribute("aria-label", playing ? "Pause" : "Play");
  },
});
for (const b of buttons) b.addEventListener("click", () => {
  const i = states.findIndex((s) => s.name === b.dataset.state), { word, cause } = readState(states[i].event);
  player.pick(i, !calm.matches);
  $("picked").textContent = `${word}: ${cause}.`;
});
$("play").hidden = false;
$("play").addEventListener("click", player.toggle);
player.go();
new IntersectionObserver(([e]) => player.see(e.isIntersecting), { threshold: .3 }).observe($("player"));

// The film takes the place of the scene only when it is there: the label never says more than what is on screen. It is read
// whole first, because a browser cannot jump inside a film if the server does not send it in parts.
const film = hardware.video && await fetch(hardware.video);
if (film?.ok) {
  const video = Object.assign(document.createElement("video"), { muted: true, loop: true, playsInline: true, src: URL.createObjectURL(await film.blob()) });
  video.addEventListener("loadedmetadata", () => {
    const whole = Math.round(video.duration);
    $("tag").textContent = `${hardware.label} \u00b7 ${Math.floor(whole / 60)}:${String(whole % 60).padStart(2, "0")}`;
    $("player").querySelector(".picture").replaceChildren(video);
    player.use(filmed(video, say));
  }, { once: true });
}
