#!/usr/bin/env python3
"""check_live.py: Live in two clicks, in three real browsers: the public page with its receiver on this computer (pages.py) and the
real sender with a simulated QNX. L1 the car is on, L2 it is off, L3 it stops while somebody looks, L4 your own QNX.
W2: with nothing on, the card stays and says in three rows what is missing; a car on the air opens while the browser still asks.
W3: live, the page is the box in big, and its LIVE is red only for a real source.
Run: python web/test/check_live.py [folder for screenshots]   Differs from check_page.py, which has no receiver.
"""
import contextlib
import json
import os
import sys
import threading
import time

sys.dont_write_bytecode = True
from pages import HERE, KEY, URL, pages  # noqa: E402
from playwright.sync_api import Error, expect, sync_playwright  # noqa: E402
from test_relay import SAID, STEP, send, start, state, stop  # noqa: E402

PUBLIC = "https://chaka-bridge.pages.dev/"
SIZES = [(1440, 900), (768, 1024), (375, 812)]
REAL = {"session": 7, "state": "live", "source": "real", "date": "2026-12-13", "last": 1, "step": STEP, "events": [{"n": 1, "source": "real", "step": STEP}]}
failed = []
ROWS = "() => ['page', 'server', 'qnx'].map((n) => document.querySelector(`[data-part=${n}]`).dataset.tone)"
# W3: the box in big, and nothing of the scene of the Demo.
BOX = """() => { const c = document.querySelector('#box canvas'), seen = (e) => e && e.getBoundingClientRect().height > 0;
  return { box: seen(c), scene: seen(document.querySelector('.scene')), word: c?.dataset.word, fresh: document.querySelector('#onair').classList.contains('fresh'), air: document.querySelector('#onair b').textContent,
           wheels: document.querySelector('#wheels').textContent }; }"""

# What must be empty in every state: small targets, sideways scroll, and one thing over another.
FITS = """() => {
  const bad = [], box = (e) => e.getBoundingClientRect(), shown = (e) => box(e).height > 0;
  for (const e of document.querySelectorAll('a,button')) if (shown(e) && box(e).height < 44) bad.push('small ' + e.textContent);
  if (document.documentElement.scrollWidth > document.documentElement.clientWidth) bad.push('sideways scroll');
  if (innerWidth >= 1024 && document.documentElement.scrollHeight > innerHeight) bad.push('more than one screen');
  const all = ['.top', '.box', '.was-off', '.offer', '.badge', '.boxview', '.card', '.chain', '.now', '.transport', '.cases'].flatMap((s) => [...document.querySelectorAll(s)].filter(shown).map((e) => [s, box(e)]));
  all.forEach(([s, a], i) => all.slice(i + 1).forEach(([t, b]) => { if (a.right > b.left + 1 && b.right > a.left + 1 && a.bottom > b.top + 1 && b.bottom > a.top + 1) bad.push(s + ' over ' + t); }));
  for (const e of document.querySelectorAll('.box *')) if (shown(e) && (box(e).right > box(document.querySelector('.box')).right || e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).display !== 'inline')) bad.push('cut ' + e.textContent);
  return bad; }"""


def check(ok, what, detail=""):
    print("ok  " if ok else "FAIL", what, "" if ok else detail, flush=True)
    if not ok:
        failed.append(what)


