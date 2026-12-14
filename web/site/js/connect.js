// connect.js: the card of Live on the public page. One button, Connect live, looks at once for live_server.py on this computer and
// for the car of the author (desk.js), and opens the first with a car. When neither shows one it stays and says, in three rows, what answers and
// what is missing; a button apart plays the last recorded run. It only reads, from fixed addresses; _headers allows no other and
// the server answers no other page. What it gets is checked whole before anything is shown. Differs from viewer.js, which draws it.

export const LOCAL = "http://127.0.0.1:8013/";
export const AGAIN = 3000, TRIES = 20;  // between two looks, and how many before it stops: each look at the desk counts for the day
const PATIENCE = 30000;  // for a browser that asks the person first
export const GRACE = 3000;  // how long a look waits for this computer: a question of the browser does not hold the author's car, and on
                            // Windows a port where nothing runs takes about 2 s to say so

const STATES = ["off", "no guard", "no bridge", "no wifi", "no can", "live"];
const text = (v) => typeof v === "string" && v.length < 300;
const reading = (v) => v === null || (Number.isFinite(v) && v >= 0);
const isSource = (v) => ["recorded", "simulated"].includes(v?.kind) && text(v.label);
const isStep = (v) => ["clear", "block", "glass"].includes(v?.scene)
  && [null, "AUTO", "STOP", "DRIVER", "TAKEOVER"].includes(v.decision) && (v.reason === null || text(v.reason))
  && [v.laser, v.sound, v.confidence].every(reading) && Array.isArray(v.lost) && v.lost.every(text)
  && [undefined, "take", "give back"].includes(v.press);

/** Whether this is what live_server.py says at /live.json, and not another program on that port. */
export const isLive = (v) => STATES.includes(v?.state) && Number.isInteger(v.server) && [v.label, v.note, v.date].every(text) && Number.isInteger(v.last)
  && (v.source === null || isSource(v.source)) && isStep(v.step)
  && Array.isArray(v.events) && v.events.length <= 1000 && v.events.every((e) => Number.isInteger(e?.n) && isSource(e.source) && isStep(e.step));

/** One answer of the server of this computer. Throws when there is none, when the browser blocks it, or when it is something else. */
export async function askLocal(query = "", wait = PATIENCE, stop = null) {
  const signal = stop && AbortSignal.any ? AbortSignal.any([AbortSignal.timeout(wait), stop]) : AbortSignal.timeout(wait);  // older browsers only time out
  const r = await fetch(`${LOCAL}live.json${query}`, { cache: "no-cache", credentials: "omit", signal });
  const answer = r.ok && await r.json();
  if (!isLive(answer)) throw new Error("not live_server.py");
  return answer;
}

/** What the browser says about reading this computer: "granted", "prompt", "denied", or null where it does not tell. Its name changed. */
export async function permission(query = (name) => navigator.permissions.query({ name })) {
  for (const name of ["loopback-network", "local-network-access", "local-network"]) {
    try { return (await query(name)).state; } catch {}
  }
  return null;
}

// QNX answers and decides, and its word reaches whoever reads it: then there is a car to show.
const DECIDES = ["live", "no can"];

/** Which one to open: "own" for the server of this computer, "live" for the desk of the author, or null to stay on the card.
 *  @param local the answer of live_server.py, or null. @param desk the answer of the desk, or null. */
export function choose(local, desk) {
  if (local && local.state !== "off") return "own";
  if (desk && DECIDES.includes(desk.state)) return "live";
  return null;
}

/** What the LIVE mark may say of an answer: "live" when the car measures and QNX decides, "simulated" when the distances or all of
 *  it are made up (--simulate, or a made-up source sent to the desk), and "" when nothing is live or the source is not known yet. */
export function onAir(answer) {
  if (answer?.source?.kind === "simulated") return "simulated";
  return answer?.source?.kind === "recorded" && DECIDES.includes(answer.state) ? "live" : "";
}

/** The three rows of the card, each a tone ("ok", "wait", "idle" or "bad") and a text.
 *  local: an answer, "asking" while there is none yet, or "none". desk: { reached, answer }, or "asking". allowed: from permission(). */
export function rows({ local, desk, allowed }) {
  const page = desk === "asking" ? ["wait", "Looking for the car of the author"]
    : !desk.reached ? ["bad", "No network: this page cannot reach the car of the author"]
    : desk.answer && DECIDES.includes(desk.answer.state) ? ["ok", "Online. The car of the author is on the air"]
    : ["idle", "Online. The car of the author is off the air now"];
  const server = typeof local === "object" ? ["ok", "Running"]
    : local === "asking" ? (allowed === "prompt" ? ["wait", "Your browser asks first: choose Allow"] : ["wait", "Looking on this computer"])
    : allowed === "denied" ? ["bad", "Your browser blocks it. Open the address that the command prints"]
    : allowed === "granted" ? ["bad", "Your browser let us in, but nothing answers here. Start the command below"]
    : ["bad", "Not running on this computer. Start the command below"];
  const said = typeof local === "object" ? local : desk !== "asking" && desk.answer;
  const qnx = said ? [said.state === "live" ? "ok" : "bad", said.note]
    : local === "asking" || desk === "asking" ? ["wait", "Asking"]
    : ["idle", "Nobody to ask: no server here, and nothing on the air"];
  return { page, server, qnx };
}

