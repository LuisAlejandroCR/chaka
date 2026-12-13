// remote_page.js: the connection of the page the car serves: what the control (web/site/js/remote.js) says goes to the car, and
// what the car answers goes to the control. Every rule is in the car (manual_drive.cpp); the messages are in remote_link.h.
// firmware/join_remote_page.py puts it, with the control and its look, in remote.html.
import { createRemote } from "../../../web/site/js/remote.js";

const SEND_MS = 50, WATCH_MS = 1000, RETRY_MS = 500, SILENCE_MS = 2000;
let car = null, mine = false;  // what the car said last, and whether this phone drives
let ws = null, heardAt = 0, openedAt = 0, sentAt = 0, sent = {};
const portrait = matchMedia("(orientation: portrait)");
const active = () => !document.hidden && !portrait.matches;
const live = () => ws && ws.readyState === 1;
const say = (text) => { if (live()) ws.send(text); };

const remote = createRemote(document.getElementById("remote"), {
  keys: document,
  // A thumb that arrives or leaves is told at once: the brake does not wait for the next message.
  onHands: (h) => { if (h.brake !== sent.brake || h.touched !== sent.touched) controls(); },
  onGear: (letter) => say("g " + letter),
  onButton: () => { controls(); say("b"); },  // first, that nothing is pressed any more: it would take the car again
});

function controls() {
  if (!live() || ws.bufferedAmount > 100) return;  // a network that is behind must not get a queue of old orders
  const h = sent = remote.hands;
  // "k" counts the obstacles that stopped the car: what was sent before this phone knew of one moves nothing forward.
  say(`c ${h.throttle} ${h.steering} ${+h.brake} ${+h.touched} ${h.level} ${car ? car.k : 0}`);
  sentAt = Date.now();
}

function draw() {
  remote.show(car ? {
    link: mine ? "connected" : "watching", state: car.s, why: car.w, stillWrong: car.f, secondsLeft: car.t, raised: !!car.r,
    gear: car.g, moving: !!car.m, givesBack: !!car.b, upright: portrait.matches,
  } : { link: "offline", upright: portrait.matches });
}

function connect() {
  if (ws || !active()) return;
  const s = ws = new WebSocket(`ws://${location.hostname}:${location.port || 81}/ws`);
  openedAt = heardAt = Date.now();
  s.onmessage = (e) => {
    if (s !== ws) return;
    heardAt = Date.now();
    mine = e.data[0] === "1";
    car = JSON.parse(e.data.slice(1));
    draw();
  };
  s.onclose = s.onerror = () => { if (s === ws) drop(); };
}
function drop() {
  const s = ws;
  ws = car = null;
  mine = false;
  if (s) s.close();
  draw();  // it also lets go of everything
}
// Hidden, locked or turned: the car hears goodbye and stops. If even that does not arrive, the silence stops it.
function leave() { remote.letGo(); say("x"); drop(); }
function look() { if (active()) connect(); else leave(); draw(); }

setInterval(() => {
  const now = Date.now();
  if (!active()) return;
  if (!ws) { if (now - openedAt > RETRY_MS) connect(); }
  else if (now - heardAt > SILENCE_MS) drop();                 // connected, or so it says, and nothing comes
  else if (mine || !car || now - sentAt > WATCH_MS) controls();  // the one who watches only asks for the place now and then
}, SEND_MS);
addEventListener("orientationchange", () => { leave(); openedAt = Date.now(); });
portrait.addEventListener("change", look);
document.addEventListener("visibilitychange", look);
addEventListener("pagehide", leave);
look();
