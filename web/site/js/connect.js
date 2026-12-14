// connect.js: the card of Live on the public page. One button, Connect live: the car of the author when it is on (desk.js),
// and its last recorded run when it is off. Under a small link, the way to the live_server.py of the computer that opened the
// page. It only reads, from one fixed address; _headers allows no other and the server answers no other page. What it gets
// comes from outside the page, so it is checked whole before anything is shown. Differs from viewer.js, which draws the answers.

export const LOCAL = "http://127.0.0.1:8013/";
const AGAIN = 3000, PATIENCE = 30000;  // between two tries, and for a browser that asks the person first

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
export async function askLocal(query = "", wait = PATIENCE) {
  const r = await fetch(`${LOCAL}live.json${query}`, { cache: "no-cache", credentials: "omit", signal: AbortSignal.timeout(wait) });
  const answer = r.ok && await r.json();
  if (!isLive(answer)) throw new Error("not live_server.py");
  return answer;
}

/** @param look says if the car of the author is live. @param live opens it, off opens the recorded run or throws, and own the view of this computer. */
export function createCard(root, { look, live, off, own }) {
  const $ = (name) => root.querySelector(`[data-part="${name}"]`);
  let turn = 0, looking = false, found = false, hurry = () => {};
  const here = () => !$("own").hidden && !found && !root.hidden;

  function say(word, tone = "") {
    $("status").hidden = !word;
    if ($("status").textContent !== word) $("status").textContent = word;
    $("status").dataset.tone = tone;
  }

  /** The button says it is working at once, and look() always ends: then it is the car, or the recorded run. */
  async function connect() {
    if ($("connect").getAttribute("aria-busy") === "true") return;
    const mine = ++turn;
    $("connect").setAttribute("aria-busy", "true");
    $("connect").textContent = "Connecting";
    say("Looking for the car");
    const answer = await look();
    if (mine !== turn || root.hidden) return;  // the person went on to something else
    if (answer) return live();
    await off().catch(() => {
      rest();
      say("No connection. Try again.", "unsure");
    });
  }

  function rest() {
    turn++;
    $("connect").removeAttribute("aria-busy");
    $("connect").textContent = "Connect live";
  }

  // One question at a time: a browser that asks the person for permission keeps the first one open until there is an answer.
  async function search() {
    rest();
    say("Looking for QNX");
    if (looking) return hurry();
    looking = true;
    while (here()) {
      found = await askLocal().then(here, () => false);
      if (found || !here()) break;
      say("Waiting for QNX on this computer", "unsure");
      await new Promise((r) => { hurry = r; setTimeout(r, AGAIN); });
    }
    looking = false;
    if (found) own();
  }

  $("connect").addEventListener("click", connect);
  $("mine").addEventListener("click", () => {
    const open = $("own").hidden;
    rest();
    say("");
    $("own").hidden = !open;
    $("mine").setAttribute("aria-expanded", String(open));
  });
  $("search").addEventListener("click", search);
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
}
