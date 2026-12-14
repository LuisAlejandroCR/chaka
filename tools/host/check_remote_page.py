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
from join_remote_page import join, pack  # noqa: E402

LINUX = ["wsl", "-d", "Ubuntu-24.04", "--cd", ROOT, "-e"] if os.name == "nt" else []
PORT, SIZE, SMALL = 8391, {"width": 844, "height": 390}, {"width": 667, "height": 331}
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
        self.at = {}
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
        if self.touches:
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


class Check:
    def __init__(self, name, shots):
        self.name, self.shots, self.failed, self.n = name, shots, 0, 0

    def __call__(self, ok, what):
        print(f"{'PASS' if ok else 'FAIL'}  {self.name:<9} {what}", flush=True)
        self.failed += not ok

    def do(self, line):
        urllib.request.urlopen(f"http://127.0.0.1:{PORT}/do?{urllib.parse.quote(line)}").read()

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
    c(p.text(".rc-title") == "DRIVER" and "move to D" in p.text(".rc-cause"), "DRIVER, and how to start: " + p.text(".rc-cause"))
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
    c(p.now(".rc-rotor") == p.now(".rc-accel") == 0, "the wheel goes back to the centre, and the throttle to zero")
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

    c.do("laser 100")
    c(c.wait(lambda: p.text(".rc-title") == "STOP") and c.motors(lambda s, l, r: (l, r) == (0, 0)), "row 7: an obstacle: STOP")
    c(p.page.locator(".rc-lock").is_visible() and not p.has(".rc-pct", "is-shown"), "the throttle is locked")
    c(c.wait(lambda: p.shown(".rc-shifter")) and p.has("[data-gear=R]", "is-suggested") and p.text(".rc-cause") == "Obstacle ahead · brake, then R",
      "the lever is back with R suggested: " + p.text(".rc-cause"))
    c(p.glows() and not p.has(".rc-brake", "is-pressed"), "and the brake glows as a request, not as if a thumb were on it")
    c.shot(p, "stop")
    c.do("laser 900")
    c.wait(lambda: p.text(".rc-title") == "DRIVER")
    mark = c.mark()
    c(not c.wait(lambda: any(m and int(m[2]) for m in map(MOTORS.match, c.said(mark))), 0.8) and p.now(".rc-accel") == 0,
      "the obstacle left and the thumb is still on the throttle: nothing moves until it touches again")
    c.do("laser 100")
    c.wait(lambda: p.text(".rc-title") == "STOP" and p.shown(".rc-shifter"))
    p.up(1)
    p.gear("R")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c(c.motors(lambda s, l, r: l < 0 and r < 0), "and R gets out")
    c(p.text(".rc-cause") == "Reverse manual control", "in R it says so: " + p.text(".rc-cause"))
    time.sleep(2.2)
    c(p.shown(".rc-shifter") and not p.shown(".rc-pill") and p.now(".rc-accel") > 0, "and in R the lever stays, also while the car moves")
    c.do("laser 900")
    c(p.has(".rc-give", "is-off"), "moving, the button is off")
    p.up(1)
    p.gear("D")
    p.down(1, ".rc-accel", 0.5, 0.3)
    c.wait(lambda: p.shown(".rc-pill"), 1)
    p.tap(3, ".rc-pill")
    c(c.wait(lambda: p.shown(".rc-shifter"), 0.3) and p.now(".rc-accel") == 0 and c.motors(lambda s, l, r: (l, r) == (0, 0)),
      "the pill brings the lever and lets go of the throttle, with the thumb still on it: the car stops")
    p.up(1)
    c(c.wait(lambda: not p.has(".rc-give", "is-off")), "standing still, the button is lit")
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
        c.do("laser 100")
        c.do("qnx stop")
        c.wait(lambda: p.text(".rc-title") == "STOP" and p.shown(".rc-shifter"))
        mark = c.mark()
        p.down(1, where, 0.2 if where == ".rc-minus" else 0.5)
        took = c.wait(lambda: any("takes the control, from the phone" in line for line in c.said(mark)), 2)
        c.do("laser 900")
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
    c(p.now(".rc-rotor") == p.now(".rc-accel") == 0 and not p.has(".rc-brake", "is-pressed"), "released, nothing stays pressed")

    if p.touches:  # only Chromium counts them
        count = lambda: {m["name"]: m["value"] for m in p.touches.send("Performance.getMetrics")["metrics"]}["LayoutCount"]
        p.touches.send("Performance.enable")
        p.down(2, ".rc-wheel", 0.1, 0.5)
        p.page.wait_for_timeout(300)
        before = count()
        p.move(2, 0, -60, 30)
        c(count() - before <= 1 and p.now(".rc-rotor") > 40, f"the wheel turns with no layout ({count() - before} in 30 moves)")
        p.up(2)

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
        if self.path in ("/base.css", "/remote.css", "/js/remote.js"):
            kind = "text/css" if self.path.endswith("css") else "text/javascript"
            out = open(os.path.join(SITE, *self.path.split("/")), encoding="utf-8").read()
        self.send_response(200 if kind else 404)
        self.send_header("Content-Type", kind or "text/plain")
        self.send_header("Content-Security-Policy", self.csp)
        self.end_headers()
        self.wfile.write(out.encode())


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
    c(sizes == [[232, 232], [96, 102], [78, 214], [210, 40], [146, 158]], f"site: the same sizes next to the styles of the site {sizes}")
    c(page.locator("#play .rc-link-text").text_content() == "Simulated", "site: it can say that the car is not real")

    key.press("ArrowUp")
    c(not js("log.hands.throttle"), "site: without the focus the arrows belong to the page")
    page.locator("#before").focus()
    key.press("Tab")
    c(js("document.activeElement.className") == "rc", "site: the Tab key reaches the control")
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
    c(js("log.hands.steering") == 0, "site: released, the wheel goes back")
    turns = {}
    for name_, start in (("top", -90), ("right", 0), ("bottom", 90), ("left", 180)):  # 60 degrees along the rim, from four places
        cx, cy = at("#play .rc-wheel", 0.5, 0.5)
        place = lambda a: (cx + 85 * math.cos(math.radians(a)), cy + 85 * math.sin(math.radians(a)))
        page.wait_for_timeout(300)
        mouse.move(*place(start))
        mouse.down()
        for a in range(5, 61, 5):
            mouse.move(*place(start + a))
        turns[name_] = js("log.hands.steering")
        mouse.up()
    c(min(turns.values()) >= 75 and max(turns.values()) - min(turns.values()) <= 4, f"site: the wheel turns the same from wherever it is grabbed {turns}")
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
    key.down(" ")
    c(js("log.hands.brake && log.presses === 0"), "site: space brakes also with the focus on the button, and does not press it")
    key.up(" ")
    key.press("Enter")
    c(js("log.presses === 1 && !log.hands.brake"), "site: Enter presses it")
    key.press("3")
    c(js("log.hands.level === 3"), "site: 1, 2 and 3 are the speeds")

    told = js("JSON.stringify(log)")
    for where in (".rc-brake", ".rc-accel", ".rc-wheel", ".rc-give", "[data-gear=P]"):
        mouse.click(*at("#mirror " + where))
    reached = []
    page.locator("#before").focus()
    for _ in range(30):
        key.press("Tab")
        reached.append(js("Boolean(document.activeElement.closest('#mirror'))"))
    c(js("JSON.stringify(log)") == told and not any(reached), "site: nobody can touch the mirror, with the mouse or with the keyboard")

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
    c("extra_scripts = pre:join_remote_page.py" in ini and "embed_files = .pio/remote.html.gz" in ini, "and each build joins it again")
    c(len(pack(page)) < 20000, f"{len(pack(page))} bytes on the air, in one file ({len(page)} open)")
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
                failed += share(browser, name, a.shots) + drive(browser, name, a.shots, car)
                browser.close()
        finally:
            if not car.stdin.closed:
                car.stdin.close()
            car.wait(10)
    print(f"check_remote_page: {f'{failed} FAILED' if failed else 'ALL PASSED'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
