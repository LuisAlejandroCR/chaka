#!/usr/bin/env python3
"""check_remote_page.py: drives the car from its own page, in real browsers at the size of an iPhone in landscape, with two
fingers at once. The car is the real firmware on this computer (fake_remote.py). One PASS or FAIL per check.
It also tries the control alone, as the public site will use it: mouse, keyboard, the mirror and the CSP of the site.
Differs from rehearse.py, which types what a phone would send: here the page itself is what is tested.

Usage:  python tools/host/check_remote_page.py [--shots FOLDER] [--only chromium|webkit] [--port 8391]
Needs Playwright with Chromium and WebKit. In Chromium the fingers are real touches; Playwright cannot do two touches in
WebKit, so there they are pointer events. Neither is an iPhone: it has to be tried by hand too. Exit code 0 only if all passed.
"""
import argparse
import json
import math
import os
import re
import subprocess
import sys
import threading
import time
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from playwright.sync_api import sync_playwright

sys.stdout.reconfigure(encoding="utf-8")
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "firmware"))
from join_remote_page import PHOTOS, join, pack, photo  # noqa: E402

LINUX = ["wsl", "-d", "Ubuntu-24.04", "--cd", ROOT, "-e"] if os.name == "nt" else []
PORT, SIZE, SMALL = 8391, {"width": 844, "height": 390}, {"width": 667, "height": 331}
LOW = {"width": 844, "height": 331}  # the same phone with the bars of Safari
MOTORS = re.compile(r"^motors (.+), speed .*, now (-?\d+)/(-?\d+)")
FINGERS = """
window.fingers = {};
if (%s) {  // made-up fingers: the browser does not know them, so their captures are made up too
  Element.prototype.setPointerCapture = function (id) { if (!fingers[id]) throw new DOMException('no finger', 'NotFoundError'); fingers[id].held = this; };
  Element.prototype.hasPointerCapture = function (id) { return Boolean(fingers[id]) && fingers[id].held === this; };
}
window.finger = (kind, id, x, y) => {
  if (kind === 'pointerdown') fingers[id] = { on: document.elementFromPoint(x, y) };
  const on = fingers[id].on;
  if (kind === 'pointerup') delete fingers[id];
  on.dispatchEvent(new PointerEvent(kind, {pointerId: id, clientX: x, clientY: y, bubbles: true, cancelable: true,
                                           pointerType: 'touch', isPrimary: id === 1}));
};"""

LOST = """globalThis.deaf ?? ['pointerup', 'pointercancel', 'lostpointercapture', 'touchend', 'touchcancel'].forEach((name) =>
  window.addEventListener(name, (e) => { if (deaf) e.stopImmediatePropagation(); }, true)); globalThis.deaf = true;"""

# The link goes away, and no new one opens until linkBack().
AWAY = """new Promise((done) => { const Real = WebSocket, send = Real.prototype.send;
  Real.prototype.send = function () { Real.prototype.send = send; globalThis.linkBack = () => { globalThis.WebSocket = Real; };
    globalThis.WebSocket = function () { return { readyState: 0, close() {}, send() {} }; }; this.close(); done(); }; })"""


class Phone:
    """One page, and the fingers on it."""

    def __init__(self, browser, name, size=SIZE):
        self.context = browser.new_context(viewport=size, device_scale_factor=2, has_touch=True,
                                           **({"is_mobile": True} if name == "chromium" else {}))
        self.page, self.errors, self.hosts = self.context.new_page(), [], set()
        self.page.on("pageerror", lambda e: self.errors.append(str(e)))
        self.page.on("request", lambda r: self.hosts.add(urllib.parse.urlparse(r.url).netloc))
        self.page.add_init_script(FINGERS % ("false" if name == "chromium" else "true"))
        self.touches = self.context.new_cdp_session(self.page) if name == "chromium" else None
        self.at, self.sent = {}, []
        self.page.on("websocket", lambda s: s.on("framesent", lambda text: self.sent.append(text)))
        self.page.goto(f"http://localhost:{PORT}/")

    def _send(self, kind, i):
        x, y = self.at[i]
        if self.touches:
            send = {"down": "touchStart", "move": "touchMove", "up": "touchEnd"}[kind]
            points = [i] if kind == "up" else list(self.at)
            self.touches.send("Input.dispatchTouchEvent", {
                "type": send, "touchPoints": [{"x": self.at[k][0], "y": self.at[k][1], "id": k} for k in points]})
        else:
            self.page.evaluate(f"finger('pointer{kind}', {i}, {x}, {y})")

    def place(self, where, fx=0.5, fy=0.5):
        b = self.page.locator(where).bounding_box()
        return b["x"] + b["width"] * fx, b["y"] + b["height"] * fy

    def down(self, i, where, fx=0.5, fy=0.5):
        self.at[i] = self.place(where, fx, fy)
        self._send("down", i)

    def move(self, i, dx, dy, steps=8):
        for _ in range(steps):
            self.at[i] = (self.at[i][0] + dx / steps, self.at[i][1] + dy / steps)
            self._send("move", i)

    def up(self, *which):
        for i in which:
            self._send("up", i)
            del self.at[i]

    def lift(self):
        """Every finger off the glass, also those the page has forgotten."""
        if self.touches and self.at:
            self.touches.send("Input.dispatchTouchEvent", {"type": "touchCancel", "touchPoints": []})
            self.at.clear()
        self.up(*list(self.at))

    def vanish(self, i):
        """The finger leaves and the page is not told."""
        self.js(LOST)
        if self.touches:
            self._send("up", i)
        else:
            self.js(f"delete fingers[{i}]")
        del self.at[i]
        self.page.wait_for_timeout(50)
        self.js("globalThis.deaf = false")

    def tap(self, i, where, fx=0.5, fy=0.5):
        self.down(i, where, fx, fy)
        time.sleep(0.06)
        self.up(i)

    def js(self, what):
        return self.page.evaluate(what)

    def text(self, where):
        return self.page.locator(where).text_content()

    def shown(self, where):
        return self.js(f"getComputedStyle(document.querySelector('{where}')).visibility") == "visible"

    def has(self, where, name):
        return self.js(f"document.querySelector('{where}').classList.contains('{name}')")

    def now(self, where):
        return int(self.page.locator(where).get_attribute("aria-valuenow"))

    def glows(self):
        return self.has(".rc-brake-well", "is-prompt")

    def boxes(self):
        return [self.page.locator(w).bounding_box() for w in (".rc-wheel", ".rc-brake-well", ".rc-accel-well", ".rc-give")]

    def gear(self, letter):
        """The right thumb on the brake, the left one on the lever."""
        self.down(1, ".rc-brake", 0.5, 0.7)
        time.sleep(0.5)
        self.tap(2, f"[data-gear={letter}]")
        time.sleep(0.3)
        self.up(1)


    def steering(self):
        """What the wheel shows, in the units of what is sent."""
        return round(float(re.search(r"-?[\d.]+", self.js("document.querySelector('.rc-rotor').style.transform"))[0]) / 1.1)

    def dressed(self):
        return all(self.has(".rc", "has-" + piece) for piece in PHOTOS)


class Check:
    def __init__(self, name, shots):
        self.name, self.shots, self.failed, self.n = name, shots, 0, 0

    def __call__(self, ok, what):
        print(f"{'PASS' if ok else 'FAIL'}  {self.name:<9} {what}", flush=True)
        self.failed += not ok

    def do(self, line):
        urllib.request.urlopen(f"http://127.0.0.1:{PORT}/do?{urllib.parse.quote(line)}").read()

    def road(self, mm):
        """What both sensors see. With one alone the car is let go slowly (row 11 of manual_drive.h), and that is another case."""
        self.do(f"laser {mm}")
        self.do(f"ultra {mm}")

    def said(self, since=0):
        return json.load(urllib.request.urlopen(f"http://127.0.0.1:{PORT}/said?{since}"))

    def mark(self):
        return len(self.said())

    def wait(self, test, seconds=4):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if test():
                return True
            time.sleep(0.05)
        return False

    def motors(self, want, since=None, seconds=4):
        """The car says, in a line newer than this call, that its motors do this. want gets (state, left, right)."""
        mark = self.mark() if since is None else since

        def found():
            m = [m for m in map(MOTORS.match, self.said(mark)) if m]
            return m and want(m[-1][1], int(m[-1][2]), int(m[-1][3]))
        return self.wait(found, seconds)

    def when(self, mark, what):
        """On the clock of the car, in ms: the first line that says this."""
        for line in self.said(mark):
            m = re.match(r"at (\d+) " + what, line)
            if m:
                return int(m[1])
        return None

    def shot(self, phone, what):
        self.n += 1
        if self.shots:
            phone.page.screenshot(path=os.path.join(self.shots, f"{self.name}-{self.n}-{what}.png"))


