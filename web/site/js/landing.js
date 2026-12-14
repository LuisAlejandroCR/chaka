// landing.js: plays the film of the first screen, opens the notes, and runs the player of the second screen with its three
// buttons, or shows the film of the real car there.
// Without it the page still reads whole. What each state says is in state.js, the picture in scene.js, its film in film.js and the
// loop of the states in player.js.
import { createFilm, STORY } from "./film.js";
import { createPlayer, drawn } from "./player.js";
import { buildScene } from "./scene.js";
import { readState, recordLine } from "./state.js";

const $ = (id) => document.getElementById(id);
const calm = matchMedia("(prefers-reduced-motion: reduce)");

// ---- what is real, over the page: its links, and #honesty in the address ----

const notes = $("honesty");
const openNotes = () => { if (!notes.open) { notes.showModal(); $("notes-title").focus(); } };
const atHash = () => { if (location.hash === "#honesty") openNotes(); };
for (const a of document.querySelectorAll('a[href="#honesty"]')) a.addEventListener("click", (e) => { e.preventDefault(); openNotes(); });
$("close").addEventListener("click", () => notes.close());
notes.addEventListener("click", (e) => { if (e.target === notes) notes.close(); });  // outside: .paper covers the rest
notes.addEventListener("close", () => { if (location.hash === "#honesty") history.replaceState(null, "", location.pathname + location.search); });
addEventListener("hashchange", atHash);
atHash();

// ---- the first screen: the story of the states, whose words change with the film. Without it the HTML says AUTO, as the poster ----

const MOMENTS = [  // second, tone, word, cause
  [0, "auto", "AUTO", "Path clear"], [2.5, "stop", "STOP", "Obstacle ahead"], [5.25, "auto", "AUTO", "Path clear"],
  [7, "unsure", "TAKE OVER", "A sensor is missing"], [8.5, "unsure", "TAKE OVER", "Slowing down"], [10, "driver", "DRIVER", "You are driving"],
  [13.8, "auto", "AUTO", "Path clear"],
];
const BEHIND = [9.8, 14.7];  // the camera goes round the car and comes back: the line from the car to the words has nothing to point at
let moment = MOMENTS[0];
function tell(second) {
  $("photo").classList.toggle("behind", second > BEHIND[0] && second < BEHIND[1]);
  const now = MOMENTS.findLast(([from]) => second >= from);
  if (now === moment) return;
  moment = now;
  const [, tone, word, cause] = now;
  $("photo").dataset.tone = $("word").className = tone;
  $("word").textContent = word;
  $("cause").textContent = cause;
}
const hold = $("hold"), drives = createFilm($("film"), { film: STORY, told: tell, changed: () => {
  hold.hidden = !drives.plays;
  if (!drives.plays) tell(0);  // back to the poster
} });
hold.addEventListener("click", () => {
  const on = hold.classList.toggle("on");
  drives.hold(!on);
  hold.setAttribute("aria-label", on ? "Pause the film" : "Play the film");
});

const getJson = async (path) => (await fetch(path, { cache: "no-cache" })).json();
const [scene, run, hardware] = await Promise.all(["data/scene.json", "data/run.json", "data/hardware.json"].map(getJson));
const states = Object.entries(hardware.states).map(([name, { case: id, step }]) => {
  const { steps } = run.cases.find((c) => c.id === id);
  return { name, before: steps[0], event: steps[step - 1] };
});

// ---- the second screen: the film of the real car when there is one, and the player of the three states until then ----

/** The film, or nothing when its file is not there: the label never says more than what is on screen. */
const openFilm = (src) => new Promise((done) => {
  const video = Object.assign(document.createElement("video"), { controls: true, playsInline: true, preload: "metadata", src });
  video.setAttribute("aria-label", "The real car");
  video.addEventListener("loadedmetadata", () => done(video), { once: true });
  video.addEventListener("error", () => done(null), { once: true });
});

function startPlayer() {
  const { show: drawScene } = buildScene($("player").querySelector(".frame"), scene);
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
}

const film = hardware.video && await openFilm(hardware.video);
if (film) {
  $("tag").textContent = "Real hardware";
  $("player").querySelector(".picture").replaceWith(film);
  $("said").parentElement.hidden = true;  // the line of the record goes with the drawing
} else startPlayer();
