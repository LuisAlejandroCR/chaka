// drive.js: somebody drives the car of the Demo, with the control that its author has on a phone (remote.js). It moves the clock of
// car.js, which has the rules, sends it what the hands do 20 times per second, as a phone does, and tells the page each state.
// It decides nothing, and nothing leaves this page. viewer.js draws the card and the picture, and puts it on the screen.
import { BREAKS, createCar, pressOf } from "./car.js";
import { addEvents, newRecording } from "./data.js";
import { createRemote } from "./remote.js";

const SEND_MS = 50, SLOW_MS = 100;  // a page that was held up does not make up for all of it
const WARNING_MS = 10500;           // TAKEOVER_WARN_MS and TAKEOVER_TELL_MS of the guard
const AWAY_MS = 1200;               // in reverse, at the pace of the autopilot, until what was in the way is out of it
// The films only go straight: while the car moves and the wheel is turned, the picture leans and slides to that side, as a road
// seen from a car that turns. It says only which way the hands go: the car of the films does not turn. Not with less motion.
const LEAN_DEG = 4, SLIDE_PCT = 3.5, ZOOM = 1.12, FOLLOW = 0.18, BRISK = 0.5;  // BRISK: from this share of the pace on, the whole lean
const calm = matchMedia("(prefers-reduced-motion: reduce)");
export const SOURCE = { kind: "simulated", label: "Simulated, driven by you" };

const styles = () => document.querySelector("#remote-css") ? Promise.resolve() : new Promise((done, fail) => {
  const link = Object.assign(document.createElement("link"), { id: "remote-css", rel: "stylesheet", href: "remote.css" });
  link.addEventListener("load", done);
  link.addEventListener("error", fail);
  document.head.append(link);
});

/** Puts the control in the box and starts. @param reel the films. @param told called with (line, pace, isNew) while it goes on: the
 *  line of the record of now, and the pace of the film as reel.drive wants it, null for the still picture, or "brake".
 *  @param recorded called with the whole recording when it has another line. @returns toggle(id), isBroken(id) and end(). */
export async function startDriving(box, reel, { told, recorded, mended }) {
  const [bytes] = await Promise.all([fetch("assets/car.wasm").then((r) => { if (!r.ok) throw new Error(r.status); return r.arrayBuffer(); }), styles()]);
  const car = await createCar(bytes);
  let recording = newRecording(), was = null, said = "", drawn = "";  // the last line, what it said without its readings, and all that is on screen
  let last = 0, owed = 0, warned = 0, clock = 0, away = 0, ending = false, request = 0, press = "", asked;  // asked: what the last frame of the car asked for
  const frame = document.getElementById("frame");
  let lean = 0;  // -1 all the way left .. 1 all the way right, where the picture goes now

  /** Follows the wheel and the speed a little each frame, so the picture never jumps. */
  function leanTo() {
    if (!frame) return;
    const { speed } = car.view(), wanted = calm.matches ? 0 : (remote.hands.steering / 100) * Math.min(1, Math.abs(speed) / BRISK);
    lean += (wanted - lean) * FOLLOW;
    if (Math.abs(lean) < 0.002 && !wanted) lean = 0;
    frame.style.transform = lean ? `scale(${ZOOM}) translateX(${(-lean * SLIDE_PCT).toFixed(2)}%) rotate(${(lean * LEAN_DEG).toFixed(2)}deg)` : "";
  }

  function record(step) {
    const n = recording.last + 1;
    recording = addEvents(recording, { date: "Simulated", last: n, events: [{ n, source: SOURCE, step }] });
    recorded(recording);
  }

  const remote = createRemote(box, {
    keys: document,
    wasd: true, steps: true, enter: true,  // the keys of a game: the car of the author keeps its own
    onHands: (hands) => {
      const { decision } = car.line(), { giving } = car.view().phone;
      car.hands(hands);
      car.run(1);
      if (((giving && !car.view().phone.giving) || ["AUTO", "STOP", "TAKEOVER"].includes(decision)) && car.line().decision === "DRIVER" && hands.touched) press = "take";
      draw();
    },
    // A mouse cannot hold the brake and touch a letter at once: with the car standing still, the letter presses the brake for one
    // message, as a thumb on the brake would. Moving, the gear is refused as on the car, and the brake is not why.
    gearBrake: false,
    onGear: (letter) => {
      const hands = remote.hands;
      car.hands(car.view().phone.moving ? hands : { ...hands, brake: true, touched: true });
      car.gear(letter);
      draw();
    },
    onButton: () => {
      car.hands(remote.hands);  // first what the hands do now: it is given only with the brake on
      const pressed = pressOf(car.view().phone, car.line().decision);
      car.button();
      // A give back is written when the car asks for it, as live_server.py does: a give that starts and is let go asks nothing.
      if (pressed && pressed !== "give back") press = pressed;
      draw();
    },
  });

  function paceOf(v, line) {
    if (line.decision === "TAKEOVER") {
      warned ||= clock;
      ending = true;
      return reel.paceToSeam((WARNING_MS - (clock - warned)) / 1000);  // so that a warning nobody answers ends where the clip that brakes begins
    }
    warned = 0;
    if (ending && line.reason === "nobody took over" && v.speed > 0 && !v.byHand && (ending === "brake" || reel.fromSeam < 5)) return ending = "brake";
    if (v.speed === 0 || v.byHand || line.decision === "AUTO") ending = false;
    if (v.speed !== 0) return v.speed;
    // The film stays where it stopped while it is true: its beams go far and reach nothing.
    return reel.drives && !line.blocked && line.scene === "clear" && !line.lost.length && line.laser !== null && line.sound !== null ? 0 : null;
  }

  function draw() {
    const v = car.view(), line = car.line(v), pace = paceOf(v, line);
    remote.show({ ...v.phone, link: "connected", label: "Simulated" });
    if (asked !== undefined && v.phone.request !== asked && v.phone.request === "give back") press ||= "give back";
    asked = v.phone.request;
    if (press) { record({ ...was, press }); press = ""; }  // it goes with the answer from before it, as live_server.py writes it
    const what = JSON.stringify({ ...line, left: 0 }), now = `${JSON.stringify(line)} ${typeof pace === "number" ? Math.sign(pace) : pace}`;
    if (said !== what) record(line);
    told(line, pace, drawn !== now);
    [was, said, drawn] = [line, what, now];
  }

  function tick(t) {
    request = requestAnimationFrame(tick);
    owed += Math.min(t - (last || t), SLOW_MS);
    last = t;
    if (owed < SEND_MS) return;
    while (owed >= SEND_MS) {
      car.hands(remote.hands);
      car.run(SEND_MS);
      owed -= SEND_MS;
      clock += SEND_MS;
    }
    const { speed } = car.view();
    away = car.isBroken("obstacle") && speed <= 0 ? away - speed * SEND_MS : 0;
    if (away > AWAY_MS) { car.toggle("obstacle"); mended("obstacle"); }
    draw();
    leanTo();
  }
  draw();
  request = requestAnimationFrame(tick);

  return {
    toggle(id) { const broken = car.toggle(id); car.run(1); draw(); return broken; },
    isBroken: car.isBroken,
    end() { cancelAnimationFrame(request); remote.destroy(); if (frame) frame.style.transform = ""; },
  };
}
export { BREAKS };
