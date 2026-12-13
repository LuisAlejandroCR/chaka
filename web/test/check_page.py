#!/usr/bin/env python3
"""check_page.py: the pages in a real browser: every step of the viewer at every width, keyboard, reduced motion, the wait for
the button, a changed line of the record, and the live view with a made-up QNX. Starts and stops its own server.
Run: python web/test/check_page.py [folder for screenshots]   Needs Playwright with Chromium, Firefox and WebKit.
"""
import json
import os
import subprocess
import sys

from playwright.sync_api import Error, expect, sync_playwright

HERE = os.path.dirname(os.path.abspath(__file__))
SERVER, URL = os.path.join(HERE, "..", "live_server.py"), "http://127.0.0.1:8021/"
VIEWER, LIVE = URL + "viewer?mode=demo", URL + "viewer?mode=live"
RUN = json.load(open(os.path.join(HERE, "..", "site", "data", "run.json"), encoding="utf-8"))
STEPS = [s for c in RUN["cases"] for s in c["steps"]]
TOTAL = len(STEPS)
FAULT = next(i for i, s in enumerate(STEPS, 1) if s["reason"] == "sensors disagree")
SIZES = [(256, 500), (320, 640), (375, 812), (390, 844), (430, 932), (759, 900), (768, 1024), (800, 691), (1024, 768), (1366, 768), (1440, 900), (1920, 1080)]
ONE_SCREEN = [(1024, 768), (1366, 768), (1440, 900), (1920, 1080)]
failed = []

# What must be empty on every step: small targets, sideways scroll, text cut or covered, overlapping layers.
MEASURE = """() => {
  const bad = [], box = (e) => e.getBoundingClientRect(), shown = (e) => box(e).height > 0;
  for (const e of document.querySelectorAll('a,button')) if (shown(e) && box(e).height < 44) bad.push('small ' + e.textContent);
  if (document.documentElement.scrollWidth > document.documentElement.clientWidth) bad.push('sideways scroll');
  if (document.querySelectorAll('h1').length !== 1) bad.push('h1');
  const layers = ['.top', '.badge', '.card', '.chain', '.now', '.transport', '.cases', '.last'].map((s) => [s, box(document.querySelector(s))]);
  layers.forEach(([s, a], i) => layers.slice(i + 1).forEach(([t, b]) => {
    if (a.right > b.left + 1 && b.right > a.left + 1 && a.bottom > b.top + 1 && b.bottom > a.top + 1) bad.push(s + ' over ' + t); }));
  const card = box(document.querySelector('.card')), stage = document.querySelector('.stage');
  for (const s of ['.word', '.cause', '.press', '.hint']) { const r = document.createRange(); r.selectNodeContents(document.querySelector(s));
    const b = r.getBoundingClientRect(); if (b.right > card.right || b.bottom > card.bottom) bad.push(s + ' out of the card'); }
  if (getComputedStyle(stage).display !== 'contents' && card.top < box(stage).top) bad.push('card out of the stage');
  return bad; }"""


def check(ok, name, why=""):
    print("PASS" if ok else "FAIL", name, why if not ok else "", flush=True)
    if not ok:
        failed.append(name)


def serve(*more):
    p = subprocess.Popen([sys.executable, SERVER, "--port", "8021", *more], stdout=subprocess.PIPE)
    p.stdout.readline()
    return p


def open_page(browser, size, errors, url=VIEWER, **context):
    page = browser.new_context(viewport=dict(zip(("width", "height"), size)), **context).new_page()
    page.on("console", lambda m: errors.append(m.text) if m.type in ("error", "warning") else None)
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.on("request", lambda r: None if r.url.startswith(URL) else errors.append("outside request " + r.url))
    page.goto(url)
    page.wait_for_selector({VIEWER: "#cases button", LIVE: "#show:not([hidden])"}.get(url, "body"), state="attached")
    return page


def every_step(browser, name, shots):
    for size in SIZES:
        errors, bad = [], []
        page = open_page(browser, size, errors, reduced_motion="reduce")
        for i in range(TOTAL):
            bad += [f"step {i + 1}: {b}" for b in page.evaluate(MEASURE)]
            if size in ONE_SCREEN and page.evaluate("document.documentElement.scrollHeight > innerHeight"):
                bad.append(f"step {i + 1}: more than one screen")
            if shots and i in (1, 4, 8, 12):
                page.screenshot(path=os.path.join(shots, f"{size[0]}-{i + 1}.png"))
            if i < TOTAL - 1:
                page.click("#next")
        check(not bad and not errors and page.is_disabled("#next"), f"{name} {size[0]}x{size[1]}, {TOTAL} steps", bad[:4] + errors[:3])
        page.context.close()


