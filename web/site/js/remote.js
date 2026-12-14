// remote.js: the control of the car: wheel, paddles, gear lever and pedals. It draws the state it is given and tells what the
// person does with two thumbs, a mouse or the keyboard. It decides nothing and knows no network: every order is a request, and
// the one who owns the car answers with the next state. Its look is remote.css.
// Two pages use this file as it is: the one the car serves (firmware/src/test_bench/remote_page.js) and this site.
//
//   const remote = createRemote(box, { onHands, onGear, onButton });   // box: any element with a size; it fills it
//   remote.show({ state: "DRIVER", gear: "D", moving: true });         // again each time something changes
//
// What show() takes, all optional:
//   link         "connected" | "watching" (somebody else drives) | "offline". Only connected takes orders
//   label        another text for the connection, such as "Simulated"
//   state        "DRIVER" | "AUTO" | "TAKEOVER" | "STOP" | "UNSURE"
//   why, stillWrong   the cause, in words, and a fault that is still there after a warning
//   secondsLeft, raised   of the warning, and whether it insists
//   gear         "P" | "R" | "N" | "D"
//   moving       the wheels have power
//   givesBack    a press of the button would give the car to the autopilot, with the brake on: by HOLD or by a finger. Without it
//                the button is off here, and a press of it says "Brake first"
//   near         something is in the way. Also with the brake on, when the state no longer says STOP
//   giving       it was pressed out of D: the lever is in D for a moment, where everybody sees it, and then the car is given. Any
//                control, or the button again, keeps the car, and the throttle has to be touched again to move it
//   upright      ask to turn the phone
//   hands        only in a mirror: the hands of the other one, what its wheel and pedals show
// What it gives back:
//   onHands(hands)   on each change, { throttle 0..100, steering -100..100, brake, hold, touched, foot, level 1..3 }; also remote.hands.
//                    touched: a finger is on any control, also where it moves nothing, as on the throttle in STOP
//                    foot: and the only finger down is the one on the brake. While the car is given only that one is waited
//                    for; any other one keeps the car, and with one the button is off
//                    level: the paddles change it only in D, and out of D it is 1 again, so each D starts at 1
//   onGear(letter)   the lever was moved there. If the gear of the state does not follow, the lever shakes
//   onButton()       the button of the car was pressed
// HOLD, as the Auto Hold of a real car: the brake that stopped the car stays pressed by itself, so one thumb can turn while the
// other one shifts, and the throttle lets it go. It is only here: what goes out is "brake". And the wheel stays where it is left
// while the car stands still, and goes back to the centre when it moves and no finger holds it.
// The photos of the pieces (assets/remote, made by tools/remote/cut_pieces.py) take the place of the drawings as they arrive.
// A thumb on the brake is followed also while the link is not "connected", and it brakes as soon as it is: the person is already
// pressing it. Nothing else is: the throttle, the wheel and the lever have to be touched again.
// remote.letGo() releases everything but that thumb and HOLD, and remote.destroy() takes it all away. { mirror: true } only shows: nobody can touch it.
// Keys: arrows for throttle and wheel (with Shift, to the end), down or space for the brake, 1 2 3 or - + for the speed and
// P R N D for the lever. They work while it has the focus, or wherever { keys: document } says.
// Only where drive.js asks, for the Demo: { wasd } W A S D do what the arrows do, also with Shift; { steps } Q and E move the lever
// one place down or up the strip P R N D, in place of its letters, since D steers; { enter } Enter is the button; { gearBrake: false }
// is for a page that presses the brake for the lever itself: a lever that is refused then never asks for the brake.
const GEARS = "PRND", LEVELS = 3, WASD = { w: "ArrowUp", a: "ArrowLeft", s: "ArrowDown", d: "ArrowRight" };
const FULL_LOCK = 110;     // degrees of the wheel, as in the design
const WHEEL_GAIN = 1.5;    // of the wheel over the thumb: 73 degrees of the rim, one comfortable sweep, reach full lock
const HUB = 0.45;          // of the radius: a thumb that starts inside has no rim to follow, so it pushes sideways
const KNOB_Y = { P: -6, R: -1, N: 4, D: 9 }, GEAR_PX = 22;
const CIRCLE = 263.9, WARNING_S = 10;
const STANDS_MS = 500;     // the lever comes back after this long standing still, so not in every short stop
const STAYS_MS = 1000;     // after shifting to D it begins to fade, and a second later it is gone (remote.css): who drives looks ahead
const CALLED_MS = 4000;    // the same, when the pill brought it
const ANSWER_MS = 350;     // to change the gear, before the lever says no
const HINT_MS = 1800;
const LOOK_MS = 100;       // how often it looks whether the fingers it follows are still there
const RESTS_MS = 20000;    // a thumb on the throttle with no sign of life for this long, its own or from the list of touches,
                           // is not a thumb. Any other finger that moves is also a sign: the list comes with it
