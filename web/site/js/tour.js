// tour.js: turns the list of what is real (#tour in index.html) into stops on a line: it builds the line from their names and
// tags, keeps the rest of each text behind a button, and moves with a tap, a swipe or the arrow keys.
// Without it the list reads whole. landing.js opens and closes the dialog; tour.css has the look.

/** The neighbours that share a tag, for the word over the line: [{ tag, from, span }]. */
export const runs = (tags) => tags.reduce((all, tag, i) => {
  if (all.at(-1)?.tag === tag) all.at(-1).span++;
  else all.push({ tag, from: i, span: 1 });
  return all;
}, []);

/** Where a key leads from stop i of n, or null when it is not a key of the line. It does not go round. */
export function keyTo(key, i, n) {
  const to = { ArrowLeft: i - 1, ArrowRight: i + 1, Home: 0, End: n - 1 }[key];
  return to === undefined ? null : Math.max(0, Math.min(n - 1, to));
}

const make = (name, props, ...inside) => {
  const e = Object.assign(document.createElement(name), props);
  e.append(...inside);
  return e;
};

function startTour(tour) {
  const legs = [...tour.children], dialog = tour.closest("dialog"), calm = matchMedia("(prefers-reduced-motion: reduce)");
  const track = make("div", { className: "track", tabIndex: -1 }), line = make("div", { className: "line" });
  let at = 0, going = false, finger = false, quiet;

  line.setAttribute("role", "tablist");
  line.setAttribute("aria-label", "The path of a decision, from the car to the screen");
  line.style.setProperty("--stops", legs.length);
  for (const { tag, from, span } of runs(legs.map((leg) => leg.dataset.tag))) {
    const run = make("span", { className: "run", ariaHidden: "true" }, tag);
    run.dataset.tag = tag;
    run.style.gridColumn = `${from + 1} / span ${span}`;
    run.style.setProperty("--span", span);
    line.append(run);
  }
  const tabs = legs.map((leg, i) => {
    const name = leg.querySelector("h3").textContent, { tag } = leg.dataset, rest = leg.querySelector(".rest");
    const tab = make("button", { type: "button", id: `stop-${i + 1}` }, make("span", { className: "mark" }), name);
    tab.dataset.tag = tag;
    tab.style.gridColumn = i + 1;
    for (const [key, value] of Object.entries({ role: "tab", "aria-label": `${name}, ${tag}`, "aria-controls": `leg-${i + 1}` })) tab.setAttribute(key, value);
    tab.addEventListener("click", () => go(i));

    const more = make("button", { type: "button", className: "pill more" }, "More");
    const open = (yes) => { rest.hidden = !yes; more.textContent = yes ? "Less" : "More"; more.setAttribute("aria-expanded", yes); };
    more.addEventListener("click", () => open(rest.hidden));
    rest.before(make("div", { className: "what" }, leg.querySelector(".kind"), leg.querySelector(".says"), more));
    rest.id = `rest-${i + 1}`;
    more.setAttribute("aria-controls", rest.id);
    leg.id = `leg-${i + 1}`;
    leg.setAttribute("role", "tabpanel");
    leg.setAttribute("aria-labelledby", tab.id);
    leg.close = () => open(false);
    return tab;
  });

  /** Marks stop i as the one on screen. Its neighbours stay in the track, out of reach of Tab and of a screen reader. */
  function mark(i) {
    const held = i !== at && legs[at].contains(document.activeElement);  // before inert lets go of it
    if (i !== at) legs[at].close();
    at = i;
    tabs.forEach((tab, k) => { tab.setAttribute("aria-selected", k === i); tab.tabIndex = k === i ? 0 : -1; legs[k].inert = k !== i; });
    if (held) legs[i].querySelector(".more").focus({ preventScroll: true });
  }
  const far = () => legs[at].getBoundingClientRect().left - track.getBoundingClientRect().left;
  function go(i, behavior = calm.matches ? "instant" : "smooth") {
    mark(i);
    going = true;
    track.scrollTo({ left: track.scrollLeft + far(), behavior });  // also from its own place: it stops the way to another one
    settle();
  }
  /** Once it is quiet: there, or on the way again because the browser left it between two stops. After a finger it waits more:
   *  the browser ends a swipe by itself, and two ways at once make it lose the next tap. */
  function settle() {
    clearTimeout(quiet);
    quiet = setTimeout(() => {
      if (finger) return;
      if (Math.abs(far()) > 1) go(at);
      else going = false;
    }, going ? 120 : 500);
  }

  // A swipe is the scroll of the track: the line follows the finger, but not the way to a stop that was asked for.
  track.addEventListener("scroll", () => {
    settle();
    if (!going && track.clientWidth) mark(Math.round(track.scrollLeft / track.clientWidth));
  }, { passive: true });
  track.addEventListener("touchstart", () => { finger = true; going = false; }, { passive: true });
  for (const end of ["touchend", "touchcancel"]) track.addEventListener(end, (e) => { finger = e.touches.length > 0; settle(); }, { passive: true });
  document.addEventListener("keydown", (e) => {
    const to = !dialog.open || e.altKey || e.ctrlKey || e.metaKey || e.shiftKey ? null : keyTo(e.key, at, legs.length);
    if (to === null) return;
    e.preventDefault();
    const onLine = line.contains(document.activeElement);
    go(to);
    if (onLine) tabs[to].focus({ preventScroll: true });
  });
  // It opens at the first stop: some browsers bring the old scroll back first, and that is not a swipe.
  dialog.addEventListener("close", () => { clearTimeout(quiet); going = true; legs[at].close(); mark(0); });
  new ResizeObserver(() => { if (track.clientWidth) go(at, "instant"); }).observe(track);  // it opens, or the screen turns

  for (const leg of legs) leg.close();
  mark(0);
  line.append(...tabs);
  track.append(...legs);
  tour.append(line, track);
  tour.classList.add("on");
}

if (globalThis.document) startTour(document.getElementById("tour"));