class Visitor:
    """Somebody who opens the public page, with its real name, served by the receiver of this computer."""

    def __init__(self, browser, size=SIZES[0], **context):
        self.asked, self.errors = [], []
        self.page = p = browser.new_context(viewport=dict(zip(("width", "height"), size)), **context).new_page()
        p.on("request", lambda r: self.asked.append((r.method, r.url, r.post_data)))
        # Safari says in the console that nothing answered on this computer: that is the row of the card, not an error of the page.
        p.on("pageerror", lambda e: None if "127.0.0.1:8013" in str(e) else self.errors.append(str(e)))
        p.route(PUBLIC + "**", self.bring)
        p.route("http://127.0.0.1:8013/**", self.nobody)  # what runs there now is not of this test

    @staticmethod
    def nobody(route):
        with contextlib.suppress(Error):  # the page may have closed while it asked
            route.abort()

    def bring(self, route):
        with contextlib.suppress(Error):  # a page that closes leaves its films halfway
            route.fulfill(response=route.fetch(url=route.request.url.replace(PUBLIC, URL + "/")))

    def open(self, path="viewer?mode=live"):
        self.page.goto(PUBLIC + path)
        if "live" in path:
            self.page.wait_for_selector("#connect:not([hidden])")
        return self.page

    def close(self):
        self.page.unroute_all(behavior="ignoreErrors")
        self.page.context.close()


def to_the_card(v, way):
    """The first click: from the landing, or from the tab. With the keyboard it is the same two presses of Enter."""
    page = v.open("" if way == "landing" else "viewer?mode=demo")
    if way != "landing":
        page.wait_for_selector("#cases button")  # a page that is left while it loads writes in its console what it did not get
    link = page.locator(".hero a", has_text="See the real run") if way == "landing" else page.locator("#live-link")
    if way == "keyboard":
        link.focus()
        page.keyboard.press("Enter")
    else:
        link.click()
    page.wait_for_selector("#connect:not([hidden])")
    return page


@contextlib.contextmanager
def beating(what):
    """A sender that goes on saying the same, until the end of the block."""
    done = threading.Event()

    def go():
        while not done.is_set():
            send(what())
            done.wait(0.7)
    t = threading.Thread(target=go, daemon=True)
    t.start()
    while not state()["live"]:
        time.sleep(0.05)
    try:
        yield
    finally:
        done.set()
        t.join()


def off(browser, name, shot):
    """L2, as W2 says: nobody sends. Two clicks, something changes at once, and the card stays with what is missing. Never a car;
    the recorded run only with its own button."""
    for way in ("landing", "tab", "keyboard"):
        v = Visitor(browser)
        page = to_the_card(v, way)
        check(page.evaluate("document.querySelector('#connect button').textContent") == "Connect live" and not any("8013" in u or "/live/" in u for _, u, _ in v.asked), f"{name} L2 {way}: the first button is Connect live, and nothing is asked before it")
        page.evaluate("""() => { const b = document.querySelector('[data-part=connect]'), was = document.body.innerText; window.changed = null;
          b.addEventListener('click', () => { const at = performance.now(); (function look() { if (document.body.innerText !== was) window.changed = performance.now() - at; else requestAnimationFrame(look); })(); }, { once: true }); }""")
        if way == "keyboard":
            for _ in range(8):
                page.keyboard.press("Tab")
                if page.evaluate("document.activeElement.dataset.part") == "connect":
                    break
            page.keyboard.press("Enter")
        else:
            page.click("[data-part=connect]")
        expect(page.locator(".status")).to_contain_text("Nothing live yet", timeout=4000)
        got = (page.evaluate(ROWS), page.is_visible("#show"), page.is_visible("#connect"), page.is_visible("#own"), page.inner_text("[data-part=connect]"))
        check(got == (["idle", "bad", "idle"], False, True, True, "Look again now"), f"{name} W2 {way}: the card stays, says what is missing, and shows the command", got)
        check(page.evaluate("window.changed") < 1000, f"{name} L2 {way}: something changes in less than a second", page.evaluate("window.changed"))
        page.wait_for_timeout(3500)
        check(not page.is_visible("#show") and sum("/live/state" in u for _, u, _ in v.asked) >= 2, f"{name} W2 {way}: it looks again by itself, and still shows no car")
        if way == "keyboard":
            page.focus("[data-part=recorded]")
            page.keyboard.press("Enter")
        else:
            page.click("[data-part=recorded]")
        page.wait_for_selector("#cases button", timeout=4000)
        got = (page.inner_text("#notice"), page.inner_text("#play-label"), page.inner_text("#source"), page.is_visible("#connect"))
        check(got == ("A recorded run. This is the last run of the car, not what it does now.", "Pause", "Recorded on the real boards and QNX, events typed by hand", False), f"{name} L2 {way}: its own button plays the recorded run, and says so", got)
        check(page.evaluate("document.activeElement.id") == "show", f"{name} L2 {way}: the keyboard goes on from the run", page.evaluate("document.activeElement.id"))
        if way == "tab":
            page.go_back()
            page.wait_for_selector("#connect:not([hidden])")
            check(page.is_enabled("[data-part=connect]") and not page.is_visible("#show"), f"{name} L2: Back shows the card again")
        check(not v.errors, f"{name} L2 {way}: no errors", v.errors)
        v.close()
    for size in SIZES:
        v = Visitor(browser, size, reduced_motion="reduce")
        page = v.open()
        check(page.evaluate(FITS) == [], f"{name} card {size[0]}: it fits", page.evaluate(FITS))
        shot(page, "card", size)
        page.click("[data-part=connect]")
        expect(page.locator(".status")).to_contain_text("Nothing live yet", timeout=4000)
        check(page.evaluate(FITS) == [], f"{name} W2 {size[0]}: the rows fit", page.evaluate(FITS))
        shot(page, "W2-rows", size)
        page.click("[data-part=recorded]")
        page.wait_for_selector("#cases button")
        page.wait_for_timeout(700)
        check(page.evaluate(FITS) == [], f"{name} L2 {size[0]}: it fits", page.evaluate(FITS))
        shot(page, "L2-off", size)
        v.close()