def drive(browser, name, shots, car):
    c = Check(name, shots)
    c.do("qnx driver")
    p = Phone(browser, name)
    c(c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.shown(".rc-shifter")), "it connects, and standing still it shows the lever")
    c(p.text(".rc-title") == "DRIVER" and p.text(".rc-cause") == "Tap the brake to hold the car", "DRIVER, and how to start: " + p.text(".rc-cause"))
    c(p.glows(), "the brake glows: it has to be held")
    c.shot(p, "parked")
    places = p.boxes()

    p.down(1, ".rc-accel", 0.5, 0.2)
    c(c.motors(lambda s, l, r: (l, r) == (0, 0)), "row 1: in P the throttle moves nothing")
    p.up(1)
    p.tap(2, "[data-gear=D]")
    time.sleep(0.5)
    c(p.text(".rc-letter") == "P" and c.when(0, "gear P stays"), "the lever without the brake: the car refuses and it stays in P")
    c("Hold the brake" in p.text(".rc-cause"), "and the page says why: " + p.text(".rc-cause"))
    c([(round(b["width"]), round(b["height"])) for b in places] == [(232, 232), (96, 102), (78, 214), (210, 40)],
      "the sizes of the design: wheel, brake, throttle and button")
    p.gear("D")
    c(c.wait(lambda: p.text(".rc-letter") == "D"), "brake and lever with two fingers: D")
    c.shot(p, "in-d")
    seen = p.js("""new Promise((done) => { const lever = document.querySelector('.rc-shifter'), seen = [], start = performance.now();
      (function look() { const at = performance.now() - start; seen.push([at, +getComputedStyle(lever).opacity]);
        at < 2600 ? requestAnimationFrame(look) : done(seen); })(); })""")
    faint = [at for at, o in seen if 0.1 < o < 0.7]
    c(faint and not p.shown(".rc-shifter") and p.shown(".rc-pill"),
      f"in D, standing still, the lever turns faint and then it is gone ({len(faint)} frames on the way)")
    p.down(1, ".rc-brake", 0.5, 0.7)
    c(c.wait(lambda: p.shown(".rc-shifter"), 1), "the brake brings it back: the gear comes next")
    p.up(1)
    c(c.wait(lambda: not p.shown(".rc-shifter"), 3), "and without the brake it goes again")

    p.tap(3, ".rc-plus", 0.8)
    p.down(1, ".rc-accel", 0.5, 0.42)
    p.down(2, ".rc-wheel", 0.1, 0.5)
    p.move(2, 40, -10)
    c(c.motors(lambda s, l, r: s == "driven by hand" and 0 < r < l),
      "row 2: throttle and wheel with two fingers: turned to the right, the left side is the faster one")
    steer, gas = p.now(".rc-rotor"), p.now(".rc-accel")
    c(p.text(".rc-level") == "2", "the paddle: speed 2, in the centre of the wheel")
    c(c.wait(lambda: not p.shown(".rc-shifter") and p.shown(".rc-pill"), 1), "moving: the lever is gone and only the letter stays")
    c(p.boxes() == places, "and the wheel, the pedals and the button did not move")
    c(p.has(".rc-give", "is-off"), "moving in D, the button to give the car is off")
    hit = p.js("(()=>{const b=document.querySelector('.rc-shifter').getBoundingClientRect();"
               "return !document.elementFromPoint(b.x+b.width*.8,b.y+b.height*.5).closest('.rc-shifter')})()")
    p.tap(3, ".rc-shifter", 0.85, 0.4)
    time.sleep(0.4)
    c(hit and p.text(".rc-letter") == "D" and (p.now(".rc-accel"), p.now(".rc-rotor")) == (gas, steer),
      f"a finger where the lever was touches nothing (throttle {gas} %, wheel {steer} %)")
    c.shot(p, "driving")

    mark = c.mark()
    p.up(1, 2)
    c(p.now(".rc-accel") == 0 and c.wait(lambda: p.now(".rc-rotor") == 0, 0.8), "the wheel goes back to the centre, and the throttle to zero")
    c(not p.shown(".rc-shifter"), "row 3: released, it slows down, and the lever is not back yet")
    c(c.wait(lambda: p.shown(".rc-shifter")) and c.when(mark, "motors stopped") is not None, "it is back once the car stands still")

    p.down(1, ".rc-accel", 0.5, 0.1)
    c.motors(lambda s, l, r: l > 0)
    p.down(2, ".rc-brake", 0.5, 0.7)
    mark = c.mark()
    c(c.motors(lambda s, l, r: (l, r) == (0, 0), mark), "row 4: the brake stops it with the throttle still pressed")
    p.up(2)
    c.motors(lambda s, l, r: l > 0)
    time.sleep(6)
    c(p.now(".rc-accel") > 80 and c.motors(lambda s, l, r: l > 0), "a thumb that rests on the throttle for six seconds without moving still drives")
    mark = c.mark()
    p.vanish(1)
    c(c.wait(lambda: p.now(".rc-accel") == 0, 0.5) and c.wait(lambda: c.when(mark, "motors stopped") is not None),
      "and one that left without the page being told does not")
    p.down(1, ".rc-accel", 0.5, 0.1)
    c(c.motors(lambda s, l, r: l > 0), "and the next one drives")

    c.road(100)
    c(c.wait(lambda: p.text(".rc-title") == "STOP") and c.motors(lambda s, l, r: (l, r) == (0, 0)), "row 7: an obstacle: STOP")
    c(p.page.locator(".rc-lock").is_visible() and not p.has(".rc-pct", "is-shown"), "the throttle is locked")
    c(c.wait(lambda: p.shown(".rc-shifter")) and p.has("[data-gear=R]", "is-suggested") and p.text(".rc-cause") == "Obstacle ahead · brake, then R",
      "the lever is back with R suggested: " + p.text(".rc-cause"))
    c(p.glows() and not p.has(".rc-brake", "is-pressed"), "and the brake glows as a request, not as if a thumb were on it")
    c.shot(p, "stop")
    c.road(900)
    c.wait(lambda: p.text(".rc-title") == "DRIVER")
    mark = c.mark()
    c(not c.wait(lambda: any(m and int(m[2]) for m in map(MOTORS.match, c.said(mark))), 0.8) and p.now(".rc-accel") == 0,
      "the obstacle left and the thumb is still on the throttle: nothing moves until it touches again")
    c.road(100)
    c.wait(lambda: p.text(".rc-title") == "STOP" and p.shown(".rc-shifter"))
    p.up(1)
    p.gear("R")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(c.motors(lambda s, l, r: l < 0 and r < 0), "and R gets out")
    c(p.text(".rc-cause") == "Reverse manual control", "in R it says so: " + p.text(".rc-cause"))
    time.sleep(2.2)
    c(p.shown(".rc-shifter") and not p.shown(".rc-pill") and p.now(".rc-accel") > 0, "and in R the lever stays, also while the car moves")
    c.road(900)
    c(p.has(".rc-give", "is-off"), "moving, the button is off")
    p.up(1)
    p.gear("D")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c.wait(lambda: p.shown(".rc-pill"), 1)
    p.tap(3, ".rc-pill")
    c(c.wait(lambda: p.shown(".rc-shifter"), 0.3) and p.now(".rc-accel") == 0 and c.motors(lambda s, l, r: (l, r) == (0, 0)),
      "the pill brings the lever and lets go of the throttle, with the thumb still on it: the car stops")
    p.up(1)
    c(c.wait(lambda: p.text(".rc-cause") == "Tap the brake to hold the car", 2) and p.has(".rc-give", "is-off"),
      "S5: standing still in D with no brake, it says how to hold the car, and the button is off")
    mark = c.mark()
    p.tap(1, ".rc-give")
    said = c.wait(lambda: p.text(".rc-cause") == "Brake first", 1)
    time.sleep(0.8)
    c(said and p.text(".rc-title") == "DRIVER" and not any(line.startswith("driver:") for line in c.said(mark)), "S4: pressed without the brake: Brake first")
    p.tap(1, ".rc-brake", 0.5, 0.7)
    c(c.wait(lambda: not p.has(".rc-give", "is-off") and p.text(".rc-cause") == "Manual control", 2.5), "with HOLD, the button is lit and the message is gone")
    c(p.boxes() == places, "after all this, the wheel, the pedals and the button did not move")

    p.tap(1, ".rc-give")
    c(c.wait(lambda: p.text(".rc-title") == "AUTO"), "row 8: the button asks QNX, and QNX gives the car to the autopilot")
    time.sleep(0.4)
    c(not p.shown(".rc-shifter") and p.text(".rc-letter") == "D" and p.text(".rc-give") == "Autopilot active", "AUTO: in D, with no lever")
    c.shot(p, "auto")
    p.down(1, ".rc-wheel", 0.1, 0.5)
    c(c.wait(lambda: p.text(".rc-title") == "DRIVER"), "row 5: a finger on the wheel takes the car")
    p.up(1)
    c.wait(lambda: p.shown(".rc-shifter"))
    for what, where in (("the throttle", ".rc-accel"), ("the lever", "[data-gear=R]"), ("a paddle", ".rc-minus")):
        time.sleep(1.2)
        c.wait(lambda: not p.has(".rc-give", "is-off"))
        p.tap(3, ".rc-give")
        c.wait(lambda: p.text(".rc-title") == "AUTO") and c.motors(lambda s, l, r: s == "running")
        c.road(100)
        c.do("qnx stop")
        c.wait(lambda: p.text(".rc-title") == "STOP" and p.shown(".rc-shifter"))
        mark = c.mark()
        p.down(1, where, 0.2 if where == ".rc-minus" else 0.5)
        took = c.wait(lambda: any("takes the control, from the phone" in line for line in c.said(mark)), 2)
        c.road(900)
        c.do("qnx auto")
        time.sleep(1)
        c.wait(lambda: p.text(".rc-title") == "DRIVER")
        c(took and c.motors(lambda s, l, r: (l, r) == (0, 0)) and not any("motors running" in line for line in c.said(mark)),
          f"row 5: in STOP with the autopilot in charge, a finger on {what} takes the car, and nothing moves when the obstacle leaves")
        if where == ".rc-accel":
            p.up(1)
            p.down(1, where, 0.5, 0.3)
            c(c.motors(lambda s, l, r: s == "driven by hand" and l > 0), "and released and touched again, the throttle drives")
        p.up(1)
        c.motors(lambda s, l, r: (l, r) == (0, 0))
    c.do("qnx takeover")
    c(c.wait(lambda: p.text(".rc-title") == "TAKE OVER" and p.shown(".rc-count") and not p.shown(".rc-shifter") and not p.shown(".rc-pill")),
      "TAKE OVER: the ring takes the centre")
    time.sleep(0.5)
    c.shot(p, "take-over")
    p.tap(1, ".rc-brake", 0.5, 0.7)
    c(c.wait(lambda: p.text(".rc-title") == "DRIVER"), "row 5: the brake answers the warning")
    time.sleep(2)  # the car asks for the wheel a little longer, and that would answer the next one
    c.do("qnx nobody")
    c(c.wait(lambda: p.text(".rc-cause") == "Nobody took over · touch any control"), "a warning with no answer: Nobody took over")
    c.shot(p, "nobody")
    p.tap(1, ".rc-wheel", 0.1, 0.5)
    c(c.wait(lambda: "Nobody" not in p.text(".rc-cause")), "and any control answers it")
    c.do("qnx driver")
    c.do("qnx off")
    c(c.wait(lambda: p.text(".rc-title") == "UNSURE"), "no QNX: UNSURE, " + p.text(".rc-cause"))
    c.wait(lambda: p.shown(".rc-shifter"))
    p.gear("D")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(c.motors(lambda s, l, r: l > 0 and r > 0), "row 2: and the person still drives")
    c.shot(p, "unsure")
    c.do("qnx on")

    second = Phone(browser, name, SMALL)
    c(c.wait(lambda: second.text(".rc-link-text") == "Watching"), "a second phone only watches")
    second.down(1, ".rc-brake", 0.5, 0.7)
    second.tap(2, ".rc-give")
    time.sleep(0.4)
    c(c.motors(lambda s, l, r: l > 0 and r > 0) and not second.has(".rc-brake", "is-pressed"), "and its brake, its lever and its button do nothing")
    c.shot(second, "second-phone-small")
    c(not second.errors, f"no error in the second page {second.errors}")
    second.context.close()

    mark = c.mark()
    p.js("Object.defineProperty(document, 'hidden', {configurable: true, get: () => true});"
         "document.dispatchEvent(new Event('visibilitychange'))")
    c(c.wait(lambda: c.when(mark, "motors stopped") is not None), "row 6: hidden or locked: the car stops")
    gone, stopped = c.when(mark, "phone gone"), c.when(mark, "motors stopped")
    c(gone is not None and stopped - gone < 50, f"and at once, because the page says goodbye ({stopped - (gone or 0)} ms)")
    p.js("delete document.hidden; document.dispatchEvent(new Event('visibilitychange'))")
    c(c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.text(".rc-letter") == "P"), "it comes back in P")
    c(p.now(".rc-accel") == 0, "with the throttle released, whatever the thumb does")
    for _ in range(4):  # on a busy computer the page is late and the car refuses the gear: without this, nothing would turn to stop
        p.lift()
        c.wait(lambda: p.shown(".rc-shifter"))
        p.gear("D")
        p.down(1, ".rc-accel", 0.5, 0.3)
        if c.motors(lambda s, l, r: l > 0):
            break
    mark = c.mark()
    p.page.set_viewport_size({"width": SIZE["height"], "height": SIZE["width"]})
    stops = c.wait(lambda: c.when(mark, "motors stopped") is not None)
    c(stops and p.page.locator(".rc-upright").is_visible(), "row 6: turned upright: the car stops and the page asks to turn it")
    c.shot(p, "upright")
    p.page.set_viewport_size(SIZE)
    c(c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.text(".rc-letter") == "P"), "and sideways again it comes back, in P")

    p.lift()
    c.wait(lambda: p.shown(".rc-shifter"))
    p.gear("D")
    c.wait(lambda: p.text(".rc-letter") == "D")
    p.page.keyboard.down("ArrowUp")
    p.page.keyboard.down("ArrowLeft")
    c(c.motors(lambda s, l, r: 0 <= l < r), "the keyboard drives too: throttle and to the left")
    p.page.keyboard.down(" ")
    c(c.motors(lambda s, l, r: (l, r) == (0, 0)) and p.has(".rc-brake", "is-pressed"), "and space brakes")
    for key in ("ArrowUp", "ArrowLeft", " "):
        p.page.keyboard.up(key)
    c(p.now(".rc-accel") == 0 and p.has(".rc-hold", "is-visible") and p.now(".rc-rotor") < -10, "released, the car stands still: HOLD, and the wheel where it was")

    if p.touches:  # only Chromium counts them
        count = lambda: {m["name"]: m["value"] for m in p.touches.send("Performance.getMetrics")["metrics"]}["LayoutCount"]
        p.touches.send("Performance.enable")
        p.down(2, ".rc-wheel", 0.1, 0.5)
        p.page.wait_for_timeout(300)
        before, was = count(), p.now(".rc-rotor")
        p.move(2, 0, -60, 30)
        c(count() - before <= 1 and p.now(".rc-rotor") > was + 40, f"the wheel turns with no layout ({count() - before} in 30 moves)")
        p.down(1, ".rc-accel", 0.5, 0.3)
        p.page.wait_for_timeout(700)
        before = count()
        p.up(2)
        p.page.wait_for_timeout(700)
        c(count() - before <= 1 and p.now(".rc-rotor") == 0, f"and goes back with none ({count() - before} in half a second)")
        p.up(1)

    style = p.js("(()=>{const s=getComputedStyle(document.querySelector('.rc-rotor'));"
                 "return [s.touchAction, s.userSelect || s.webkitUserSelect]})()")
    stopped = p.js("['touchstart','gesturestart','dblclick','selectstart','contextmenu'].every(n =>"
                   "!document.querySelector('.rc-wheel').dispatchEvent(new Event(n, {bubbles: true, cancelable: true})))")
    c(style[1] == "none" and style[0] in ("none", "auto") and stopped, "no zoom, no scroll, no text selection")
    c(p.hosts == {f"localhost:{PORT}"}, f"nothing comes from anywhere else: {sorted(p.hosts)}")
    c(not p.errors, f"no error in the page {p.errors}")

    car.stdin.close()  # the car goes away without a word
    car.wait(10)
    c(c.wait(lambda: p.text(".rc-cause") == "Looking for the car" and p.text(".rc-link-text") == "Offline") and
      not p.has(".rc-brake-well", "is-prompt") and p.has(".rc-give", "is-off"), "no car: Offline, and nothing is lit")
    p.down(1, ".rc-brake")
    c(not p.has(".rc-brake", "is-pressed"), "and nothing answers to a finger")
    c.shot(p, "offline")
    p.context.close()
    return c.failed