const KEY_PCT = 60;        // a key has no pressure
const KEY_TURN = 250;      // degrees in a second, while the key is down
const HOLD_MS = 300;       // standing still for this long, as the car asks before it takes a gear (kStandStillMs)
const RETURN_MS = 500;     // of the wheel, to the centre
const TAP_PX = 8, TAP_MS = 400;  // on a paddle: a finger that goes further, or stays longer, is turning the wheel
const PHOTOS = ["wheel", "brake", "accelerator", "lever"];
const TILT = { P: 1.02, R: 1, N: 0.98, D: 0.96 };  // how tall the lever is seen: in D it leans towards the driver
const MIN_WIDTH = 640, MIN_HEIGHT = 300;  // of the stage: in less than this it is scaled
const LINKS = { connected: "Connected", watching: "Watching", offline: "Offline" };
// The middle of the metal edge of the brake, as cut_pieces.py measured it in its photo.
const BRAKE = "360 133 346 195 339 222 334 232 321 245 310 249 296 251 71 250 52 245 45 239 37 229 32 218 26 196 8 113 7 90 8 44 13 28 "
  + "22 17 37 9 54 7 319 7 334 9 346 17 354 24 361 38 363 52 363 114";
let drawn = 0;

const drawing = (n) => `
<div class="rc-stage"><div class="rc-screen" data-mode="" data-link="offline">
 <section class="rc-left" aria-label="Steering wheel"><div class="rc-wheel">
  <div class="rc-rotor" role="slider" aria-label="Steering" aria-valuemin="-100" aria-valuemax="100" aria-valuenow="0">
   <button type="button" class="rc-paddle rc-minus" aria-label="Decrease speed limit">−</button>
   <button type="button" class="rc-paddle rc-plus" aria-label="Increase speed limit">+</button>
   <svg viewBox="0 0 220 220" aria-hidden="true"><defs>
     <linearGradient id="rc${n}-rim" x1="0" y1="0" x2="1" y2="1"><stop offset="0%" stop-color="#3A3A44"/><stop offset="45%" stop-color="#1E1E24"/><stop offset="100%" stop-color="#101014"/></linearGradient>
     <linearGradient id="rc${n}-satin" x1="0" y1="0" x2="0" y2="1"><stop offset="0%" stop-color="#9A9AA6"/><stop offset="50%" stop-color="#52525C"/><stop offset="100%" stop-color="#27272E"/></linearGradient>
     <radialGradient id="rc${n}-hub" cx="42%" cy="34%" r="65%"><stop offset="0%" stop-color="#2C2C34"/><stop offset="100%" stop-color="#111115"/></radialGradient>
    </defs>
    <path d="M90 132 L100 190 L120 190 L130 132 Z" fill="url(#rc${n}-satin)"/>
    <path d="M99 138 L106 184 L114 184 L121 138 Z" fill="#09090A"/>
    <path d="M26 100 C48 96, 66 96, 82 102 L82 124 C64 126, 46 124, 28 118 Z" fill="#1D1D23" stroke="#303039" stroke-width="1.2"/>
    <path d="M194 100 C172 96, 154 96, 138 102 L138 124 C156 126, 174 124, 192 118 Z" fill="#1D1D23" stroke="#303039" stroke-width="1.2"/>
    <rect x="44" y="106" width="18" height="10" rx="3" fill="#121216" stroke="#32323B" stroke-width="1"/>
    <rect x="158" y="106" width="18" height="10" rx="3" fill="#121216" stroke="#32323B" stroke-width="1"/>
    <circle cx="110" cy="110" r="88" fill="none" stroke="url(#rc${n}-rim)" stroke-width="22"/>
    <circle cx="110" cy="110" r="98" fill="none" stroke="rgba(255,255,255,0.12)" stroke-width="1.2"/>
    <circle cx="110" cy="110" r="78" fill="none" stroke="rgba(0,0,0,0.8)" stroke-width="2"/>
    <rect class="rc-mark" x="107" y="13" width="6" height="12" rx="3"/>
    <path d="M35 68 A88 88 0 0 1 56 42" fill="none" stroke="#454552" stroke-width="4" stroke-linecap="round"/>
    <path d="M185 68 A88 88 0 0 0 164 42" fill="none" stroke="#454552" stroke-width="4" stroke-linecap="round"/>
    <circle cx="110" cy="112" r="36" fill="url(#rc${n}-hub)" stroke="#383842" stroke-width="2"/>
    <circle cx="110" cy="112" r="29" fill="none" stroke="rgba(255,255,255,0.08)" stroke-width="1"/></svg>
   <span class="rc-level">1</span>
  </div>
  <div class="rc-ring"></div>
 </div></section>

 <header class="rc-top"><div class="rc-title" role="status"></div><div class="rc-cause" role="status"></div>
  <button type="button" class="rc-pill" aria-label="Show gear lever"><span class="rc-dot"></span><span class="rc-letter"></span></button></header>
 <div class="rc-link"><span class="rc-link-dot"></span><span class="rc-link-text"></span></div>

 <section class="rc-centre" aria-label="Gear selector"><div class="rc-shifter"><div class="rc-lever">
  <svg viewBox="0 0 90 164" aria-hidden="true"><defs>
    <radialGradient id="rc${n}-boot" cx="50%" cy="45%" r="55%"><stop offset="0%" stop-color="#292932"/><stop offset="65%" stop-color="#141418"/><stop offset="100%" stop-color="#0A0A0D"/></radialGradient>
    <linearGradient id="rc${n}-chrome" x1="0" y1="0" x2="1" y2="1"><stop offset="0%" stop-color="#B8B8C6"/><stop offset="35%" stop-color="#585866"/><stop offset="70%" stop-color="#2A2A32"/><stop offset="100%" stop-color="#8C8C9A"/></linearGradient>
    <linearGradient id="rc${n}-piano" x1="0" y1="0" x2="0.8" y2="1"><stop offset="0%" stop-color="#22222A"/><stop offset="40%" stop-color="#0E0E12"/><stop offset="100%" stop-color="#1A1A20"/></linearGradient>
    <linearGradient id="rc${n}-p" x1="0" y1="0" x2="0" y2="1"><stop offset="0%" stop-color="#3E3E4A"/><stop offset="100%" stop-color="#22222A"/></linearGradient>
   </defs>
   <ellipse cx="45" cy="134" rx="36" ry="20" fill="#0B0B0E" stroke="#2D2D36" stroke-width="1.6"/>
   <ellipse cx="45" cy="133" rx="28" ry="14" fill="url(#rc${n}-boot)" stroke="#1E1E25" stroke-width="1.2"/>
   <path d="M31 132 C31 116, 33 102, 35 92 L55 92 C57 102, 59 116, 59 132 C59 138, 31 138, 31 132 Z" fill="#18181E" stroke="#2C2C36" stroke-width="1"/>
   <g class="rc-knob">
    <path d="M24 22 C24 10, 66 10, 66 22 L62 84 C61 95, 53 101, 45 101 C37 101, 29 95, 28 84 Z" fill="url(#rc${n}-chrome)"/>
    <path d="M28 24 C28 15, 62 15, 62 24 L58.5 82 C57.8 90, 52 95, 45 95 C38 95, 32.2 90, 31.5 82 Z" fill="url(#rc${n}-piano)"/>
    <path d="M33 21 C33 17.5, 57 17.5, 57 21 L55.5 32 L34.5 32 Z" fill="url(#rc${n}-p)" stroke="#52525E" stroke-width="0.9"/>
    <text x="45" y="28.5">P</text>
    <line x1="45" y1="43" x2="45" y2="79" stroke="#2E2E38" stroke-width="1.6" stroke-linecap="round"/>
    <text x="45" y="45">R</text><text x="45" y="62">N</text><text x="45" y="79">D</text>
    <path d="M31 18 C37 14, 53 14, 59 18" fill="none" stroke="rgba(255,255,255,0.35)" stroke-width="1.2" stroke-linecap="round"/>
   </g></svg>
   <div class="rc-foot"></div><div class="rc-stick"><span class="rc-head"></span></div></div>
  <div class="rc-slots">${[...GEARS].map((g) => `<button type="button" class="rc-gear" data-gear="${g}">${g}</button>`).join("")}</div>
 </div>
 <div class="rc-count" aria-hidden="true"><svg viewBox="0 0 100 100" width="112" height="112">
   <circle cx="50" cy="50" r="42" fill="none" stroke="#27272A" stroke-width="6"/>
   <circle class="rc-arc" cx="50" cy="50" r="42" fill="none" stroke="#F5B800" stroke-width="6" stroke-linecap="round" stroke-dasharray="${CIRCLE}" stroke-dashoffset="0" transform="rotate(-90 50 50)"/></svg>
  <span class="rc-secs"></span></div></section>

 <section class="rc-right" aria-label="Pedals"><div class="rc-pedals">
  <div class="rc-brake-well"><div class="rc-brake" role="button" aria-label="Brake" aria-pressed="false"><span class="rc-rib"></span><span class="rc-rib"></span><span class="rc-rib"></span>
   <svg class="rc-light" viewBox="0 0 372 259" aria-hidden="true"><path class="rc-shine" d="M${BRAKE}Z"/><path class="rc-edge" d="M${BRAKE}Z"/><path class="rc-lamp" d="M78 197H294"/></svg>
  </div><div class="rc-hold" aria-hidden="true">HOLD</div><span class="rc-said" role="status"></span></div>
  <div class="rc-accel-well"><div class="rc-accel" role="slider" aria-label="Accelerator" aria-valuemin="0" aria-valuemax="100" aria-valuenow="0">
   <div class="rc-accel-ribs"><span></span><span></span><span></span><span></span></div>
   <div class="rc-rubber"><div class="rc-glow"></div><div class="rc-fill"></div><span class="rc-pct">0%</span><div class="rc-lock">LOCKED</div></div></div></div>
 </div></section>

 <footer class="rc-bottom"><button type="button" class="rc-give is-off"></button></footer>
</div></div>
<div class="rc-upright"><svg viewBox="0 0 96 96" fill="none" aria-hidden="true"><rect x="31" y="14" width="34" height="68" rx="8" fill="#131316" stroke="#52525C" stroke-width="2.5"/><path d="M43 21h10" stroke="#52525C" stroke-width="2.5" stroke-linecap="round"/></svg>
  <b>Turn the phone</b>sideways to drive</div>`;