def slow(browser, name):
    """A network that never answers, one that answers nonsense, and a page without its receiver: the card stays, and never a car."""
    for what, how in (("silence", lambda r: None), ("nonsense", lambda r: r.fulfill(json={"live": True, "said": {"state": "<b>"}})), ("no receiver", lambda r: r.fulfill(status=404, body="<html>")),
                      ("the limit of the day", lambda r: r.fulfill(status=429, body="error code: 1027")), ("no network", lambda r: r.abort())):
        v = Visitor(browser)
        page = v.open()
        page.route("**/live/state", how)
        page.click("[data-part=connect]")
        seen = (page.inner_text("[data-part=connect]"), page.inner_text(".status"))
        check(seen == ("Connecting", "Looking for the car") or seen[1].startswith("Nothing live yet"), f"{name} {what}: the click is seen at once", seen)
        expect(page.locator(".status")).to_contain_text("Nothing live yet", timeout=4000)
        page_row = page.evaluate(ROWS)[0]
        check(not page.is_visible("#show") and page_row == ("bad" if what in ("silence", "no network") else "idle"), f"{name} {what}: the card stays and says it", page_row)
        v.close()


def offline(browser, name):
    """The network goes after the card came: it says so, and the same button works when it is back."""
    v = Visitor(browser)
    page = v.open()
    page.route("**/live/state", lambda r: r.abort())
    page.route("**/real-run.json", lambda r: r.abort())
    page.click("[data-part=connect]")
    expect(page.locator(".status")).to_contain_text("Nothing live yet", timeout=4000)
    check(page.evaluate(ROWS)[0] == "bad" and "No network" in page.inner_text("[data-part=page]"), f"{name} offline: the row of the page says it")
    page.click("[data-part=recorded]")
    expect(page.locator(".status")).to_have_text("No connection. Try again.", timeout=4000)
    check((page.inner_text("[data-part=connect]"), page.is_visible("#show")) == ("Connect live", False), f"{name} offline: the card stays, and says why")
    page.wait_for_timeout(3500)  # longer than the pause between two looks
    got = (page.inner_text("[data-part=connect]"), page.get_attribute("[data-part=connect]", "aria-busy"), page.inner_text(".status"))
    check(got == ("Connect live", None, "No connection. Try again."), f"{name} offline: and the looking from before does not come back", got)
    page.unroute("**/real-run.json")
    page.click("[data-part=recorded]")
    page.wait_for_selector("#cases button", timeout=4000)
    check(page.is_visible("#notice"), f"{name} offline: and the button works again")
    v.close()