LIT = ".rc-hold"


def hold(browser, name, shots):
    """The brake that stays pressed, row by row, and the wheel that stays where it is left."""
    c = Check(name, shots)
    c.do("qnx driver")
    c.road(900)
    p = Phone(browser, name)
    lit = lambda: p.has(LIT, "is-visible")
    still = lambda s, l, r: (l, r) == (0, 0)
    c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.dressed())
    time.sleep(0.4)
    c(not lit() and not p.has(".rc-brake", "is-pressed"), "HOLD: off until somebody brakes")

    p.tap(1, ".rc-brake", 0.5, 0.7)
    c(lit() and p.has(".rc-brake", "is-pressed") and p.page.locator(".rc-brake").get_attribute("aria-pressed") == "true",
      "H2: standing still, one tap on the brake: HOLD, and the brake is drawn pressed with no finger on it")
    c(p.text(".rc-said") == "Hold: the brake stays pressed" and p.text(".rc-cause") == "Choose a gear",
      f"and it says so, also to a screen reader: {p.text('.rc-said')} / {p.text('.rc-cause')}")
    c.shot(p, "hold")
    mark, seen = c.mark(), []
    for letter in "RNDP":
        p.tap(2, f"[data-gear={letter}]")
        seen.append(c.wait(lambda: p.text(".rc-letter") == letter, 1) and lit())
    c(all(seen) and c.when(mark, "gear . stays") is None, "H3: with HOLD, R, N, D and P with one finger, and the car refuses none")

    p.down(1, ".rc-accel", 0.5, 0.3)
    c(c.motors(still) and lit(), "H4: in P the throttle does not let HOLD go")
    p.up(1)
    p.tap(2, "[data-gear=N]")
    c.wait(lambda: p.text(".rc-letter") == "N")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(c.motors(still) and lit(), "H4: nor in N")
    p.up(1)
    for letter, way in (("R", -1), ("D", 1)):
        p.tap(2, f"[data-gear={letter}]")
        c.wait(lambda: p.text(".rc-letter") == letter)
        p.down(1, ".rc-accel", 0.5, 0.3)
        off = not lit() and not p.has(".rc-brake", "is-pressed")
        c(off and c.motors(lambda s, l, r: l * way > 0 and r * way > 0), f"H4: in {letter} the throttle lets HOLD go at once, and the car moves")
        if letter == "R":
            p.up(1)
            p.down(1, ".rc-brake", 0.5, 0.7)
            c(not lit(), "H1: braking, HOLD is not on while the car still rolls")
            c(c.wait(lit, 1), "H1: and it is once the car stands still")
            p.up(1)
            time.sleep(0.2)
            c(lit() and c.motors(still), "H1: the finger leaves and the brake stays")

    mark = c.mark()  # in D, with the thumb still on the throttle
    p.tap(2, ".rc-brake", 0.5, 0.7)
    c(not lit() and c.motors(lambda s, l, r: l > 0, mark) and not lit(), "H5: a short press while it moves is not HOLD: the car goes on")
    p.up(1)

    c.wait(lambda: not p.page.locator(".rc-pill").is_visible() or p.shown(".rc-shifter"))
    time.sleep(0.6)
    p.down(1, ".rc-accel", 0.5, 0.3)
    c.motors(lambda s, l, r: l > 0)
    c.road(100)
    c(c.wait(lambda: p.text(".rc-title") == "STOP") and not c.wait(lit, 0.8), "H7: an obstacle stops the car, and HOLD stays off")
    p.up(1)
    p.tap(1, ".rc-brake", 0.5, 0.7)
    c(lit() and c.wait(lambda: p.text(".rc-cause") == "Stopped by an obstacle · shift to R") and p.has("[data-gear=R]", "is-suggested"),
      "H7: then the brake: HOLD, and R is still the one to choose: " + p.text(".rc-cause"))
    mark = c.mark()
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(c.wait(lambda: p.text(".rc-title") == "STOP") and not any(m and int(m[2]) for m in map(MOTORS.match, c.said(mark))),
      "H7: the throttle in D lets it go, and the car does not move: STOP again")
    p.up(1)
    p.tap(1, ".rc-brake", 0.5, 0.7)
    p.tap(1, "[data-gear=R]")
    c.wait(lambda: p.text(".rc-letter") == "R")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(not lit() and c.motors(lambda s, l, r: l < 0 and r < 0), "H7: R, with one finger, and out")
    p.up(1)
    c.road(900)

    # H6: each way of losing it, and it does not come back by itself.
    def again():
        p.lift()
        c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.text(".rc-title") == "DRIVER" and p.shown(".rc-shifter"))
        c.motors(still)
        time.sleep(0.4)
        p.tap(1, ".rc-brake", 0.5, 0.7)
        return lit()

    on = again()
    p.js("Object.defineProperty(document, 'hidden', {configurable: true, get: () => true});"
         "document.dispatchEvent(new Event('visibilitychange'))")
    off = c.wait(lambda: not lit())
    p.js("delete document.hidden; document.dispatchEvent(new Event('visibilitychange'))")
    c(on and off and c.wait(lambda: p.text(".rc-link-text") == "Connected") and not c.wait(lit, 0.6), "H6: the phone is hidden or lost: HOLD is off, also when it comes back")
    on = again()
    p.page.set_viewport_size({"width": SIZE["height"], "height": SIZE["width"]})
    off = c.wait(lambda: not lit())
    p.page.set_viewport_size(SIZE)
    c(on and off and c.wait(lambda: p.text(".rc-link-text") == "Connected") and not c.wait(lit, 0.6), "H6: turned upright: the same")
    on = again()
    p.down(1, ".rc-wheel", 0.5, 0.06)
    p.move(1, 50, 0)
    p.up(1)
    turned = p.steering()
    p.tap(1, ".rc-give")
    c(on and turned > 20 and c.wait(lambda: p.text(".rc-title") == "AUTO") and not lit() and p.steering() == 0,
      f"H6: given to the autopilot with HOLD on and the wheel at {turned} %: both are let go first")
    c(not c.wait(lambda: p.text(".rc-title") != "AUTO", 1), "H6: so the car stays in AUTO")
    c.do("qnx takeover")
    c(c.wait(lambda: p.text(".rc-title") == "TAKE OVER") and not lit(), "H6: and in TAKE OVER there is none")
    c.do("qnx driver")
    on = again() and not p.tap(2, "[data-gear=D]") and c.wait(lambda: p.text(".rc-letter") == "D") and lit()
    p.js("(() => { const end = performance.now() + 700; while (performance.now() < end); })()")
    c(on and c.wait(lambda: p.text(".rc-letter") == "P" and not lit()), "H6: the phone is silent for a moment: the car goes to P by itself, and HOLD is off")
    on = again()
    second = Phone(browser, name, SMALL)
    c.wait(lambda: second.text(".rc-link-text") == "Watching")
    c(on and lit() and not second.has(LIT, "is-visible"), "H6: a second phone that watches changes nothing")
    p.js("Object.defineProperty(document, 'hidden', {configurable: true, get: () => true});"
         "document.dispatchEvent(new Event('visibilitychange'))")
    c.wait(lambda: second.text(".rc-link-text") == "Connected")
    c(not second.has(LIT, "is-visible") and not c.wait(lambda: second.has(LIT, "is-visible"), 0.5), "H6: and when it gets the car, it starts without HOLD")
    p.js("delete document.hidden; document.dispatchEvent(new Event('visibilitychange'))")
    c.wait(lambda: p.text(".rc-link-text") == "Watching")
    c(not lit(), "H6: the first one, that now watches, has none either")
    second.context.close()

    again()
    p.down(1, ".rc-wheel", 0.5, 0.06)
    p.move(1, 60, 0)
    p.up(1)
    left = p.steering()
    time.sleep(0.8)
    c(left > 25 and p.steering() == left == p.now(".rc-rotor"), f"the wheel stays where it is left while the car stands still ({left} %)")
    p.tap(2, "[data-gear=D]")
    c.wait(lambda: p.text(".rc-letter") == "D")
    mark = c.mark()
    p.js("""window.way = []; (function look() { const r = document.querySelector('.rc-rotor');
      way.push([performance.now(), parseFloat(r.style.transform.slice(7)) / 1.1, +r.getAttribute('aria-valuenow')]); way.length < 600 && requestAnimationFrame(look); })()""")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(c.motors(lambda s, l, r: 0 < l == r, mark), "and when the car moves with no finger on it, it goes back to the centre")
    way = p.js("way")
    start, end = [t for t, d, _ in way if abs(d - way[0][1]) < 0.01][-1], [t for t, d, _ in way if d == 0][0]
    c(400 <= end - start <= 650 and len({round(d, 1) for _, d, _ in way}) > 8 and all(abs(d - n) <= 0.51 for _, d, n in way),
      f"in half a second ({round(end - start)} ms), and what is sent is what it shows on the way")
    p.down(2, ".rc-wheel", 0.08, 0.5)
    p.move(2, 0, -50)
    kept = p.steering()
    time.sleep(0.8)
    c(kept > 20 and p.steering() == kept, f"with a finger on it, it stays also while the car moves ({kept} %)")
    p.up(1, 2)
    c(not p.errors, f"no error in the page {p.errors}")
    p.context.close()
    return c.failed