const clamp = (v, low, high) => Math.max(low, Math.min(high, v));
const cap = (s) => s.charAt(0).toUpperCase() + s.slice(1);

export function createRemote(box, { mirror = false, keys = null, wasd = false, steps = false, enter = false, gearBrake = true, onHands = () => {}, onGear = () => {}, onButton = () => {} } = {}) {
  const root = document.createElement("div");
  root.className = mirror ? "rc is-mirror" : "rc";
  root.innerHTML = drawing(++drawn);
  const $ = (name) => root.querySelector(".rc-" + name);
  const el = {};
  for (const name of ["stage", "screen", "wheel", "minus", "plus", "rotor", "level", "title", "cause", "pill", "letter", "link-text", "shifter",
    "lever", "knob", "foot", "stick", "head", "arc", "secs", "brake-well", "brake", "hold", "said", "rubber", "accel-well", "accel", "fill", "glow", "pct", "give", "upright"]) el[name] = $(name);
  const gears = [...root.querySelectorAll(".rc-gear")], letters = [...root.querySelectorAll(".rc-knob text")];

  // What the person does right now. shut: that thumb was on the throttle in STOP, and moves nothing until it touches again.
  let onBrake = false;  // a finger is on the brake, also while no car hears it. hand.brake is what is told
  const hand = { throttle: 0, degrees: 0, brake: false, hold: false, wheel: false, gas: false, shut: false, other: 0, level: 1 };
  let v = {}, scale = 1;
  let stoodAt = 0;                     // standing still since then
  let engaged = false;                 // D was just chosen and the car has not moved yet
  let staysUntil = 0;                  // the lever, until then
  let sliding = null, asked = null;    // a gear under the finger, and one the car has not answered yet
  let barred = false;                  // an obstacle stopped it, and the brake came after: then the car no longer says STOP
  let hint = null, hintUntil = 0;      // why something was refused, until then
  const timers = {};
  const later = (name, ms, what) => { clearTimeout(timers[name]); timers[name] = setTimeout(what, ms); };

  const drives = () => !mirror && v.link === "connected";
  const locked = () => v.state === "STOP";
  const nobody = () => v.why === "nobody took over";
  const parked = () => v.gear === "P" || v.gear === "N";
  const paddles = () => v.gear === "D";  // they are for the top speed, and R is always slow
  const handed = () => v.state === "AUTO" || v.state === "TAKEOVER";  // the car is not of the person, or not yet
  const stands = (ms) => stoodAt !== 0 && performance.now() - stoodAt >= ms;

  // ---- what is on the screen ----
  const was = new Map();
  // Only what changed is written, so a message that says the same costs nothing.
  function once(node, key, value, write) {
    let of = was.get(node);
    if (!of) was.set(node, of = {});
    if (of[key] !== value) { of[key] = value; write(value); }
  }
  const text = (node, value) => once(node, "text", value, (s) => { node.textContent = s; });
  const attr = (node, name, value) => once(node, name, String(value), (s) => node.setAttribute(name, s));
  const flag = (node, name, on) => once(node, "." + name, Boolean(on), (b) => node.classList.toggle(name, b));
  const move = (node, value) => once(node, "move", value, (s) => { node.style.transform = s; });

  function cause() {
    if (v.link === "offline") return "Looking for the car";
    if (v.link === "watching") return "Another phone is driving";
    if (v.giving) return hand.brake ? "Let go of the brake · the autopilot gets the car" : "In D · now the autopilot gets the car";
    if (hint && hintUntil > performance.now()) return hint();
    if (v.state === "AUTO") return "Touch any control to take over";
    if (v.state === "TAKEOVER") return "Take the wheel" + (v.why ? " · " + v.why : "");
    if (v.state === "STOP") return cap(v.why || "obstacle ahead") + (v.gear === "D" ? " · brake, then R" : "");
    if (barred) return "Stopped by an obstacle · shift to R";
    if (nobody()) return "Nobody took over · touch any control";
    const start = parked() && !v.moving, wrong = v.stillWrong || (v.why === "driver took over" ? "" : v.why);
    if (wrong) return cap(wrong) + " · " + (start ? (holding() ? "choose a gear" : "hold brake and move to D") : "you can drive");
    if (start ? !holding() : !mirror && stands(STANDS_MS) && !braking() && !pressed()) return "Tap the brake to hold the car";
    return start ? "Choose a gear" : v.gear === "R" ? "Reverse manual control" : "Manual control";
  }

  function lever() {
    if (v.link === "offline") return true;
    if (v.giving) return true;
    if (v.state === "AUTO" || v.state === "TAKEOVER") return false;
    if (v.gear !== "D" || locked() || sliding || asked) return true;  // nobody reverses for long, and the gear comes next
    if (v.moving || pressed() > 5) return false;
    return performance.now() < staysUntil || (stands(STANDS_MS) && (!engaged || braked()));
  }
  const pressed = () => (mirror ? v.hands?.throttle ?? 0 : hand.throttle);
  const braked = () => Boolean(mirror ? v.hands?.brake && !v.hands.hold : hand.brake);  // by a finger
  const holding = () => Boolean(mirror ? v.hands?.hold : hand.hold);
  const braking = () => braked() || holding();
  // A finger on a control other than the brake: the car is not given with it, and the button says which one.
  const busy = () => hand.gas ? "Release the throttle first" : hand.wheel ? "Let go of the wheel first" : hand.other ? "Let go of the lever first" : "";
  function stay(ms) {
    staysUntil = Math.max(staysUntil, performance.now() + ms);
    later("stays", staysUntil - performance.now() + 10, draw);
  }

  function draw() {
    const online = v.link !== "offline", mode = online ? v.state : "", shown = lever();
    if (!shown && sliding) ends.lever();
    attr(el.screen, "data-mode", mode);
    attr(el.screen, "data-link", v.link);
    flag(el.screen, "is-raised", v.raised);
    flag(el.screen, "is-nobody", online && nobody());
    text(el.title, !online ? "chaka" : mode === "TAKEOVER" ? "TAKE OVER" : mode);
    text(el.cause, cause());
    text(el["link-text"], v.label || LINKS[v.link]);
    flag(el.upright, "is-visible", v.upright);

    const wants = sliding || asked || v.gear;
    flag(el.shifter, "is-hidden", !shown);
    flag(el.shifter, "is-fading", !shown && online && !v.moving && pressed() <= 5 && mode !== "AUTO" && mode !== "TAKEOVER");
    flag(el.pill, "is-visible", online && !shown && mode !== "TAKEOVER");
    text(el.letter, v.gear);
    for (const node of [el.minus, el.plus]) { flag(node, "is-off", !paddles()); attr(node, "aria-disabled", !paddles()); }
    move(el.knob, `translateY(${KNOB_Y[wants]}px)`);
    move(el.stick, `scaleY(${TILT[wants]})`);
    text(el.head, online ? v.gear : "");
    [...GEARS].forEach((g, i) => {
      const at = online && g === v.gear, suggested = barred && g === "R";
      for (const node of [gears[i], letters[i]]) { flag(node, "is-active", at); flag(node, "is-suggested", suggested); flag(node, "is-behind", at && barred); }
      flag(gears[i], "is-asked", g === (sliding || asked) && !at);
      attr(gears[i], "aria-pressed", at);
    });
    text(el.secs, v.secondsLeft + "s");
    attr(el.arc, "stroke-dashoffset", CIRCLE * (1 - clamp(v.secondsLeft, 0, WARNING_S) / WARNING_S));

    const gives = v.giving || (v.givesBack && (braking() || (mirror && !v.hands)) && !busy()), can = gives && drives(), auto = mode === "AUTO";
    text(el.give, auto ? "Autopilot active" : v.giving ? "Giving to autopilot…" : "Give to autopilot");
    flag(el.give, "is-auto", auto);
    flag(el.give, "is-giving", v.giving);
    flag(el.give, "is-off", !auto && !(can || (mirror && gives)));
    attr(el.give, "aria-disabled", !(can || auto));
    flag(el["brake-well"], "is-prompt", drives() && !v.giving && !hand.brake && !hand.hold && (mode === "STOP" || (shown && (parked() || sliding))));
    drawHands();
  }

  function drawHands() {
    const h = mirror ? { throttle: 0, steering: 0, brake: false, level: 1, ...v.hands } : { ...hand, brake: hand.brake || hand.hold };
    const degrees = mirror ? h.steering * FULL_LOCK / 100 : h.degrees;
    // The pedal fills where the throttle does something. What is sent is always what the thumb does.
    const off = locked() || v.state === "AUTO" || v.link === "offline" || parked() || h.brake;
    const pct = off ? 0 : Math.round(h.throttle);
    move(el.rotor, `rotate(${degrees}deg)`);
    flag(el.rotor, "is-held", hand.wheel === "finger");
    attr(el.rotor, "aria-valuenow", Math.round(degrees / FULL_LOCK * 100));
    move(el.level, `rotate(${-degrees}deg)`);  // the number turns with the hub, and it is always read upright
    text(el.level, String(h.level));
    move(el.fill, `scaleY(${pct / 100})`);
    move(el.glow, `translateY(${100 - pct}%)`);
    once(el.glow, "opacity", Math.min(1, pct / 10), (o) => { el.glow.style.opacity = o; });
    if (pct) text(el.pct, pct + "%");
    flag(el.pct, "is-shown", pct > 0);
    attr(el.accel, "aria-valuenow", pct);
    flag(el.brake, "is-pressed", h.brake);
    attr(el.brake, "aria-pressed", Boolean(h.brake));
    flag(el.hold, "is-visible", h.hold);
    if (!mirror) text(el.said, h.hold ? "Hold: the brake stays pressed" : "");
  }

  function shut() {
    if (!hand.gas || hand.shut) return;
    hand.shut = true;
    hand.throttle = 0;
    tell();
  }

  function show(state) {
    const before = v.gear, gave = v.giving;
    v = { link: "connected", label: "", state: "DRIVER", why: "", stillWrong: "", secondsLeft: 0, raised: false, gear: "P", moving: false,
      givesBack: false, giving: false, near: false, upright: false, hands: null, ...state };
    if (v.link === "offline" || v.moving) { stoodAt = staysUntil = 0; engaged = false; }
    else if (!stoodAt) {
      stoodAt = performance.now();
      later("stands", STANDS_MS + 10, draw);
      later("holds", HOLD_MS + 10, tell);
    }
    if (v.gear !== before) { engaged = v.gear === "D"; stay(STAYS_MS); }
    if (v.gear !== before && v.gear === "P" && asked !== "P") hand.hold = false;  // nobody asked: the car lost this phone for a moment
    if (asked === v.gear) asked = null;
    if (!paddles()) hand.level = 1;
    if (!drives()) letGo(); else if (onBrake) hand.brake = true;
    if (handed()) { staysUntil = 0; if (!hand.wheel) centre(); }
    barred = v.gear === "D" && !v.moving && !handed() && v.link !== "offline" && (locked() || v.near || (barred && !v.givesBack && braking()));
    if (locked() || (gave && !v.giving)) shut();  // after an obstacle the throttle has to be touched again: a thumb that stayed there moves nothing
    rest();
    if (!mirror) tell();       // HOLD depends on the state too
    draw();
    if (mirror) attr(root, "aria-label", `The control of the car: ${el.title.textContent}. ${el.cause.textContent}${holding() ? ". Hold" : ""}`);
  }

  // ---- what the person does ----
  const hands = () => ({
    throttle: Math.round(hand.throttle), steering: Math.round(hand.degrees / FULL_LOCK * 100), brake: hand.brake || hand.hold, hold: hand.hold,
    touched: Boolean(hand.wheel || hand.brake || hand.gas || hand.other), foot: Boolean(hand.brake && !busy()), level: hand.level,
  });
  let told = JSON.stringify(hands()), wasBraked = "";
  function tell() {
    hand.hold = holds();
    const said = `${hand.brake} ${hand.hold} ${hand.throttle > 0} ${busy()}`;  // what the words and the button above depend on
    if (wasBraked !== said) { wasBraked = said; draw(); } else drawHands();
    const now = JSON.stringify(hands());
    if (now !== told) { told = now; onHands(hands()); }
  }

  // The brake that finds the car standing still, or that stopped it and is still there, stays. A shorter one was only to slow down.
  function holds() {
    if (!drives() || handed()) return false;
    if (hand.brake) return hand.hold || stands(HOLD_MS);
    return hand.hold && !(hands().throttle > 0 && !parked() && !locked());
  }
  // The wheel, when it turns without a finger: what it shows on the way is also what is sent.
  let turning = null;
  function glide(to, ms) {
    const from = hand.degrees, start = performance.now(), mine = turning = {};
    const step = () => {
      if (turning !== mine) return;
      const t = ms > 0 ? clamp((performance.now() - start) / ms, 0, 1) : 1;
      hand.degrees = from + (to - from) * t * (to ? 1 : 2 - t);
      if (t === 1) { hand.degrees = to; turning = null; } else requestAnimationFrame(step);
      tell();
    };
    requestAnimationFrame(step);
  }
  function rest() { if (v.moving && !hand.wheel && !turning && hand.degrees) glide(0, RETURN_MS); }
  function centre() { turning = null; hand.degrees = 0; }

  // Each control follows the finger that touched it first, and only that one. A finger can leave with no event, so it counts
  // only while the browser still has it, and while the list of touches that comes with any other one has it too.
  const followed = new Set();
  function follow(node, down, moveTo, up, rests = Infinity, hears = drives) {
    let finger = null, byTouch = false, place = null, sign = 0, looking = 0;
    const end = (e) => {
      if (finger === null || (e && e.pointerId !== finger)) return;
      finger = null;
      clearInterval(looking);
      up(e, place);
    };
    const look = () => { if (!node.hasPointerCapture(finger) || performance.now() - sign > rests) end(); };
    followed.add((touches) => {
      if (finger === null || !byTouch) return;
      if (touches.some((t) => node.contains(t.target))) sign = performance.now(); else end();
    });
    node.addEventListener("pointerdown", (e) => {
      if (finger !== null || e.button > 0 || !hears()) return;
      place = node.getBoundingClientRect();  // once: nothing here moves while a finger is on it
      try { node.setPointerCapture(e.pointerId); } catch { return; }  // it left already
      down(e, place);
      finger = e.pointerId;
      byTouch = e.pointerType === "touch";
      sign = performance.now();
      looking = setInterval(look, LOOK_MS);
    });
    node.addEventListener("pointermove", (e) => { if (e.pointerId === finger) { sign = performance.now(); moveTo(e, place); } });
    for (const name of ["pointerup", "pointercancel", "lostpointercapture"]) node.addEventListener(name, end);
    return () => end();
  }

  let grip = null;
  const gas = (e) => {
    const b = el.accel.getBoundingClientRect();
    hand.throttle = hand.shut ? 0 : clamp((b.bottom - e.clientY) / b.height, 0, 1) * 100;
    tell();
    if (hand.throttle > 5 && staysUntil) { staysUntil = 0; draw(); }
  };
  const letter = (e, b) => {
    const first = gears[0].getBoundingClientRect(), last = gears[3].getBoundingClientRect();
    // On the column, the letter next to the finger. On the lever, as far as it is pulled.
    const i = grip.column ? (e.clientY - first.top) / (last.bottom - first.top) * 4 - 0.5 : grip.from + (e.clientY - grip.y) / (GEAR_PX * scale);
    const wanted = GEARS[clamp(Math.round(i), 0, 3)];
    if (wanted !== sliding) { sliding = wanted; draw(); }
  };
  const ends = {
    wheel: () => {}, gas: () => {}, lever: () => {},
  };
  let offBrake = () => {};
  function ask(gear) {
    if (!drives() || gear === v.gear || handed()) return;
    asked = gear;
    later("answer", ANSWER_MS, () => {
      const no = asked !== null;
      asked = null;
      if (no) refuse();
      draw();
    });
    onGear(gear);
    draw();
  }
  function say(why) {
    hint = why;
    hintUntil = performance.now() + HINT_MS;
    later("hint", HINT_MS + 10, draw);
  }
  function refuse() {
    say(() => !(hand.brake || hand.hold) && gearBrake ? "Hold the brake to move the lever" : hand.throttle ? "Release the throttle to move the lever" : "Stand still to move the lever");
    el.shifter.classList.add("is-refused");
    later("refused", 400, () => el.shifter.classList.remove("is-refused"));
    if (navigator.vibrate) navigator.vibrate(60);
  }
  function step(by) { ask(GEARS[clamp(GEARS.indexOf(asked || v.gear) + by, 0, GEARS.length - 1)]); }  // Q and E
  function paddle(by) {
    if (!drives() || !paddles()) return;
    hand.level = clamp(hand.level + by, 1, LEVELS);
    tell();
  }
  function showLever() {
    if (!drives() || v.state === "AUTO") return;
    ends.gas();
    stay(CALLED_MS);
    draw();
  }
  // The button of the car. Where that one would do nothing good, this one is off.
  function button() {
    if (!drives()) return;
    if (!(v.giving || handed() || nobody())) {
      const no = v.near ? "Something is in the way" : v.givesBack && !braking() ? "Brake first" : v.givesBack ? busy() : "";
      if (no) { say(() => no); draw(); }
      if (no || !v.givesBack) return;
    }
    // HOLD stays until the state is AUTO (holds): the autopilot only gets a car that is braked.
    if (!hand.wheel) centre();
    tell();
    onButton();
  }
  const release = {
    wheel() { hand.wheel = false; turning = null; rest(); tell(); },
    gas() { hand.gas = hand.shut = false; hand.throttle = 0; tell(); },
    brake() { hand.brake = onBrake && drives(); tell(); if (stoodAt) stay(STAYS_MS); draw(); },
  };
  const held = new Map();  // keys that are down, and what each one releases
  function keysUp() { for (const up of new Set(held.values())) up(); held.clear(); }
  function letGo() {
    for (const end of Object.values(ends)) end();
    keysUp();
    hand.brake = onBrake && drives();
    // HOLD stays, as the auto hold of a real car when the driver lets go of everything: only the throttle, a car that this phone
    // no longer drives, AUTO or TAKE OVER (holds), or a P that nobody asked for end it, so a phone that looks away does not call off
    // the handing over.
    centre();
    tell();
  }

  const off = new AbortController(), on = (node, name, what, more) => node.addEventListener(name, what, { signal: off.signal, ...more });
  if (!mirror) {
    const touch = (n) => { hand.other += n; tell(); };  // the lever and the paddles
    for (const name of ["touchstart", "touchmove", "touchend", "touchcancel"])
      on(window, name, (e) => { if (e.touches) for (const still of followed) still([...e.touches]); }, { capture: true, passive: true });
    // The wheel turns around its center from wherever it is grabbed, as a real one: what counts is the way along the rim.
    let at = null;
    const turn = (e) => {
      const x = at.x - at.cx, y = at.y - at.cy, dx = e.clientX - at.x, dy = e.clientY - at.y;
      const arm = Math.max(x * x + y * y, (HUB * at.r) ** 2);
      const radians = at.hub ? dx / (0.7 * at.r) : (x * dy - y * dx) / arm;
      at.x = e.clientX, at.y = e.clientY;
      hand.degrees = clamp(hand.degrees + radians * 180 / Math.PI * WHEEL_GAIN, -FULL_LOCK, FULL_LOCK);
      tell();
    };
    const grab = (e) => {
      const b = el.wheel.getBoundingClientRect(), r = b.width / 2, cx = b.left + r, cy = b.top + r;  // of what does not turn
      at = { x: e.clientX, y: e.clientY, cx, cy, r, hub: Math.hypot(e.clientX - cx, e.clientY - cy) < HUB * r };
      hand.wheel = "finger";
      turning = null;
      tell();
    };
    const wheel = follow(el.rotor, grab, turn, release.wheel);
    // The paddles turn with the wheel, so what is hit is what is seen. They are as big as the space between the hub and the rim,
    // because a finger there is also on the wheel: a tap is the paddle, and a finger that goes on turns the wheel.
    const shift = [[el.minus, -1], [el.plus, 1]].map(([node, by]) => {
      let tap = null;
      return follow(node, (e) => {
        e.stopPropagation();
        tap = { x: e.clientX, y: e.clientY, time: e.timeStamp, counts: !handed() && paddles(), steers: !hand.wheel };
        if (paddles()) node.classList.add("is-hit");
        if (tap.steers) grab(e);
      }, (e) => {
        if (tap.counts && Math.hypot(e.clientX - tap.x, e.clientY - tap.y) <= TAP_PX) return;
        tap.counts = false;
        node.classList.remove("is-hit");
        if (tap.steers) turn(e);
      }, (e) => {
        node.classList.remove("is-hit");
        if (tap.counts && e && e.type === "pointerup" && e.timeStamp - tap.time < TAP_MS) paddle(by);
        if (tap.steers) release.wheel();
      });
    });
    const pedal = follow(el["accel-well"], (e) => { hand.gas = true; hand.shut = locked() || v.giving; gas(e); }, gas, release.gas, RESTS_MS);
    offBrake = follow(el.brake, () => { onBrake = true; hand.brake = drives(); tell(); draw(); }, () => {}, () => { onBrake = false; release.brake(); },
      Infinity, () => true);
    const stick = follow(el.shifter, (e, b) => {
      grip = { column: Boolean(e.target.closest(".rc-slots")), y: e.clientY, from: GEARS.indexOf(v.gear) };
      touch(1);
      letter(e, b);
    }, letter, (e) => {
      const wanted = sliding;
      sliding = null;
      touch(-1);
      if (e && e.type === "pointerup") ask(wanted);  // the car is asked when the finger leaves
      draw();
    });
    Object.assign(ends, { wheel, minus: shift[0], plus: shift[1], gas: () => { pedal(); const down = [...held].filter(([, up]) => up === release.gas); for (const [k] of down) held.delete(k); if (down.length) release.gas(); }, lever: stick });

    follow(el.pill, showLever, () => {}, () => {});
    follow(el.give, () => { el.give.classList.add("is-hit"); }, () => {}, (e, b) => {
      el.give.classList.remove("is-hit");
      if (e && e.type === "pointerup" && e.clientX >= b.left && e.clientX <= b.right && e.clientY >= b.top - 20) button();
    });
    // A click with no pointer behind is the Enter key, or a screen reader.
    for (const [node, act] of [[el.minus, () => paddle(-1)], [el.plus, () => paddle(1)], [el.pill, showLever], [el.give, button],
      ...gears.map((g) => [g, () => ask(g.dataset.gear)])]) node.addEventListener("click", (e) => { if (e.detail === 0) act(); });

    // A key is held by its own name, which Shift does not change with { wasd }, and does what its arrow does.
    const named = (e) => wasd && e.key.length === 1 ? e.key.toLowerCase() : e.key, does = (e) => (wasd && WASD[named(e)]) || named(e);
    const press = (e) => {
      const far = e.shiftKey ? 100 : KEY_PCT, key = does(e), own = named(e);
      if (key === "ArrowUp") { hand.gas = true; hand.shut = locked() || v.giving; hand.throttle = hand.shut ? 0 : far; held.set(own, release.gas); staysUntil = 0; }
      else if (key === "ArrowDown" || key === " ") { hand.brake = true; held.set(own, release.brake); }
      else if (key === "ArrowLeft" || key === "ArrowRight") {
        const to = (key === "ArrowLeft" ? -far : far) / 100 * FULL_LOCK;
        hand.wheel = "key";
        glide(to, Math.abs(to - hand.degrees) / KEY_TURN * 1000);
        held.set(own, release.wheel);
      } else if (key === "-" || key === "+" || key === "=") return paddle(key === "-" ? -1 : 1), true;
      else if (key >= "1" && key <= String(LEVELS)) { if (paddles()) hand.level = Number(key); }
      else if (steps && key.length === 1 && "qQeE".includes(key)) return step("qQ".includes(key) ? 1 : -1), true;
      else if (!steps && key.length === 1 && GEARS.includes(key.toUpperCase())) return ask(key.toUpperCase()), true;
      // On a button or a link Enter is that one (a click with no pointer behind).
      else if (enter && key === "Enter" && !e.target.closest?.("a, button, input, select, textarea, summary")) return button(), true;
      else return false;
      tell();
      draw();
      return true;
    };
    const listens = keys || root;
    if (!keys) root.tabIndex = 0;
    on(listens, "keydown", (e) => {
      if (e.ctrlKey || e.altKey || e.metaKey || !drives()) return;
      const key = does(e), ours = key.startsWith("Arrow") || key === " ";  // space is the brake, also with the focus on a button
      const again = (key === " " || key === "ArrowDown") && !held.has(named(e));  // the brake was let go, and the key is still down
      if (e.repeat && !again ? ours : press(e)) e.preventDefault();
    });
    on(listens, "keyup", (e) => {
      const up = held.get(named(e));
      if (e.key === " ") e.preventDefault();
      held.delete(named(e));
      if (up && ![...held.values()].includes(up)) up();
    });
    on(root, "focusout", (e) => { if (!keys && !root.contains(e.relatedTarget)) keysUp(); });
    on(window, "blur", letGo);
    on(document, "visibilitychange", () => { if (document.hidden) letGo(); });
    // No zoom, no scroll and no selection under the thumbs.
    for (const name of ["touchstart", "touchmove", "gesturestart", "contextmenu", "selectstart", "dblclick", "dragstart"])
      on(root, name, (e) => e.preventDefault(), { passive: false });
  } else {
    root.setAttribute("role", "img");
    el.stage.inert = true;
  }

  // ---- the photos of the pieces ----
  // One after another, because the car has few sockets. Until one arrives, or if it never does, its drawing is there.
  async function dress() {
    const into = { wheel: [el.rotor], brake: [el.brake], accelerator: [el.accel], lever: [el.foot, el.stick] };
    for (const piece of PHOTOS) {
      const photo = new Image();
      photo.className = "rc-photo";
      photo.alt = "";
      photo.src = new URL(`../assets/remote/${piece}.webp`, import.meta.url).href;
      try { await photo.decode(); } catch { continue; }
      for (const node of into[piece]) node.prepend(node === into[piece][0] ? photo : photo.cloneNode());
      root.classList.add("has-" + piece);
    }
  }

  // ---- the place it gets ----
  function fit() {
    const w = root.clientWidth, h = root.clientHeight;
    scale = w && h ? Math.min(1, w / MIN_WIDTH, h / MIN_HEIGHT) : 1;
    const s = el.stage.style;
    if (scale === 1) s.width = s.height = s.transform = "";
    else { s.width = w / scale + "px"; s.height = h / scale + "px"; s.transform = `scale(${scale})`; }
  }
  const sizes = new ResizeObserver(fit);
  box.append(root);
  fit();
  sizes.observe(root);
  show({ link: "offline" });
  dress();

  return {
    show,
    letGo,
    get hands() { return hands(); },
    destroy() {
      offBrake();
      letGo();
      off.abort();
      sizes.disconnect();
      Object.values(timers).forEach(clearTimeout);
      root.remove();
    },
  };
}
