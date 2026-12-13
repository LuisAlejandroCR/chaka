#!/usr/bin/env python3
"""check_remote_page.py: drives the car from its own page, in real browsers at the size of an iPhone in landscape, with two
fingers at once. The car is the real firmware on this computer (fake_remote.py). One PASS or FAIL per check.
Differs from rehearse.py, which types what a phone would send: here the page itself is what is tested.

Usage:  python tools/host/check_remote_page.py [--shots FOLDER] [--only chromium|webkit] [--port 8391]
Needs Playwright with Chromium and WebKit. In Chromium the fingers are real touches; Playwright cannot do two touches in
WebKit, so there they are pointer events. Neither is an iPhone: it has to be tried by hand too. Exit code 0 only if all passed.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time
import urllib.parse
import urllib.request

from playwright.sync_api import sync_playwright

sys.stdout.reconfigure(encoding="utf-8")
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
LINUX = ["wsl", "-d", "Ubuntu-24.04", "--cd", ROOT, "-e"] if os.name == "nt" else []
PORT, SIZE, SMALL = 8391, {"width": 844, "height": 390}, {"width": 667, "height": 331}
MOTORS = re.compile(r"^motors (.+), speed .*, now (-?\d+)/(-?\d+)")
FINGERS = """
window.fingers = {};
window.finger = (kind, id, x, y) => {
  const on = kind === 'pointerdown' ? document.elementFromPoint(x, y) : fingers[id];
  if (kind === 'pointerdown') fingers[id] = on;
  on.dispatchEvent(new PointerEvent(kind, {pointerId: id, clientX: x, clientY: y, bubbles: true, cancelable: true,
                                           pointerType: 'touch', isPrimary: id === 1}));
};"""


class Phone:
    """One page, and the fingers on it."""

    def __init__(self, browser, name, size=SIZE):
        self.context = browser.new_context(viewport=size, device_scale_factor=2, has_touch=True,
                                           **({"is_mobile": True} if name == "chromium" else {}))
        self.page, self.errors, self.hosts = self.context.new_page(), [], set()
        self.page.on("pageerror", lambda e: self.errors.append(str(e)))
        self.page.on("request", lambda r: self.hosts.add(urllib.parse.urlparse(r.url).netloc))
        self.page.add_init_script(FINGERS)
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

    def boxes(self):
        return [self.page.locator(w).bounding_box() for w in ("#wheel", "#brake", "#gas", "#give")]

    def gear(self, letter):
        """The right thumb on the brake, the left one on the lever."""
        self.down(1, "#brake", 0.5, 0.7)
        time.sleep(0.5)
        self.tap(2, "#lever", 0.85, (("PRND".index(letter) + 0.5) / 4))
        time.sleep(0.3)
        self.up(1)


class Check:
    def __init__(self, name, shots):
        self.name, self.shots, self.failed, self.n = name, shots, 0, 0

    def __call__(self, ok, what):
        print(f"{'PASS' if ok else 'FAIL'}  {self.name:<9} {what}", flush=True)
        self.failed += not ok

    def do(self, line):
        urllib.request.urlopen(f"http://localhost:{PORT}/do?{urllib.parse.quote(line)}").read()

    def said(self, since=0):
        return json.load(urllib.request.urlopen(f"http://localhost:{PORT}/said?{since}"))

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


def drive(browser, name, shots):
    c = Check(name, shots)
    c.do("qnx driver")
    p = Phone(browser, name)
    c(c.wait(lambda: p.text("#link") == "Connected" and p.shown("#lever")), "it connects, and standing still it shows the lever")
    c(p.text("#state") == "DRIVER" and "move to D" in p.text("#why"), "DRIVER, and how to start: " + p.text("#why"))
    c(p.js("document.body.classList.contains('need')"), "the brake glows: it has to be held")
    c.shot(p, "parked")
    places = p.boxes()

    p.down(1, "#gas", 0.5, 0.2)
    c(c.motors(lambda s, l, r: (l, r) == (0, 0)), "row 1: in P the throttle moves nothing")
    p.up(1)
    p.tap(2, "#lever", 0.85, 0.9)
    time.sleep(0.5)
    c(p.text("#pill") == "P" and c.when(0, "gear P stays"), "the lever without the brake: the car refuses and it stays in P")
    p.gear("D")
    c(c.wait(lambda: p.text("#pill") == "D"), "brake and lever with two fingers: D")
    c.shot(p, "in-d")

    p.tap(3, "#faster circle")
    p.down(1, "#gas", 0.5, 0.42)
    p.down(2, "#wheel", 0.06, 0.5)
    p.move(2, 14, -62)
    c(c.motors(lambda s, l, r: s == "driven by hand" and 0 < r < l),
      "row 2: throttle and wheel with two fingers: turned to the right, the left side is the faster one")
    steer, gas = p.js("hand.steer"), p.js("hand.gas")
    c(p.js("hand.level") == 2 and p.text("#level") == "2", "the paddle: speed 2, in the centre of the wheel")
    c(not p.shown("#lever") and p.shown("#pill"), "moving: the lever is gone and only the letter stays")
    c(p.boxes() == places, "and the wheel, the pedals and the button did not move")
    hit = p.js("(()=>{const b=document.querySelector('#lever').getBoundingClientRect();"
               "return !document.elementFromPoint(b.x+b.width*.8,b.y+b.height*.4).closest('#lever')})()")
    p.tap(3, "#lever", 0.85, 0.4)
    time.sleep(0.4)
    c(hit and p.text("#pill") == "D" and p.js("hand.gas") == gas and p.js("hand.steer") == steer,
      f"a finger where the lever was touches nothing (throttle {gas} %, wheel {steer} %)")
    c.shot(p, "driving")

    mark = c.mark()
    p.up(1, 2)
    c(p.js("hand.steer") == 0 and p.js("hand.gas") == 0, "the wheel goes back to the centre, and the throttle to zero")
    c(not p.shown("#lever"), "row 3: released, it slows down, and the lever is not back yet")
    c(c.wait(lambda: p.shown("#lever")) and c.when(mark, "motors stopped") is not None, "it is back once the car stands still")

    p.down(1, "#gas", 0.5, 0.1)
    c.motors(lambda s, l, r: l > 0)
    p.down(2, "#brake", 0.5, 0.7)
    mark = c.mark()
    c(c.motors(lambda s, l, r: (l, r) == (0, 0), mark), "row 4: the brake stops it with the throttle still pressed")
    p.up(2)
    c.motors(lambda s, l, r: l > 0)

    c.do("laser 100")
    c(c.wait(lambda: p.text("#state") == "STOP") and c.motors(lambda s, l, r: (l, r) == (0, 0)), "row 7: an obstacle: STOP")
    c(p.page.locator("#locked").is_visible() and p.js("document.querySelector('#pct').textContent") == "", "the throttle is locked")
    c(c.wait(lambda: p.shown("#lever")) and "move to R" in p.text("#why"), "the lever is back with R suggested: " + p.text("#why"))
    c.shot(p, "stop")
    p.up(1)
    p.gear("R")
    p.down(1, "#gas", 0.5, 0.3)
    c(c.motors(lambda s, l, r: l < 0 and r < 0), "and R gets out")
    p.up(1)
    c.do("laser 900")
    c.wait(lambda: p.shown("#lever"))

    p.tap(1, "#give")
    c(c.wait(lambda: p.text("#state") == "AUTO"), "row 8: the button asks QNX, and QNX gives the car to the autopilot")
    time.sleep(0.4)
    c(not p.shown("#lever") and p.text("#pill") == "D" and p.text("#give") == "Autopilot active", "AUTO: in D, with no lever")
    c.shot(p, "auto")
    p.down(1, "#wheel", 0.06, 0.5)
    c(c.wait(lambda: p.text("#state") == "DRIVER"), "row 5: a finger on the wheel takes the car")
    p.up(1)
    c.wait(lambda: p.shown("#lever"))
    c.do("qnx takeover")
    c(c.wait(lambda: p.text("#state") == "TAKE OVER" and p.shown("#ring") and not p.shown("#lever") and not p.shown("#pill")),
      "TAKE OVER: the ring takes the centre")
    time.sleep(0.5)
    c.shot(p, "take-over")
    p.tap(1, "#brake", 0.5, 0.7)
    c(c.wait(lambda: p.text("#state") == "DRIVER"), "row 5: the brake answers the warning")
    c.do("qnx driver")
    c.do("qnx off")
    c(c.wait(lambda: p.text("#state") == "UNSURE"), "no QNX: UNSURE, " + p.text("#why"))
    c.wait(lambda: p.shown("#lever"))
    p.gear("D")
    p.down(1, "#gas", 0.5, 0.3)
    c(c.motors(lambda s, l, r: l > 0 and r > 0), "row 2: and the person still drives")
    c.shot(p, "unsure")
    c.do("qnx on")

    second = Phone(browser, name, SMALL)
    c(c.wait(lambda: second.text("#link") == "Watching"), "a second phone only watches")
    second.down(1, "#brake", 0.5, 0.7)
    second.tap(2, "#give")
    time.sleep(0.4)
    c(c.motors(lambda s, l, r: l > 0 and r > 0) and second.js("hand.brake") == 0, "and its brake, its lever and its button do nothing")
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
    p.at.clear()
    c(c.wait(lambda: p.text("#link") == "Connected" and p.text("#pill") == "P"), "it comes back in P")
    c.wait(lambda: p.shown("#lever"))
    if p.touches:
        p.touches.send("Input.dispatchTouchEvent", {"type": "touchCancel", "touchPoints": []})
    p.gear("D")
    p.down(1, "#gas", 0.5, 0.3)
    c.motors(lambda s, l, r: l > 0)
    mark = c.mark()
    p.page.set_viewport_size({"width": SIZE["height"], "height": SIZE["width"]})
    c(c.wait(lambda: c.when(mark, "motors stopped") is not None) and p.page.locator("#sideways").is_visible(),
      "row 6: turned upright: the car stops and the page asks to turn it")
    c.shot(p, "upright")
    p.page.set_viewport_size(SIZE)
    c(c.wait(lambda: p.text("#link") == "Connected" and p.text("#pill") == "P"), "and sideways again it comes back, in P")

    style = p.js("(()=>{const s=getComputedStyle(document.querySelector('#level'));"
                 "return [s.touchAction, s.userSelect || s.webkitUserSelect]})()")
    stopped = p.js("['touchstart','gesturestart','dblclick','selectstart','contextmenu'].every(n =>"
                   "!document.querySelector('#wheel').dispatchEvent(new Event(n, {bubbles: true, cancelable: true})))")
    c(style[1] == "none" and style[0] in ("none", "auto") and stopped, "no zoom, no scroll, no text selection")
    c(p.hosts == {f"localhost:{PORT}"}, f"nothing comes from anywhere else: {sorted(p.hosts)}")
    c(not p.errors, f"no error in the page {p.errors}")
    p.context.close()
    return c.failed


def main():
    global PORT
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--shots")
    ap.add_argument("--only", choices=("chromium", "webkit"))
    ap.add_argument("--port", type=int, default=PORT)
    a = ap.parse_args()
    PORT = a.port
    size = os.path.getsize(os.path.join(ROOT, "firmware", "src", "test_bench", "remote.html"))
    print(f"{'PASS' if size < 40000 else 'FAIL'}  the page   {size} bytes, in one file")
    failed = size >= 40000
    for name in (a.only,) if a.only else ("chromium", "webkit"):
        car = subprocess.Popen(LINUX + ["python3", "tools/host/fake_remote.py", "--port", str(PORT)], cwd=ROOT,
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        try:
            if b"http" not in car.stdout.readline():
                raise SystemExit("check_remote_page: the fake car did not start")
            with sync_playwright() as play:
                browser = getattr(play, name).launch()
                failed += drive(browser, name, a.shots)
                browser.close()
        finally:
            car.stdin.close()
            car.wait(10)
    print(f"check_remote_page: {f'{failed} FAILED' if failed else 'ALL PASSED'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