def pressed_before(browser, name, shots):
    """A thumb that was already there: on the throttle when the lever moves, and on the brake when the page finds the car again."""
    c = Check(name, shots)
    c.do("qnx driver")
    c.do("ultra 900")
    c.road(900)
    p = Phone(browser, name)
    c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.dressed())
    title, letter = lambda: p.text(".rc-title"), lambda: p.text(".rc-letter")
    still, runs = lambda s, l, r: (l, r) == (0, 0), lambda s, l, r: s == "running" and l > 0 and r > 0

    c.wait(lambda: title() == "DRIVER" and p.shown(".rc-shifter"))
    time.sleep(0.4)
    p.tap(1, ".rc-brake", 0.5, 0.7)
    c.wait(lambda: p.has(LIT, "is-visible"))
    p.down(1, ".rc-accel", 0.5, 0.2)
    mark = c.mark()
    p.tap(2, "[data-gear=D]")
    why = c.wait(lambda: p.text(".rc-cause") == "Release the throttle to move the lever", 1)
    time.sleep(0.8)
    c(why and letter() == "P" and c.motors(still) and not any("driven by hand" in line for line in c.said(mark)),
      "gear: HOLD in P and a thumb on the throttle: the lever says no, why, and no wheel moves")
    p.up(1)
    p.tap(2, "[data-gear=D]")
    c(c.wait(lambda: letter() == "D") and p.has(LIT, "is-visible") and c.motors(still), "gear: without that thumb it goes to D, and the car waits")

    def give():
        p.lift()
        c.wait(lambda: p.text(".rc-link-text") == "Connected" and title() == "DRIVER" and p.shown(".rc-shifter"))
        for _ in range(3):  # for a while after a hand took it, the car still asks QNX for the person
            p.tap(1, ".rc-brake", 0.5, 0.7)
            c.wait(lambda: p.has(LIT, "is-visible") and not p.has(".rc-give", "is-off"), 1.5)
            p.tap(1, ".rc-give")
            if c.wait(lambda: title() == "AUTO", 2.5):
                break
        return c.motors(runs)

    def away(what):
        """In AUTO, with no link, this happens; then the link comes back."""
        auto = give()
        p.js(AWAY)
        off = c.wait(lambda: p.text(".rc-link-text") == "Offline", 1)
        time.sleep(0.5)
        what()
        time.sleep(0.5)
        ran = c.motors(runs) and not p.has(".rc-brake", "is-pressed")
        sent = len(p.sent)
        p.js("linkBack()")
        return auto and off and ran, sent
    brakes = lambda sent: any(re.match(r"c 0 -?\d+ 1 2 ", m) for m in p.sent[sent:])  # 2: a finger, alone on the brake
    back = lambda: c.wait(lambda: p.text(".rc-link-text") == "Connected")

    ok, sent = away(lambda: p.down(1, ".rc-brake", 0.5, 0.7))
    c(ok and c.wait(lambda: title() == "DRIVER") and c.motors(still) and brakes(sent) and p.has(".rc-brake", "is-pressed"),
      "brake: pressed while the page looks for the car, and kept: in AUTO, it stops the car as soon as the link is back")
    p.js(AWAY)
    c.wait(lambda: p.text(".rc-link-text") == "Offline", 1)
    loose = not p.has(".rc-brake", "is-pressed")
    sent = len(p.sent)
    p.js("linkBack()")
    c(loose and back() and c.wait(lambda: brakes(sent) and p.has(".rc-brake", "is-pressed"), 2), "brake: pressed before the link went away, it still counts after")
    p.up(1)
    c(c.wait(lambda: p.sent[-1].split()[4] == "0", 1), "brake: and when the thumb leaves, no finger is told")

    ok, sent = away(lambda: p.tap(1, ".rc-brake", 0.5, 0.7))
    c(ok and back() and not c.wait(lambda: title() != "AUTO", 1.5) and not brakes(sent), "brake: let go before the link is back: the autopilot goes on")
    ok, sent = away(lambda: p.down(1, ".rc-accel", 0.5, 0.2))
    c(ok and back() and not c.wait(lambda: title() != "AUTO", 1.5) and all(m.startswith("c 0 0 0 0 ") for m in p.sent[sent:]),
      "throttle: the same thumb there does not count: it has to be touched again")
    p.up(1)
    ok, sent = away(lambda: p.page.keyboard.down(" "))
    back()
    p.page.keyboard.down(" ")  # a key that is down repeats itself
    c(ok and c.wait(lambda: title() == "DRIVER", 2) and c.motors(still) and brakes(sent), "brake: the space key, kept down, counts again too")
    p.page.keyboard.up(" ")
    c(not p.errors, f"no error in the page {p.errors}")
    p.context.close()
    return c.failed


