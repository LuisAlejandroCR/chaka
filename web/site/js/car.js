// car.js: the car of the Demo. Who drives, and what the wheels may do, is the code of the guard on QNX and of the board, compiled
// to assets/car.wasm (web/sim/car.cpp says how it is joined); this file only talks to it. Nothing here reaches a real car.
// What a person does goes in as a phone would send it; what comes out is a line of the record, as in data/run.json, and what
// remote.js draws. Differs from drive.js, which puts it on the page.

const GEARS = "PRND";
const REQUESTS = [null, "take", "give back"];  // DriverRequest of takeover_frames.h, in the words of a press
// What each button of the Demo breaks while somebody drives; null does not answer. The clear sheet stands farther than in its case of
// data/run.json, outside the limit: so near as there it is an obstacle too, and what the button says is that the sensors disagree.
export const BREAKS = {
  obstacle: { title: "Obstacle", scene: "block", laser: 200, sound: 210 },
  sensors: { title: "Sensors disagree", scene: "glass", sound: 500 },
  can: { title: "CAN cable out", lost: "can" },
  wifi: { title: "Wi-Fi lost", lost: "wifi" },
  qnx: { title: "QNX lost", lost: "qnx" },
  laser: { title: "Laser out", laser: null },
  nobody: { title: "Autopilot silent", confidence: null },
};
const FAR = 900, SURE = 90;
const AUTOPILOT_PCT = 40;  // kSpeedStartPct of motor_rule.h

/** What a press of the button of the car is, for the record: "give back", "take", or "" when it changes nothing. While the car is
 *  being given, givesBack is true too: a press then calls the giving off, and that is a take. */
export function pressOf({ givesBack, giving }, decision) {
  if (giving) return "take";
  if (givesBack) return "give back";
  return decision === "AUTO" || decision === "TAKEOVER" ? "take" : "";
}

/** @param bytes of assets/car.wasm. */
export async function createCar(bytes, breaks = BREAKS) {
  const { exports: c } = (await WebAssembly.instantiate(bytes)).instance;
  c._initialize();
  c.start();
  const broken = new Set();
  let cuts = 0;

  /** What stands on the table, what each sensor reads and the links that are cut. One thing in the way at a time. */
  function world() {
    const all = [...broken].map((id) => breaks[id]), last = all.findLast((b) => b.scene);
    const read = (name, normal) => (all.some((b) => b[name] === null) ? null : last?.[name] ?? normal);
    return { scene: last?.scene ?? "clear", laser: read("laser", FAR), sound: read("sound", FAR), confidence: read("confidence", SURE), lost: all.flatMap((b) => b.lost ?? []) };
  }
  function tellWorld() {
    const { laser, sound, confidence, lost } = world();
    c.road(laser ?? -1, sound ?? -1, confidence ?? -1);
    c.links(...["can", "wifi", "qnx"].map((link) => +!lost.includes(link)));
  }

  const decode = new TextDecoder();
  const word = (which) => {
    const memory = new Uint8Array(c.memory.buffer), at = c.words(which);
    return decode.decode(memory.subarray(at, memory.indexOf(0, at)));
  };

  /** What QNX says, what the phone would show, and the wheels: speed 1 is the pace of the autopilot, and below zero is reverse. */
  function view() {
    const [left, raised, phoneLeft, phoneRaised, fresh, gear, moving, givesBack, k, blocked, a, b, byHand, giving, near, request] = new Int32Array(c.memory.buffer, c.view(), 16);
    cuts = k;
    return {
      qnx: { decision: word(0), reason: word(1), still: word(2), left, raised: raised === 1 },
      phone: { state: word(3), why: word(4), stillWrong: word(5), secondsLeft: phoneLeft, raised: phoneRaised === 1, gear: GEARS[gear], moving: moving === 1, givesBack: givesBack === 1,
        giving: giving === 1, near: near === 1, request: REQUESTS[request] },
      fresh: fresh === 1, blocked: blocked === 1, byHand: byHand === 1, speed: (Math.abs(a) > Math.abs(b) ? a : b) / AUTOPILOT_PCT,
    };
  }

  /** The same as a line of the record. What QNX says reaches the car or it does not: the last answer is not kept. */
  function line(v = view()) {
    const { scene, laser, sound, confidence, lost } = world(), heard = v.fresh && !lost.length;
    const { decision, reason, still, left, raised } = v.qnx;
    return {
      scene, decision: heard ? decision : null, reason: heard ? reason : null, laser: heard ? laser : null, sound: heard ? sound : null,
      confidence: heard ? confidence : null, lost,
      ...(heard && decision === "TAKEOVER" && { left, raised }), ...(heard && still !== "none" && { still }),
      ...(v.byHand && { moving: true }), ...(v.blocked && { blocked: true }),
    };
  }

  return {
    view, line, world,
    run: (ms) => c.run(ms),
    /** One message of the phone: what remote.hands says. */
    hands: ({ throttle, steering, brake, touched, foot, level }) => c.hands(throttle, steering, +brake, foot ? 2 : +touched, level, cuts),
    gear: (letter) => c.gear(GEARS.indexOf(letter)) === 1,
    button: () => c.button(),
    goodbye: () => c.goodbye(),
    /** Breaks it, or mends it. @returns whether it is broken now. */
    toggle(id) {
      broken.delete(id) || broken.add(id);
      tellWorld();
      return broken.has(id);
    },
    isBroken: (id) => broken.has(id),
  };
}