def behavior(browser):
    errors = []
    page = open_page(browser, (1280, 800), errors)
    word = lambda: page.inner_text("#word")
    expect(page.locator("#word")).to_have_text("STOP", timeout=9000)
    expect(page.locator("#word")).to_have_text("AUTO", timeout=9000)
    check(True, "it plays by itself, and the obstacle needs nobody")
    page.wait_for_selector(".your-turn", timeout=20000)
    page.wait_for_timeout(5500)
    check(word() == "DRIVER" and "step 3 of 4" in page.inner_text("#count"), "after a fault it waits for the button", page.inner_text("#count"))
    page.click("#press")
    check(word() == "AUTO", "the press gives the car back", word())
    page.context.close()

    page = open_page(browser, (1280, 800), errors, reduced_motion="reduce")
    page.wait_for_timeout(5000)
    moving = page.evaluate("document.getAnimations().length")
    check("step 1 of 3" in page.inner_text("#count") and moving == 0, "reduced motion: nothing starts by itself")
    page.click("#cases button:nth-child(2)")
    check(page.evaluate("document.getAnimations().length") == 0, "reduced motion: nothing is animated")
    page.focus("#cases button:nth-child(2)")
    page.keyboard.press("ArrowRight")
    page.focus("#press")
    page.keyboard.press("Enter")
    check((word(), page.inner_text("#cause")) == ("DRIVER", "The sensors disagree") and "does not count" in page.inner_text("#hint"), "keyboard: a press during the fault does not count", page.inner_text("#hint"))
    page.keyboard.press("ArrowRight")
    page.keyboard.press("Space")
    check(word() == "AUTO", "keyboard: the press after it does", word())
    check("AUTO: Path clear" in page.text_content("#live"), "the change is announced", page.text_content("#live"))
    page.evaluate("document.activeElement.blur()")
    seen = []
    for _ in range(40):
        page.keyboard.press("Tab")
        seen.append(page.evaluate("document.activeElement.id || document.activeElement.textContent.slice(0, 20)"))
    want = ["demo-link", "live-link", "press", "back", "play", "next", "Obstacle", "Driver steps in", "What is real, and wha"[:20]]
    check(all(w in seen for w in want), "keyboard: Tab reaches every control", seen)
    page.set_viewport_size({"width": 375, "height": 812})
    page.click("#cases button:nth-child(2)")
    page.click("#next")
    page.click("#next")
    page.evaluate("scrollTo(0, 0)")
    check(page.evaluate("document.querySelector('.your-turn .press').getBoundingClientRect().bottom <= innerHeight"),
          "phone: the button is in sight when the replay waits for it")
    check(page.evaluate(MEASURE) == [], "resized without reloading")
    page.context.close()

    page = browser.new_context(viewport={"width": 1280, "height": 800}, reduced_motion="reduce").new_page()
    page.route("**/data/run.json", lambda r: r.fulfill(json={**RUN, "cases": [{**RUN["cases"][0], "steps": [
        {**RUN["cases"][0]["steps"][0], "decision": "DRIVER", "reason": "low confidence", "laser": None}]}]}))
    page.goto(VIEWER)
    page.wait_for_selector("#cases button")
    check((word(), page.inner_text("#cause"), page.inner_text("#laser .value")) == ("DRIVER", "The pilot is not sure", "no reading"),
          "another line in the record, another card")
    page.context.close()

    page = browser.new_context(java_script_enabled=False).new_page()
    page.goto(VIEWER)
    check(page.is_visible(".nojs") and not page.is_visible(".transport") and page.inner_text("#source") == "Simulated replay", "without JavaScript: the first step, and where the rule is")
    page.click(".nojs a")
    check(page.url == URL + "#rules" and page.is_visible("#rules"), "without JavaScript the rule can be read")
    page.context.close()
    check(not errors, "no errors in the console", errors)