def paddles(browser, name, shots):
    """The paddles change the top speed in D and nowhere else."""
    c = Check(name, shots)
    c.do("qnx driver")
    c.road(900)
    p = Phone(browser, name)
    level, off = lambda: p.text(".rc-level"), lambda: p.has(".rc-plus", "is-off") and p.has(".rc-minus", "is-off")
    turns = lambda pct: c.motors(lambda s, l, r: (l, r) == (pct, pct))
    c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.dressed())
    time.sleep(0.4)
    p.tap(1, ".rc-brake", 0.5, 0.7)
    seen = []
    for letter in "NPR":
        p.tap(2, f"[data-gear={letter}]")
        c.wait(lambda: p.text(".rc-letter") == letter)
        p.tap(1, ".rc-plus")
        p.page.keyboard.press("3")
        seen.append((level(), off(), p.page.locator(".rc-plus").get_attribute("aria-disabled")))
    c(seen == [("1", True, "true")] * 3, f"paddles: in N, P and R they are dimmed and change nothing {seen}")
    c.shot(p, "paddles-off")
    p.down(1, ".rc-accel", 0.5, 0.01)
    c(turns(-40), "paddles: R with the throttle to the floor is speed 1")
    p.tap(2, ".rc-plus")
    c(level() == "1" and turns(-40), "paddles: and one more press while it goes back changes nothing")
    p.up(1)
    p.gear("D")
    c(c.wait(lambda: p.text(".rc-letter") == "D") and level() == "1" and not off(), "paddles: in D they are lit, and it starts at 1")
    p.down(1, ".rc-accel", 0.5, 0.01)
    up = [turns(40)]
    for pct in (60, 80):
        p.tap(2, ".rc-plus")
        up.append(turns(pct))
    c(all(up) and level() == "3", f"paddles: in D, with the throttle to the floor, 40, 60 and 80 % {up}")
    p.up(1)
    for letter in "RD":
        p.down(1, ".rc-brake", 0.5, 0.7)
        c.wait(lambda: p.has(LIT, "is-visible"))
        p.up(1)
        p.tap(2, f"[data-gear={letter}]")
        c.wait(lambda: p.text(".rc-letter") == letter)
        p.down(1, ".rc-accel", 0.5, 0.01)
        way = -40 if letter == "R" else 40
        c(level() == "1" and turns(way), f"paddles: from speed 3, {letter} starts at 1 again: {way} %")
        p.up(1)
    c(not p.errors, f"no error in the page {p.errors}")
    p.context.close()
    return c.failed