/** @param local asks live_server.py. @param desk asks the desk: { reached, answer }. @param allowed says what the browser allows.
 *  @param live opens the desk, own the server of this computer, and recorded the last recorded run, or throws. */
export function createCard(root, { local = askLocal, desk, allowed = permission, live, own, recorded }) {
  const $ = (name) => root.querySelector(`[data-part="${name}"]`);
  let turn = 0, looking = false, hurry = () => {};
  const here = () => !root.hidden;

  function say(word, tone = "") {
    $("status").hidden = !word;
    if ($("status").textContent !== word) $("status").textContent = word;
    $("status").dataset.tone = tone;
  }

  function show(now) {
    $("rows").hidden = false;
    for (const [name, [tone, words]] of Object.entries(now)) {
      const row = $(name);
      row.dataset.tone = tone;
      if (row.lastElementChild.textContent !== words) row.lastElementChild.textContent = words;
    }
  }

  // The question to this computer that is still on. A browser may hold it while it asks the person, so the next look waits on the
  // same one instead of asking again, and the desk is asked at its own pace. It is called off when something else is chosen.
  let asking = null, off = null;
  function ask() {
    if (!asking) {
      const mine = off = new AbortController();
      asking = local("", PATIENCE, mine.signal).then((a) => a, () => "none");
      // A question that was called off leaves the newer one alone. One that answers after its look ended wakes the next look.
      asking.then((a) => { if (off === mine) { asking = null; if (choose(typeof a === "object" ? a : null, null)) hurry(); } });
    }
    return asking;
  }
  function callOff() { off?.abort(); off = null; asking = null; }  // what it still answers counts for nobody

  /** One look at both, the rows filling as each answers. It returns what to open as soon as one side has a car: a browser may keep
   *  this computer waiting for the person, and the car of the author does not wait for that. Null when neither has one. */
  function look(mine) {
    const now = { local: "asking", desk: "asking", allowed: null };
    const draw = () => here() && mine === turn && show(rows(now));  // a look that was left draws nothing
    const pick = () => {
      const which = choose(typeof now.local === "object" ? now.local : null, now.desk === "asking" ? null : now.desk.answer);
      return which && { which, answer: which === "own" ? now.local : now.desk.answer };
    };
    draw();
    const asked = ask();
    return new Promise((done) => {
      const heard = () => { draw(); const found = pick(); if (found) done(found); };
      asked.then((a) => { now.local = a; heard(); });
      Promise.all([
        allowed().then((a) => { now.allowed = a; draw(); }, () => {}),
        desk().catch(() => ({ reached: false, answer: null })).then((d) => { now.desk = d; heard(); }),
        Promise.race([asked, new Promise((r) => setTimeout(r, GRACE))]),
      ]).then(async () => {
        now.allowed = await allowed().catch(() => null);  // after its question the browser may have changed its mind
        draw();
        done(pick());
      });
    });
  }

  function rest(word = "Connect live") {
    $("connect").removeAttribute("aria-busy");
    $("connect").textContent = word;
  }

  /** Stops the looking at once: a look that still answers opens nothing, and the button is at rest. */
  function cancel() {
    callOff();
    turn++;
    hurry();
    hurry = () => {};
    looking = false;
    rest();
  }

  /** The button says it is working at once. Then it looks again and again, while the card is there, until something is live. */
  async function connect() {
    if (looking) return hurry();
    const mine = ++turn;
    looking = true;
    say("Looking for the car");
    let found = null;
    for (let tries = 0; tries < TRIES && here() && mine === turn; tries++) {
      $("connect").setAttribute("aria-busy", "true");
      $("connect").textContent = "Connecting";
      found = await look(mine);
      if (found || !here() || mine !== turn) break;
      rest("Look again now");
      say(`Nothing live yet. It looks again every ${AGAIN / 1000} s.`, "unsure");
      if ($("server").dataset.tone === "bad") open(true);
      await new Promise((r) => { hurry = r; setTimeout(r, AGAIN); });
    }
    if (mine !== turn) return;  // cancel() left the button at rest, and a newer look may be on
    looking = false;
    hurry = () => {};
    callOff();  // a question of the browser that is still open must not stay, over the car of the author or after the looking stopped
    rest();
    if (!here()) return;
    if (!found) return say("It stopped looking. Press Connect live to look again.", "unsure");
    say("");
    found.which === "own" ? own(found.answer) : live(found.answer);
  }

  function open(on) {
    $("own").hidden = !on;
    $("mine").setAttribute("aria-expanded", String(on));
  }

  $("connect").addEventListener("click", connect);
  $("mine").addEventListener("click", () => open($("own").hidden));
  $("recorded").addEventListener("click", async () => {
    cancel();
    try {
      await recorded();
    } catch {
      say("No connection. Try again.", "unsure");
    }
  });
  $("copy").addEventListener("click", async () => {
    try {
      await navigator.clipboard.writeText($("command").textContent);
      $("copy").textContent = "Copied";
      setTimeout(() => { $("copy").textContent = "Copy"; }, 2000);
    } catch {
      getSelection().selectAllChildren($("command"));  // the browser does not let it: the text stays marked for the person
    }
  });
  root.hidden = false;
  return { stop: cancel };
}
