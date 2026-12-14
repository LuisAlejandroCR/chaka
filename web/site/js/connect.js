// connect.js: the card of Live on the public page, with two tabs: the run recorded on the real boards, and the way to the
// live_server.py of the computer that opened the page. It only reads, from one fixed address; _headers allows no other and the
// server answers no other page. What it gets comes from outside the page, so it is checked whole before anything is shown.
// Differs from viewer.js, which draws the answers once this one has found them.

export const LOCAL = "http://127.0.0.1:8013/";
const AGAIN = 3000, PATIENCE = 30000, SLOW = 1500;  // between two tries; for a browser that asks the person first; and to show the command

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

/** @param recorded what the status says of the run. @param play opens the recorded run, and live the view of this computer. */
export function createCard(root, { recorded, play, live }) {
  const $ = (name) => root.querySelector(`[data-part="${name}"]`);
  const tabs = [...root.querySelectorAll("[role=tab]")], panels = [...root.querySelectorAll("[role=tabpanel]")];
  let at = 0, wanted = false, looking = false, found = false, hurry = () => {};
  const here = () => at === 1 && !found && !root.hidden;

  function say(word, tone = "") {
    if ($("status").textContent !== word) $("status").textContent = word;
    $("status").dataset.tone = tone;
  }

  function pick(i, focus) {
    at = i;
    tabs.forEach((t, n) => { t.setAttribute("aria-selected", String(n === i)); t.tabIndex = n === i ? 0 : -1; });
    panels.forEach((p, n) => { p.hidden = n !== i; });
    $("title").textContent = `${["Recorded", "Live"][i]} from QNX`;
    if (focus) tabs[i].focus();
    if (i === 0) say(recorded);
    else if (wanted) look();
    else say("Not connected");
  }

  function wait() {
    if (!here()) return;
    say("Waiting for QNX", "unsure");
    $("help").hidden = false;
  }

  // One question at a time: a browser that asks the person for permission keeps the first one open until there is an answer.
  async function look() {
    wanted = true;
    if ($("help").hidden) say("Looking for QNX");
    else wait();
    if (looking) return hurry();
    looking = true;
    const slow = setTimeout(wait, SLOW);
    while (here()) {
      found = await askLocal().then(here, () => false);
      if (found) break;
      wait();
      await new Promise((r) => { hurry = r; setTimeout(r, AGAIN); });
    }
    clearTimeout(slow);
    looking = false;
    if (found) live();
  }

  tabs.forEach((t, i) => t.addEventListener("click", () => pick(i)));
  root.querySelector("[role=tablist]").addEventListener("keydown", (e) => {
    const to = { ArrowRight: 1 - at, ArrowLeft: 1 - at, Home: 0, End: 1 }[e.key];
    if (to === undefined) return;
    e.preventDefault();
    pick(to, true);
  });
  $("play").addEventListener("click", play);
  $("connect").addEventListener("click", look);
  $("copy").addEventListener("click", async () => {
    try {
      await navigator.clipboard.writeText($("command").textContent);
      $("copy").textContent = "Copied";
      setTimeout(() => { $("copy").textContent = "Copy"; }, 2000);
    } catch {
      getSelection().selectAllChildren($("command"));  // the browser does not let it: the text stays marked for the person
    }
  });
  pick(0);
  root.hidden = false;
}