def gives(browser, name, shots):
    """Giving the car from R, N or P: the lever goes to D first, and whatever happens meanwhile leaves the car with the person."""
    c = Check(name, shots)
    c.do("qnx driver")
    c.road(900)
    p = Phone(browser, name)
    c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.dressed())
    title, giving = lambda: p.text(".rc-title"), lambda: p.has(".rc-give", "is-giving")
    still = lambda s, l, r: (l, r) == (0, 0)

    def put_in(letter):
        p.lift()
        c.do("ultra 900")
        c.road(900)
        c.wait(lambda: p.text(".rc-link-text") == "Connected" and title() == "DRIVER" and not giving() and p.shown(".rc-shifter"))
        for _ in range(3):
            p.tap(1, ".rc-brake", 0.5, 0.7)
            c.wait(lambda: p.has(LIT, "is-visible"), 1)
            p.tap(2, f"[data-gear={letter}]")
            if c.wait(lambda: p.text(".rc-letter") == letter, 1) and p.has(LIT, "is-visible"):  # the first tap may only stop a car that rolls
                break
        return c.wait(lambda: not p.has(".rc-give", "is-off"))

    for letter in "RNP":
        lit = put_in(letter)
        if letter == "N":
            p.down(1, ".rc-wheel", 0.5, 0.06)
            p.move(1, 50, 0)
            p.up(1)
        mark, sent = c.mark(), len(p.sent)
        p.js("""window.film = []; (function look() { const is = (w, n) => document.querySelector(w).classList.contains(n), seen = [
          document.querySelector('.rc-title').textContent, document.querySelector('.rc-letter').textContent, is('.rc-give', 'is-giving'),
          getComputedStyle(document.querySelector('.rc-shifter')).visibility]; film.push([performance.now(), ...seen]);
          seen[0] !== 'AUTO' && film.length < 600 && requestAnimationFrame(look); })()""")
        p.tap(1, ".rc-give")
        if letter == "R":
            c.wait(giving, 1)
            c(p.text(".rc-give") == "Giving to autopilot…" and p.shown(".rc-shifter") and not p.glows() and p.has("[data-gear=D]", "is-active")
              and p.text(".rc-cause") == "In D · now the autopilot gets the car",
              "give: it says so, with the lever in D: " + p.text(".rc-cause"))
            c.shot(p, "giving")
        auto = c.wait(lambda: title() == "AUTO") and c.motors(lambda s, l, r: s == "running" and l > 0 and r > 0)
        film = p.js("film")
        shown = [t for t, s, g, on, lever in film if on and g == "D" and lever == "visible"]
        went, ran = c.when(mark, "gear D"), c.when(mark, "motors running")
        c(lit and auto and shown and shown[-1] - shown[0] > 250 and ran - went >= 500 and sum(m.startswith("b ") for m in p.sent[sent:]) == 1,
          f"give: from {letter}, one press: the lever is seen in D ({round(shown[-1] - shown[0]) if shown else 0} ms), and the car sets off "
          f"{(ran or 0) - (went or 0)} ms after it got there")
        mark = len(p.sent)
        p.down(1, ".rc-brake", 0.5, 0.7)
        c(c.wait(lambda: title() == "DRIVER") and any(re.match(r"c 0 -?\d+ 1 2 ", m) for m in p.sent[mark:]),
          "row 5: in AUTO, the finger on the brake says that it is a finger, and takes the car")
        p.up(1)
        time.sleep(1.2)

    put_in("R")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c.motors(lambda s, l, r: l < 0)
    mark = c.mark()
    p.tap(2, ".rc-give")
    off = p.has(".rc-give", "is-off")
    c(off and c.motors(lambda s, l, r: l < 0) and not any(line.startswith("driver:") for line in c.said(mark)), "give: moving, the button is off and does nothing")
    p.up(1)

    def thumb():
        p.down(1, ".rc-accel", 0.5, 0.2)

    def hide():
        p.js("Object.defineProperty(document, 'hidden', {configurable: true, get: () => true});"
             "document.dispatchEvent(new Event('visibilitychange'))")

    def near():
        c.do("ultra 100")
        c.road(100)
    for what, act in (("a thumb on the throttle", thumb), ("a finger on the wheel", lambda: p.down(1, ".rc-wheel", 0.1, 0.5)),
                      ("the brake", lambda: p.down(1, ".rc-brake", 0.5, 0.7)), ("a finger on the lever", lambda: p.down(1, "[data-gear=N]")),
                      ("the same button again", lambda: p.tap(1, ".rc-give")), ("an obstacle", near), ("a phone that is hidden", hide)):
        put_in("R")
        mark = c.mark()
        p.tap(1, ".rc-give")
        in_time = c.wait(giving, 1)
        act()
        kept = c.wait(lambda: any("keeps the car" in line for line in c.said(mark)), 1)
        c(in_time and kept and not c.wait(lambda: title() == "AUTO", 1.5) and c.motors(still) and
          not any("motors running" in line or "driven by hand" in line or "asks QNX" in line for line in c.said(mark)),
          f"give: in the middle, {what}: the car stays with the person, and still")
        if what == "a thumb on the throttle":
            c(p.now(".rc-accel") == 0 and p.text(".rc-letter") == "D", "give: and that thumb moves nothing, not even later")
            p.up(1)
            p.down(1, ".rc-accel", 0.5, 0.2)
            c(c.motors(lambda s, l, r: l > 0 and r > 0), "give: touched again, it drives, in the D that the lever shows")
        if what == "an obstacle":
            c(p.text(".rc-cause") == "Stopped by an obstacle · shift to R" and p.has(".rc-give", "is-off") and p.has(LIT, "is-visible"),
              "T14: HOLD does not hide the obstacle: " + p.text(".rc-cause"))
            mark = c.mark()
            p.tap(1, ".rc-give")
            c.do("driver")
            time.sleep(0.5)
            c.do("ultra 900")
            c.road(900)
            c(not c.wait(lambda: title() == "AUTO", 2) and c.motors(still) and any("refused" in line for line in c.said(mark)),
              "T14: neither button gives it then, and when the obstacle goes nothing starts by itself")
            c(c.wait(lambda: not p.has(".rc-give", "is-off") and p.text(".rc-cause") == "Manual control", 1), "T14: and only then the button is lit again")
        p.js("delete document.hidden; document.dispatchEvent(new Event('visibilitychange'))")
    put_in("R")
    near()
    c(c.wait(lambda: p.has(".rc-give", "is-off")) and title() == "DRIVER", "give: in R, with something in the way, the button is off")
    for letter in "RD":
        put_in(letter)
        p.down(1, ".rc-brake", 0.5, 0.7)
        time.sleep(0.5)
        mark = c.mark()
        p.tap(2, ".rc-give")
        waits = c.wait(giving, 1) and c.wait(lambda: p.text(".rc-cause").startswith("Let go of the brake"), 1)
        time.sleep(1)
        waits = waits and giving() and title() == "DRIVER" and not any("asks QNX" in line for line in c.said(mark))
        p.up(1)
        c(waits and c.wait(lambda: title() == "AUTO") and c.motors(lambda s, l, r: s == "running"),
          f"S4: from {letter} with a finger on the brake: it waits for the finger to leave, and then the autopilot gets the car")
        c.do("qnx driver")
        c.motors(still)
        time.sleep(1.2)
    put_in("R")
    p.down(1, ".rc-brake", 0.5, 0.7)
    time.sleep(0.5)
    mark = c.mark()
    p.tap(2, ".rc-give")
    waits = c.wait(giving, 1)
    p.down(3, ".rc-wheel", 0.1, 0.5)
    kept = c.wait(lambda: any("keeps the car" in line for line in c.said(mark)), 1)
    p.up(1)
    time.sleep(1.1)
    p.up(3)
    c(waits and kept and not c.wait(lambda: title() == "AUTO", 1.5) and c.motors(still) and not any("asks QNX" in line for line in c.said(mark)),
      "F1: from R with a finger on the brake, a thumb on the wheel keeps the car, also once both have left")
    put_in("D")
    p.down(1, ".rc-wheel", 0.1, 0.5)
    mark, sent = c.mark(), len(p.sent)
    off = c.wait(lambda: p.has(".rc-give", "is-off"), 1)
    p.tap(2, ".rc-give")
    said = c.wait(lambda: p.text(".rc-cause") == "Let go of the wheel first", 1)
    time.sleep(0.8)
    c(off and said and title() == "DRIVER" and not giving() and not any(m.startswith("b ") for m in p.sent[sent:])
      and not any(line.startswith("driver:") for line in c.said(mark)),
      "F1: in D with HOLD and a thumb on the wheel, the button is off and says so, and nothing waits for that thumb")
    p.up(1)
    c(c.wait(lambda: not p.has(".rc-give", "is-off"), 1), "F1: and without that thumb it is lit again")
    put_in("P")
    c.do("driver")
    c(c.wait(giving, 1) and c.wait(lambda: title() == "AUTO"), "give: and the button of the car does the same with one press")
    c.motors(lambda s, l, r: s == "running")
    c.do("qnx driver")
    c.motors(still)
    c(not p.errors, f"no error in the page {p.errors}")
    p.context.close()
    return c.failed


def two_drives(browser, name, shots, size):
    """The two drives of the author, with two thumbs: the left one is always on the wheel, the right one does all the rest."""
    c = Check(name, shots)
    c.do("qnx driver")
    c.road(900)
    p = Phone(browser, name, size)
    where = f"{size['width']}x{size['height']}"
    lit = lambda: p.has(LIT, "is-visible")
    c.wait(lambda: p.text(".rc-link-text") == "Connected" and p.dressed())
    time.sleep(0.4)  # nobody is faster than this, and the car has to be seen standing still
    places = p.boxes()
    touch = p.js("""[...document.querySelectorAll('.rc-gear')].map(g => { const b = g.getBoundingClientRect(), on = (x, y) =>
      document.elementFromPoint(x, y)?.closest('.rc-gear') === g; return [b.width, b.height, on(b.x + 5, b.y + 5) && on(b.right - 5, b.bottom - 5)]; })""")
    c(min(t[0] for t in touch) >= 44 and min(t[1] for t in touch) >= 44 and all(t[2] for t in touch),
      f"{where}: each letter of the lever is at least 44 px ({round(touch[0][0])}x{round(touch[0][1])})")
    b = {w: p.page.locator(w).bounding_box() for w in (".rc-slots", ".rc-lever", ".rc-accel", ".rc-wheel", ".rc-brake .rc-photo", ".rc-give")}
    gap = b[".rc-brake .rc-photo"]["x"] - b[".rc-slots"]["x"] - b[".rc-slots"]["width"]
    c(0 <= gap < 20 and b[".rc-wheel"]["x"] + b[".rc-wheel"]["width"] <= b[".rc-lever"]["x"] + 1 and
      b[".rc-slots"]["y"] + b[".rc-slots"]["height"] <= b[".rc-give"]["y"],
      f"{where}: the letters are next to the brake ({round(gap)} px) and over nothing")

    # 1. Out forwards, with an S, up to a barrier.
    p.tap(1, ".rc-brake", 0.5, 0.7)
    p.down(2, ".rc-wheel", 0.08, 0.5)
    p.tap(1, "[data-gear=D]")
    c(c.wait(lambda: p.text(".rc-letter") == "D") and lit(), f"{where}, drive 1: right thumb: brake, D; the left one is already on the wheel")
    p.down(1, ".rc-accel", 0.5, 0.3)
    p.move(2, 0, -45)
    c(c.motors(lambda s, l, r: 0 <= r < l), "drive 1: throttle, and the S begins to the right")
    p.move(2, 0, 90)
    c(c.motors(lambda s, l, r: 0 <= l < r), "drive 1: and goes on to the left, with the throttle down")
    c.shot(p, "s-" + where)
    p.move(2, 0, -45)
    p.up(1)
    p.down(1, ".rc-brake", 0.5, 0.7)
    c(c.wait(lit, 1.5), "drive 1: the barrier: the right thumb brakes until HOLD")
    p.up(1)
    c(c.motors(lambda s, l, r: (l, r) == (0, 0)) and lit(), "drive 1: and the car waits there by itself")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(not lit() and c.motors(lambda s, l, r: l > 0 and r > 0), "drive 1: the barrier opens: only the throttle")
    p.up(1, 2)
    c.wait(lambda: p.shown(".rc-shifter"))
    time.sleep(0.4)

    # 2. Out in reverse, turning; brake; turn the other way and shift to D, both at the same time.
    p.tap(1, ".rc-brake", 0.5, 0.7)
    p.down(2, ".rc-wheel", 0.08, 0.5)
    p.tap(1, "[data-gear=R]")
    c.wait(lambda: p.text(".rc-letter") == "R")
    p.down(1, ".rc-accel", 0.5, 0.3)
    p.move(2, 0, -60)
    c(c.motors(lambda s, l, r: l < r <= 0), "drive 2: brake, R and throttle with the right thumb, and the left one turns: out in reverse")
    p.up(1)
    p.down(1, ".rc-brake", 0.5, 0.7)
    c(c.wait(lit, 1.5), "drive 2: brake until HOLD")
    p.up(1)
    was, mark = p.steering(), c.mark()
    p.down(1, "[data-gear=D]")
    p.move(2, 0, 120)
    p.up(1)
    c(c.wait(lambda: p.text(".rc-letter") == "D", 1) and lit() and was > 20 and p.steering() < -20 and c.when(mark, "gear . stays") is None,
      f"drive 2: with HOLD, the left thumb turns from {was} to {p.steering()} % while the right one shifts to D")
    c.shot(p, "turn-and-shift-" + where)
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(not lit() and c.motors(lambda s, l, r: 0 <= l < r) and c.wait(lambda: not p.shown(".rc-shifter"), 1),
      "drive 2: and the throttle lets HOLD go: forwards, to the left, and the lever is gone")
    c.shot(p, "out-" + where)
    c(p.boxes() == places, f"{where}: and nothing moved from its place")

    # The paddles turn with the wheel: what is hit is what is seen.
    p.up(1)
    for turned in (p.steering(), 0):
        level = int(p.text(".rc-level"))
        p.tap(3, ".rc-plus") if level < 3 else p.tap(3, ".rc-minus")
        c(abs(int(p.text(".rc-level")) - level) == 1, f"{where}: with the wheel at {turned} % held, another finger finds the paddle where it is seen")
        if turned:
            p.up(2)
            c.wait(lambda: p.shown(".rc-shifter"))
            p.down(1, ".rc-accel", 0.5, 0.3)
            c.wait(lambda: p.steering() == 0)
            p.up(1)
    size_ = p.page.locator(".rc-plus").bounding_box()
    level = p.text(".rc-level")
    p.down(2, ".rc-minus")
    p.move(2, 0, -40)
    c(p.steering() > 15 and p.text(".rc-level") == level and min(size_["width"], size_["height"]) >= 44,
      f"{where}: and a finger that starts on a paddle ({round(size_['width'])}x{round(size_['height'])} px) and goes on turns the wheel, and shifts nothing")
    p.up(2)
    c(not p.errors, f"no error in the page {p.errors}")
    p.context.close()
    return c.failed