def address(browser):
    """step= and mode= in the address. chaka.test is this computer under another name, as the public page is."""
    errors = []
    page = open_page(browser, (1280, 800), errors)
    count = lambda: page.inner_text("#count")
    for asked, want in ((str(FAULT), "Sensors disagree, step 2 of 4"), ("999", "Driver steps in, step 3 of 3"), ("0", "Obstacle, step 1 of 3"), ("x", "Obstacle, step 1 of 3")):
        page.goto(f"{VIEWER}&step={asked}")
        page.wait_for_selector("#cases button")
        check(count() == want and page.inner_text("#play-label") in ("Play", "Play again"), f"step={asked} opens there, paused", count())
    page.goto(f"{VIEWER}&step={FAULT}")
    page.click("#next")
    check(page.url == f"{VIEWER}&step={FAULT + 1}", "the address follows the step", page.url)
    page.reload()
    page.wait_for_selector("#cases button")
    check(count() == "Sensors disagree, step 3 of 4", "and opens it again", count())
    page.click("#demo-link")
    page.wait_for_selector("#cases button")
    check(page.url == VIEWER and "step 1 of 3" in count(), "the Demo link starts it again", page.url)
    page.goto(URL + "viewer")
    page.wait_for_selector("#cases button")
    check(page.get_attribute("#demo-link", "aria-current") == "page", "without a mode it is the demo")

    for size in ((256, 500), (375, 812), (1440, 900)):
        page.set_viewport_size(dict(zip(("width", "height"), size)))
        page.goto(LIVE.replace("127.0.0.1", "chaka.test"))
        expect(page.locator("#away")).to_be_visible()
        shown = page.inner_text("main")
        check(not any(w in shown for w in ("AUTO", "STOP", "DRIVER", "UNSURE", "mm")) and page.get_attribute("#live-link", "aria-current") == "page"
              and page.evaluate("document.documentElement.scrollWidth <= innerWidth"), f"live in public, {size[0]}: no reading, only where it works", shown)
    page.click("#away a")
    check(page.url.endswith("/viewer?mode=demo"), "and a way back to the demo")
    page.context.close()

    page = browser.new_context(reduced_motion="reduce").new_page()
    page.route("**/js/state.js", lambda r: r.fulfill(content_type="text/javascript", body=open(os.path.join(HERE, "..", "site", "js", "state.js"), encoding="utf-8").read()
               .replace('FAULT = { word: "DRIVER", tone: "driver" }', 'FAULT = { word: "UNSURE", tone: "unsure" }')))
    for size in ((256, 500), (800, 691), (1440, 900)):
        page.set_viewport_size(dict(zip(("width", "height"), size)))
        page.goto(f"{VIEWER}&step={FAULT}")
        page.wait_for_selector("#cases button")
        check(page.inner_text("#word") == "UNSURE" and page.evaluate(MEASURE) == [], f"the other word of a fault fits too, {size[0]}", page.evaluate(MEASURE))
    page.context.close()
    errors = [e for e in errors if "chaka.test" not in e]
    check(not errors, "no errors in the console", errors)


def live(browser):
    said = "decision: STOP\\nreason: obstacle ahead\\ncar: fresh, laser 210 mm, ultrasonic missing\\nbridge: open\\nlink: up"
    for text, want in ((said, ["STOP", "Obstacle ahead", "210 mm", "no reading"]),
                       (said.replace("link: up", "link: down"), ["UNSURE", "No Wi-Fi", "210 mm", "no reading"]),
                       ("", ["UNSURE", "QNX lost", "no reading", "no reading"])):
        p, errors = serve("--command", f'"{sys.executable}" -c "print(\'{text}\')"'.replace("\\", "/").replace("/n", "\\\\n")), []
        try:
            page = open_page(browser, (1280, 800), errors, LIVE)
            page.wait_for_timeout(2500)
            got = [page.inner_text(s) for s in ("#word", "#cause", "#laser .value", "#sound .value")]
            check(got == want and not errors, f"live: {want[0]}, {want[1]}", got + errors)
            before = page.inner_text("#word")
            page.click("#press", force=True)
            check(not page.is_visible(".transport") and not page.is_visible(".cases"), "live: no controls of the replay")
            check(page.inner_text("#word") == before and "sends nothing" in page.inner_text("#hint"), "live: the button does nothing")
            p.kill()
            page.wait_for_timeout(2500)
            check((page.inner_text("#cause"), page.inner_text("#source")) == ("QNX lost", "Live: no connection"), "live: without the server it says so")
            page.context.close()
        finally:
            p.kill()
            p.wait()


def main():
    shots = sys.argv[1] if len(sys.argv) > 1 else None
    with sync_playwright() as p:
        server = serve()
        try:
            for name in ("chromium", "firefox", "webkit"):
                try:
                    browser = getattr(p, name).launch()
                except Error:
                    print("SKIP", name, "does not start on this computer", flush=True)
                    continue
                every_step(browser, name, shots if name == "chromium" else None)
                if name == "chromium":
                    behavior(browser)
                browser.close()
            browser = p.chromium.launch(args=["--host-resolver-rules=MAP chaka.test 127.0.0.1"])
            address(browser)
            browser.close()
        finally:
            server.kill()
            server.wait()
        browser = p.chromium.launch()
        live(browser)
        browser.close()
    print(f"{len(failed)} failed" if failed else "all passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