def on(browser, name, shot):
    """L1 and L3, from the real sender with its simulated QNX: two readers at once, what they see, and what they see when it stops."""
    p, readers = start("--simulate", "--share"), []
    try:
        for _ in range(100):
            if state()["live"]:
                break
            time.sleep(0.1)
        for size in (SIZES[0], SIZES[2]):
            v = Visitor(browser, size)
            page = to_the_card(v, "landing")
            page.click("[data-part=connect]")
            page.wait_for_selector("#show.live:not([hidden])", timeout=4000)
            readers.append(v)
        for v in readers:
            check((v.page.inner_text("#source"), v.page.is_visible("#connect"), v.page.is_visible("#notice")) == ("Simulated source, not the car", False, False), f"{name} L1: it is live, and it says that it is simulated", v.page.inner_text("#source"))
            box = v.page.evaluate(BOX)
            check(box["box"] and not box["scene"] and box["word"] == v.page.inner_text("#word"), f"{name} W3: the box in big, the same word as the card, and no scene", box)
            check((box["fresh"], box["air"]) == (False, "SIMULATED"), f"{name} W3: a simulated source is never a red LIVE, and says so", box)
        same = 0
        for _ in range(12):
            same += len({v.page.inner_text("#word") + v.page.inner_text("#cause") for v in readers}) == 1
            readers[0].page.wait_for_timeout(500)
        check(same >= 8, f"{name} L1: two readers at once see the same", same)
        page = readers[0].page
        page.click("#record")
        check(page.inner_text("[data-part=link]") in ("Connected", "QNX does not answer", "No Wi-Fi", "The car is silent", "No guard in QNX") and page.locator(".steps li").count() >= 1, f"{name} L1: the record fills")
        with page.expect_download() as d:
            page.click("[data-part=json]")
        run = json.load(open(d.value.path(), encoding="utf-8"))
        check((run["source"]["kind"], run["date"], d.value.suggested_filename) == ("simulated", "Simulated", "chaka-simulated.json"), f"{name} L1: and its file says that it is simulated", (run["source"], d.value.suggested_filename))
        page.click("[data-part=close]")
        asked = {(m, u.partition("?")[0], b) for v in readers for m, u, b in v.asked if "/live" in u}
        # Safari does not even ask this computer from a public page: then only the desk.
        desk, here = ("GET", f"{PUBLIC}live/state", None), ("GET", "http://127.0.0.1:8013/live.json", None)
        check(desk in asked and asked <= {desk, here}, f"{name} L1: the page only reads, from this computer first and then the desk, and says nothing", asked)
    finally:
        out = stop(p)
    check(KEY not in out, f"{name}: the key is not printed")
    for v in readers:
        expect(v.page.locator("#cause")).to_have_text("The page lost its source", timeout=8000)
        check((v.page.inner_text("#word"), v.page.text_content("#count")) == ("UNSURE", "Live: no connection"), f"{name} L3: it stops, and the page says UNSURE and why", v.page.inner_text("#word"))
        v.page.wait_for_selector("#offer:not([hidden])", timeout=6000)
        check(v.page.evaluate(FITS) == [], f"{name} L3: then it offers the recorded run, and it fits", v.page.evaluate(FITS))
        v.page.click("#offer a")
        v.page.wait_for_selector("#cases button")
        check(v.page.inner_text("#source").startswith("Recorded") and not v.page.evaluate("document.querySelector('#show').classList.contains('live')"), f"{name} L3: and it plays")
        check(not v.errors, f"{name} L1, L3: no errors", v.errors)
        v.close()