def pictures(browser, name, shots):
    """The photos: they travel once, and where one is missing the drawing stays."""
    c = Check(name, shots)
    sent = lambda: json.load(urllib.request.urlopen(f"http://127.0.0.1:{PORT}/sent"))
    before = len(sent())
    p = Phone(browser, name)
    c(c.wait(p.dressed), "the photos take the place of the drawings")
    first = sent()[before:]
    p.page.reload()
    c.wait(p.dressed)
    again = sent()[before + len(first):]
    c([f for f, n in first] == [f"/assets/remote/{piece}.webp" for piece in PHOTOS] and all(n for _, n in first) and not any(n for _, n in again),
      f"each one travels once, one after another: {sum(n for _, n in first)} bytes, and loading the page again {sum(n for _, n in again)}")
    p.context.close()

    for missing in PHOTOS:
        context = browser.new_context(viewport=SIZE, has_touch=True)
        page = context.new_page()
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.route(f"**/{missing}.webp", lambda r: r.fulfill(status=404))
        page.goto(f"http://localhost:{PORT}/")
        has = lambda piece: page.evaluate(f"document.querySelector('.rc').classList.contains('has-{piece}')")
        there = c.wait(lambda: all(has(piece) for piece in PHOTOS if piece != missing))
        drawing = {"wheel": ".rc-rotor svg", "brake": ".rc-rib", "accelerator": ".rc-accel-ribs", "lever": ".rc-lever > svg"}
        seen = {piece: page.locator(where).first.is_visible() for piece, where in drawing.items()}
        c(there and not has(missing) and seen == {piece: piece == missing for piece in PHOTOS} and not errors,
          f"without the photo of the {missing}, its drawing is there, and the other three photos too")
        if shots:
            page.screenshot(path=os.path.join(shots, f"{name}-no-{missing}.png"))
        context.close()
    return c.failed


SITE = os.path.join(ROOT, "web", "site")
TRY = {
    "/": ("text/html; charset=utf-8", """<!doctype html><html lang="en"><head><meta charset="utf-8"><title>try</title>
<link rel="stylesheet" href="base.css"><link rel="stylesheet" href="remote.css"><link rel="stylesheet" href="try.css">
<script type="module" src="try.js"></script></head><body><button id="before">before</button><div id="play"></div>
<div id="mirror"></div><div id="small"></div><button id="after">after</button></body></html>"""),
    "/try.css": ("text/css", "#play,#mirror{width:844px;height:390px}#small{width:360px;height:166px}body{height:3000px}"),
    # A car of a few lines that follows the rule, as the one of the site will.
    "/try.js": ("text/javascript", """import { createRemote } from "./js/remote.js";
const $ = (id) => document.getElementById(id), car = { state: "DRIVER", gear: "P", givesBack: true, label: "Simulated" };
const log = globalThis.log = { presses: 0, hands: {}, blocked: [] };
document.addEventListener("securitypolicyviolation", (e) => log.blocked.push(e.violatedDirective));
const play = createRemote($("play"), {
  onHands(h) { log.hands = h; car.moving = h.throttle > 0 && !h.brake && "RD".includes(car.gear); show(); },
  onGear(g) { if (log.hands.brake && !car.moving) car.gear = g; show(); },
  onButton() { log.presses++; },
});
const mirror = createRemote($("mirror"), { mirror: true });
const small = createRemote($("small"), { onHands(h) { log.small = h; } });
function show() { play.show(car); mirror.show({ ...car, hands: play.hands }); }
show(); small.show(car); log.ready = true; log.stop = () => { small.destroy(); };
"""),
}


class Site(BaseHTTPRequestHandler):
    """The control in a page like the ones of the site: plain modules, its base.css and its own strict CSP."""
    csp = re.search(r"Content-Security-Policy: (.+)", open(os.path.join(SITE, "_headers"), encoding="utf-8").read())[1]

    def log_message(self, *_):
        pass

    def do_GET(self):
        kind, out = TRY.get(self.path, (None, ""))
        if self.path in (f"/assets/remote/{piece}.webp" for piece in PHOTOS):
            kind, out = "image/webp", photo(os.path.join(ROOT, "firmware"), self.path.split("/")[-1][:-5])
        if self.path in ("/base.css", "/remote.css", "/js/remote.js"):
            kind = "text/css" if self.path.endswith("css") else "text/javascript"
            out = open(os.path.join(SITE, *self.path.split("/")), encoding="utf-8").read()
        self.send_response(200 if kind else 404)
        self.send_header("Content-Type", kind or "text/plain")
        self.send_header("Content-Security-Policy", self.csp)
        self.end_headers()
        self.wfile.write(out if isinstance(out, bytes) else out.encode())