def real(browser, name, shot):
    """L1 as it will be with the real car, at the three widths, and L3 when the sender dies without a goodbye, when QNX does, and when it comes back."""
    for size in SIZES:
        v, now = Visitor(browser, size), {"said": REAL}
        with beating(lambda: now["said"]):
            page = v.open()
            page.click("[data-part=connect]")
            page.wait_for_selector("#show.live:not([hidden])", timeout=4000)
            got = (page.inner_text("#word"), page.inner_text("#cause"), page.inner_text("#source"), page.text_content("#hint"))
            check(got == ("AUTO", "Path clear", "Live from the author's desk", "This page only watches. It sends nothing to the car."), f"{name} L1 {size[0]}: live from the author's desk", got)
            check(page.evaluate(FITS) == [], f"{name} L1 {size[0]}: it fits", page.evaluate(FITS))
            box = page.evaluate(BOX)
            check(box == {"box": True, "scene": False, "word": "AUTO", "fresh": True, "air": "LIVE", "wheels": "Wheels turning"}, f"{name} W3 {size[0]}: the box in big, a fresh LIVE, and the wheels", box)
            page.wait_for_timeout(600)
            shot(page, "L1-live", size)
            stopped = {**STEP, "scene": "block", "decision": "STOP", "reason": "obstacle ahead", "laser": 210}
            now["said"] = {**REAL, "last": 2, "step": stopped, "events": [*REAL["events"], {"n": 2, "source": "real", "step": stopped}]}
            at = page.evaluate("performance.now()")
            expect(page.locator("#word")).to_have_text("STOP", timeout=3000)
            check((page.evaluate(BOX)["word"], page.evaluate(BOX)["wheels"]) == ("STOP", "Wheels stopped"), f"{name} W3 {size[0]}: the box says STOP with the card", page.evaluate(BOX))
            if size == SIZES[0]:
                shot(page, "W3-stop", size)
            print("     what QNX says reaches the reader in less than", round((page.evaluate("performance.now()") - at) / 1000 + .5, 1), "s")
            if size == SIZES[0]:  # QNX stops, and the sender does not
                now["said"] = {**now["said"], "state": "off", "step": {**STEP, "decision": None, "reason": None, "laser": None, "sound": None, "confidence": None, "lost": ["qnx"]}}
                expect(page.locator("#word")).to_have_text("UNSURE", timeout=3000)
                got = (page.inner_text("#cause"), page.evaluate(BOX)["fresh"])
                check(got == ("QNX lost", False), f"{name} L3: the desk says that QNX stopped: the page says so, and LIVE is grey", got)
                page.wait_for_selector("#offer:not([hidden])", timeout=6000)
                now["said"] = {**REAL, "last": 3}
                expect(page.locator("#word")).to_have_text("AUTO", timeout=3000)
                check(not page.is_visible("#offer"), f"{name} L3: when QNX comes back, it is live again")
        expect(page.locator("#word")).to_have_text("UNSURE", timeout=7500)  # no goodbye: the beat gets old
        page.wait_for_selector("#offer:not([hidden])", timeout=6000)
        check(page.evaluate(FITS) == [] and "AUTO" not in page.inner_text("main"), f"{name} L3 {size[0]}: no beat, no AUTO, and it fits", page.evaluate(FITS))
        box = page.evaluate(BOX)
        check(box["word"] == "UNSURE" and not box["fresh"], f"{name} W3 {size[0]}: the box says UNSURE, and LIVE is no longer red", box)
        shot(page, "L3-stopped", size)
        v.close()
        send({"session": 7, "end": True})


def asking(browser, name):
    """W2: the browser asks the person about this computer and nobody answers yet. The car of the author opens all the same, at once."""
    with beating(lambda: REAL):
        v, held = Visitor(browser), []
        v.page.route("http://127.0.0.1:8013/**", lambda r: held.append(r))  # the question stays open: no answer, no refusal
        page = v.open()
        at = time.time()
        page.click("[data-part=connect]")
        with contextlib.suppress(Error):
            page.wait_for_selector("#show.live:not([hidden])", timeout=5000)
        got = (page.is_visible("#show"), page.inner_text("#source"))
        check(got == (True, "Live from the author's desk"), f"{name} W2: with the question of the browser open, the car of the author opens at once", (got, round(time.time() - at, 1)))
        for route in held:
            with contextlib.suppress(Error):
                route.abort()
        v.close()
    send({"session": 7, "end": True})