def share(browser, name, shots):
    """The same control in the other page: mouse, keyboard and mirror."""
    c = Check(name, shots)
    server = ThreadingHTTPServer(("127.0.0.1", 0), Site)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    page = browser.new_page(viewport={"width": 1000, "height": 980})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto(f"http://127.0.0.1:{server.server_port}/")
    page.wait_for_function("() => globalThis.log && log.ready")
    js, key, mouse = page.evaluate, page.keyboard, page.mouse
    at = lambda where, fx=0.5, fy=0.5: (lambda b: (b["x"] + b["width"] * fx, b["y"] + b["height"] * fy))(page.locator(where).bounding_box())
    has = lambda where, what: js(f"document.querySelector('{where}').classList.contains('{what}')")
    sizes = js("['.rc-wheel','.rc-brake-well','.rc-accel-well','.rc-give','.rc-shifter'].map(w => {const b = "
               "document.querySelector('#play ' + w).getBoundingClientRect(); return [Math.round(b.width), Math.round(b.height)]})")
    c(sizes == [[232, 232], [96, 102], [78, 214], [210, 40], [189, 212]], f"site: the same sizes next to the styles of the site {sizes}")
    c(page.locator("#play .rc-link-text").text_content() == "Simulated", "site: it can say that the car is not real")

    key.press("ArrowUp")
    c(not js("log.hands.throttle"), "site: without the focus the arrows belong to the page")
    page.locator("#before").focus()
    key.press("Tab")
    c(js("document.activeElement.classList.contains('rc')"), "site: the Tab key reaches the control")
    key.down(" ")
    mouse.click(*at("#play [data-gear=D]"))
    c(page.locator("#play .rc-letter").text_content() == "D", "site: space holds the brake and the mouse moves the lever to D")
    key.up(" ")
    mouse.move(*at("#play .rc-wheel", 0.5, 0.15))
    mouse.down()
    x, y = at("#play .rc-wheel", 0.5, 0.15)
    mouse.move(x + 50, y, steps=5)
    turned = js("log.hands.steering")
    c(35 <= turned <= 70 and has("#play .rc-rotor", "is-held"), f"site: the mouse turns the wheel ({turned} %)")
    key.down("ArrowUp")
    c(js("log.hands.throttle") == 60 and js("log.hands.steering") == turned, "site: and the up arrow is the throttle")
    # The mirror gets the wheel in whole percents: half a percent is half a degree.
    same = "['.rc-rotor','.rc-fill','.rc-knob'].every(w => { const [a, b] = ['#play ', '#mirror '].map(p => " \
           "document.querySelector(p + w).style.transform.match(/-?[\\d.]+/g).map(Number)); return a.every((n, i) => Math.abs(n - b[i]) < 0.6); })"
    c(js(same) and page.locator("#mirror .rc-pct").text_content() == "60%", "site: the mirror shows the same hands")
    blocked = js("log.blocked")
    if shots:
        page.screenshot(path=os.path.join(shots, f"{name}-site.png"))  # Playwright itself breaks the CSP to take it
        js("log.blocked.length = 0")
    mouse.up()
    page.wait_for_timeout(700)
    c(js("log.hands.steering") == 0, "site: released while the car moves, the wheel goes back")
    turns = {}
    for name_, start in (("top", -90), ("right", 0), ("bottom", 90), ("left", 180)):  # 60 degrees along the rim, from four places
        cx, cy = at("#play .rc-wheel", 0.5, 0.5)
        place = lambda a: (cx + 85 * math.cos(math.radians(a)), cy + 85 * math.sin(math.radians(a)))
        page.wait_for_timeout(700)  # it goes back, because the car moves
        mouse.move(*place(start))
        mouse.down()
        for a in range(5, 61, 5):
            mouse.move(*place(start + a))
        turns[name_] = js("log.hands.steering")
        mouse.up()
    c(min(turns.values()) >= 75 and max(turns.values()) - min(turns.values()) <= 4, f"site: the wheel turns the same from wherever it is grabbed {turns}")
    page.wait_for_timeout(700)
    mouse.move(*at("#play .rc-wheel", 0.5, 0.5))
    mouse.down()
    x, y = at("#play .rc-wheel", 0.5, 0.5)
    mouse.move(x - 40, y, steps=8)
    pushed = js("log.hands.steering")
    c(pushed < -25, f"site: and from its centre it follows the thumb sideways ({pushed} %)")
    mouse.up()
    page.locator("#after").focus()
    c(js("log.hands.throttle") == 0, "site: and losing the focus releases the keys")
    key.up("ArrowUp")

    page.locator("#play .rc-give").focus()
    page.wait_for_timeout(400)
    key.down(" ")
    c(js("log.hands.brake && log.presses === 0"), "site: space brakes also with the focus on the button, and does not press it")
    key.up(" ")
    held = "['#play', '#mirror'].every(p => document.querySelector(p + ' .rc-hold.is-visible') && document.querySelector(p + ' .rc-brake.is-pressed'))"
    c(js("log.hands.brake && log.hands.hold") and js(held), "site: HOLD with the space key, and the mirror shows it too")
    c(page.locator("#mirror .rc").get_attribute("aria-label").endswith("Hold"), "site: and the mirror says it: " + page.locator("#mirror .rc").get_attribute("aria-label"))
    key.press("r")
    c(page.locator("#play .rc-letter").text_content() == "R" and js("log.hands.hold"), "site: R, with one key and nothing held")
    key.down("ArrowUp")
    c(js("log.hands.throttle === 60 && !log.hands.hold && !log.hands.brake") and not js(held), "site: and the up arrow lets HOLD go")
    key.up("ArrowUp")
    key.press("Enter")
    c(js("log.presses === 0") and page.locator("#play .rc-cause").text_content() == "Brake first", "site: Enter presses it, and without the brake it only says so")
    page.wait_for_timeout(400)  # HOLD comes only after HOLD_MS standing still, and the throttle was let go just now
    key.press(" ")
    key.press("Enter")
    c(js("log.presses === 1 && log.hands.hold"), "site: with HOLD it asks, and HOLD stays until the state is AUTO")
    key.press("3")
    slow = js("log.hands.level === 1")
    key.down(" ")
    key.press("d")
    key.up(" ")
    key.press("3")
    c(slow and js("log.hands.level === 3"), "site: 1, 2 and 3 are the speeds, and only in D")

    told = js("JSON.stringify(log)")
    for where in (".rc-brake", ".rc-accel", ".rc-wheel", ".rc-give", "[data-gear=P]"):
        mouse.click(*at("#mirror " + where))
    reached = []
    page.locator("#before").focus()
    for _ in range(30):  # the whole page, and no further: leaving the window lets go of everything, HOLD too
        key.press("Tab")
        reached.append(js("Boolean(document.activeElement.closest('#mirror'))"))
        if js("document.activeElement.id === 'after'"):
            break
    walked = js("document.activeElement.id === 'after'")
    c(js("JSON.stringify(log)") == told and walked and not any(reached), "site: nobody can touch the mirror, with the mouse or with the keyboard")

    x, y = at("#small .rc-wheel", 0.5, 0.15)
    mouse.move(x, y)
    mouse.down()
    mouse.move(x + 20, y, steps=3)
    wide = js("document.querySelector('#small .rc-right').getBoundingClientRect().right - document.querySelector('#small').getBoundingClientRect().left")
    c(js("log.small.steering") > 30 and wide <= 360, f"site: in a box of 360 px it is the same control, smaller ({round(wide)} px)")
    mouse.up()
    js("log.stop()")
    c(js("document.querySelector('#small').childElementCount") == 0, "site: and it can be taken away")
    blocked += js("log.blocked")
    c(not blocked and not errors, f"site: nothing breaks its CSP {blocked} {errors}")
    page.close()
    server.shutdown()
    server.server_close()
    return c.failed


def parts():
    """The page the car carries is made of the files the site uses, word for word, and fits in what travels by air."""
    page, c = join(os.path.join(ROOT, "firmware")), Check("the page", None)
    text = page.decode()
    for path in ("remote.css", "js/remote.js"):
        c(open(os.path.join(SITE, *path.split("/")), encoding="utf-8").read() in text, f"it carries web/site/{path} word for word")
    ini = open(os.path.join(ROOT, "firmware", "platformio.ini"), encoding="utf-8").read()
    c("extra_scripts = pre:join_remote_page.py" in ini and ".pio/remote.html.gz" in ini, "and each build joins it again")
    c(len(pack(page)) < 24000, f"{len(pack(page))} bytes on the air, in one file ({len(page)} open)")
    photos = [len(photo(os.path.join(ROOT, "firmware"), piece)) for piece in PHOTOS]
    c(all(photos) and sum(photos) < 150000 and all(f".pio/{piece}.webp" in ini for piece in PHOTOS), f"and the four photos, {sum(photos)} bytes, once")
    js, rule = (open(os.path.join(ROOT, *path), encoding="utf-8").read() for path in
                (("web", "site", "js", "remote.js"), ("firmware", "lib", "chaka_core", "manual_drive.h")))
    c(re.search(r"HOLD_MS = (\d+)", js)[1] == re.search(r"kStandStillMs = (\d+)", rule)[1], "HOLD waits as long as the car does before it takes a gear")
    css = re.sub(r"/\*.*?\*/", "", text[text.index("<style>"):text.index("</style>")], flags=re.S)
    new = [w for w in ("color-mix(", "@property", "@starting-style", "@layer", "text-wrap", "light-dark(", "&", " linear(", "oklch(") if w in css]
    c(not new, f"nothing that Safari of iOS 16.0 does not know {new}")
    c(not re.search(r"https?://|url\((?!#)|@import|@font-face", text), "no fonts and no files from anywhere")
    return c.failed


def main():
    global PORT
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--shots")
    ap.add_argument("--only", choices=("chromium", "webkit"))
    ap.add_argument("--port", type=int, default=PORT)
    a = ap.parse_args()
    PORT = a.port
    failed = parts()
    for name in (a.only,) if a.only else ("chromium", "webkit"):
        car = subprocess.Popen(LINUX + ["python3", "tools/host/fake_remote.py", "--port", str(PORT)], cwd=ROOT,
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        try:
            if b"http" not in car.stdout.readline():
                raise SystemExit("check_remote_page: the fake car did not start")
            with sync_playwright() as play:
                browser = getattr(play, name).launch()
                failed += share(browser, name, a.shots) + pictures(browser, name, a.shots) + hold(browser, name, a.shots)
                failed += pressed_before(browser, name, a.shots) + paddles(browser, name, a.shots) + gives(browser, name, a.shots)
                failed += sum(two_drives(browser, name, a.shots, size) for size in (SIZE, LOW, SMALL))
                failed += drive(browser, name, a.shots, car)
                browser.close()
        finally:
            if not car.stdin.closed:
                car.stdin.close()
            car.wait(10)
    print(f"check_remote_page: {f'{failed} FAILED' if failed else 'ALL PASSED'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