def hidden(browser, name):
    """A tab that nobody looks at asks nothing: each question counts for what is free in a day."""
    with beating(lambda: REAL):
        v = Visitor(browser)
        page = v.open()
        page.click("[data-part=connect]")
        page.wait_for_selector("#show.live:not([hidden])", timeout=4000)
        count = lambda: sum("/live/state" in u for _, u, _ in v.asked)  # noqa: E731
        before = count()
        page.wait_for_timeout(5000)
        per = (count() - before) / 5
        check(0.5 < per <= 1.1, f"{name}: it asks once per second at most", per)
        page.evaluate("Object.defineProperty(document, 'hidden', { value: true, configurable: true })")
        page.wait_for_timeout(1500)
        before = count()
        page.wait_for_timeout(4000)
        check(count() == before, f"{name}: a hidden tab asks nothing", count() - before)
        page.evaluate("Object.defineProperty(document, 'hidden', { value: false, configurable: true }); document.dispatchEvent(new Event('visibilitychange'))")
        page.wait_for_timeout(1500)
        check(count() > before, f"{name}: and it goes on when somebody looks again")
        v.close()
    send({"session": 7, "end": True})


def own(browser, name, shot):
    """L4 and W4: a small link, with the commands, and one link, to the project."""
    for size in SIZES:
        v = Visitor(browser, size)
        page = v.open()
        check(not page.is_visible("#own") and "python" not in page.inner_text("main") and "GitHub" not in page.inner_text("main"), f"{name} L4 {size[0]}: the command is only for who asks")
        page.focus("[data-part=mine]")
        page.keyboard.press("Enter")
        links = page.eval_on_selector_all("#connect a", "(all) => all.map((a) => a.href)")
        check((page.inner_text("[data-part=command]"), page.get_attribute("[data-part=mine]", "aria-expanded"), links) == ("python web/live_server.py --qnx", "true", ["https://github.com/LuisAlejandroCR/chaka"])
              and "git clone https://github.com/LuisAlejandroCR/chaka" in page.inner_text("#own"), f"{name} W4 {size[0]}: the commands, and a link to the project", links)
        check(page.evaluate(FITS) == [], f"{name} L4 {size[0]}: it fits", page.evaluate(FITS))
        shot(page, "L4-own", size)
        page.click("[data-part=connect]")
        check(page.inner_text(".status") == "Looking for the car" or page.inner_text(".status").startswith("Nothing live yet"), f"{name} L4 {size[0]}: the click is seen at once")
        page.click("[data-part=recorded]")  # and who changes their mind gets the other one
        page.wait_for_selector("#cases button", timeout=4000)
        check(page.is_visible("#notice"), f"{name} L4 {size[0]}: the recorded run still works after it")
        v.close()


def main():
    shots = sys.argv[1] if len(sys.argv) > 1 else None
    with pages(), sync_playwright() as p:
        for name in ("chromium", "firefox", "webkit"):
            try:
                browser = getattr(p, name).launch()
            except Error:
                print("SKIP", name, "does not start on this computer", flush=True)
                continue

            def shot(page, what, size):
                if shots and name == "chromium":
                    page.screenshot(path=os.path.join(shots, f"{what}-{size[0]}.png"))

            off(browser, name, shot)
            slow(browser, name)
            offline(browser, name)
            own(browser, name, shot)
            on(browser, name, shot)
            real(browser, name, shot)
            asking(browser, name)
            hidden(browser, name)
            browser.close()
    print(f"{len(failed)} failed" if failed else "all passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
