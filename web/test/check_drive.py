#!/usr/bin/env python3
"""check_drive.py: somebody drives the car of the demo, in a real browser: the thirty seconds of the plan with the keys, with the
mouse and with a finger, the same when nobody answers, what each thing that breaks does, every screen, the films that go with it,
the record, a phone held upright (it is drawn lying down, and driven with real touches), and a browser that cannot run it. Starts and stops its own server. Differs from check_page.py, which has the rest of
the pages, and from drive.test.mjs, which checks the rule without a page.
Run: python web/test/check_drive.py [folder for screenshots]   Needs Playwright with Chromium, Firefox and WebKit.
"""
import csv
import io
import os
import subprocess
import sys

from playwright.sync_api import expect, sync_playwright

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = int(os.environ.get("CHAKA_PORT", 8031))
URL = f"http://127.0.0.1:{PORT}/"
VIEWER = URL + "viewer?mode=demo&step=1"
SIZES = [(320, 640), (375, 667), (375, 812), (430, 932), (667, 375), (768, 1024), (812, 375), (844, 390), (1024, 768), (1366, 625), (1440, 900), (1920, 1080)]
GEARS = "PRND"
FILMS = ("hero-loop", "hero-brake", "driver-loop", "take-over-loop", "take-over-stop", "driver-back")
failed = []

# What has to be empty while somebody drives: all that is needed is on one screen, nothing is covered, and everything can be touched.
FITS = """() => {
  const bad = [], $ = (s) => document.querySelector(s), box = (e) => e.getBoundingClientRect(), shown = (e) => box(e).width * box(e).height > 0;
  for (const s of ['.scene', '.badge', '.rc-wheel', '.rc-pedals', '.rc-slots', '.breaks', '#word']) { const b = box($(s)); if (!shown($(s)) || b.top < -1 || b.bottom > innerHeight + 1 || b.right > innerWidth + 1 || b.left < -1) bad.push(s + ' is not on the screen'); }
  for (const b of document.querySelectorAll('.breaks button, .top a, .top button, .press')) { if (shown(b) && box(b).height < 44) bad.push('small ' + b.textContent); if (b.scrollWidth > b.clientWidth + 1) bad.push('cut ' + b.textContent); }
  const over = (a, b) => Math.min(a.right, b.right) - Math.max(a.left, b.left) > 1 && Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top) > 1;
  if (over(box($('.breaks')), box($('.rc-wheel'))) || over(box($('.breaks')), box($('.rc-slots'))) || over(box($('.breaks')), box($('.rc-pedals')))) bad.push('the bar is over the controls');
  if (document.documentElement.scrollWidth > document.documentElement.clientWidth) bad.push('sideways scroll');
  if (shown($('.transport')) || shown($('#cases'))) bad.push('the replay is still there');
  if (!/^Illustration . Simulated replay$/.test($('.badge').textContent)) bad.push('label');
  const w = box($('.rc-rotor')), a = box($('.rc-accel-well') ?? $('.rc-accel'));
  if (w.width < 60 || a.height < 60) bad.push('the control is too small');
  return bad; }"""
# The WebKit of Playwright on Windows plays no film: there the first picture of each one stands for it, so plays says only that it shows.
NOW = """() => { const t = (s) => document.querySelector(s)?.textContent, f = document.querySelector('#show .film'), v = f.querySelector('.loop.on'), d = document.querySelector('.device');
  return { word: t('#word'), cause: t('#cause'), more: t('#more'), control: t('.rc-title'), small: d?.dataset.word, left: d?.dataset.left, tone: document.querySelector('#show').dataset.tone,
    film: f.dataset.film, loop: f.dataset.loop, plays: v.readyState ? !v.paused : f.dataset.film === 'drive', has: v.readyState > 0, rate: v.playbackRate }; }"""
WEIGHT = "() => performance.getEntriesByType('resource').map((e) => [e.name.split('/').pop(), e.encodedBodySize])"


def check(ok, name, why=""):
    print("PASS" if ok else "FAIL", name, why if not ok else "", flush=True)
    if not ok:
        failed.append(name)


def open_page(browser, size, errors, url=VIEWER, ready="#cases button", **context):
    page = browser.new_context(viewport=dict(zip(("width", "height"), size)), **context).new_page()
    # WebKit reports a size that changes again in the next frame, as any layout may do, as an error. It is not one.
    note = lambda text: None if "ResizeObserver loop" in text else errors.append(text)  # noqa: E731
    page.on("console", lambda m: note(m.text) if m.type in ("error", "warning") else None)
    page.on("pageerror", lambda e: note(str(e)))
    page.on("request", lambda r: None if r.url.startswith((URL, "blob:")) and r.method == "GET" else errors.append(f"the page sent {r.method} {r.url}"))
    page.on("websocket", lambda w: errors.append("the page opened " + w.url))
    page.goto(url)
    page.wait_for_selector(ready, state="attached")
    return page


def sit(page):
    page.click("#drive")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")


class Keys:
    """Somebody who drives with the keyboard."""
    def __init__(self, page):
        self.page, self.k = page, page.keyboard

    def gear(self, letter):
        """Q one place down the strip P R N D, and E one place up, with the brake held: in the Demo D steers."""
        self.k.down(" ")
        self.page.wait_for_timeout(500)
        at, to = (GEARS.index(g) for g in (self.page.text_content(".rc-letter"), letter.upper()))
        for _ in range(abs(to - at)):
            self.k.press("q" if to > at else "e")
            self.page.wait_for_timeout(60)
        self.page.wait_for_timeout(120)
        self.k.up(" ")

    def gas(self, on):
        for key in (("Shift", "ArrowUp") if on else ("ArrowUp", "Shift")):
            (self.k.down if on else self.k.up)(key)

    def wheel(self, on):
        (self.k.down if on else self.k.up)("ArrowLeft")


class Mouse:
    """The same with one pointer: the lever is moved while the brake is held with a key, because a mouse has one hand."""
    def __init__(self, page):
        self.page, self.m = page, page.mouse

    def middle(self, selector, up=.5):
        b = self.page.locator(selector).bounding_box()
        return b["x"] + b["width"] / 2, b["y"] + b["height"] * up

    def gear(self, letter):
        self.page.keyboard.down(" ")
        self.page.wait_for_timeout(500)
        self.m.move(*self.middle(f".rc-gear[data-gear={letter.upper()}]"))
        self.m.down()
        self.m.up()
        self.page.wait_for_timeout(120)
        self.page.keyboard.up(" ")

    def gas(self, on):
        if on:
            self.m.move(*self.middle(".rc-accel-well", .05))
            self.m.down()
        else:
            self.m.up()

    def wheel(self, on):
        if on:
            self.m.move(*self.middle(".rc-rotor", .1))
            self.m.down()
        else:
            self.m.up()


def until(page, name, test, timeout=9000):
    """Waits for a state, and says what there was when it does not come."""
    try:
        page.wait_for_function(f"() => {{ const s = ({NOW})(); return {test}; }}", timeout=timeout)
        check(True, name)
    except Exception:  # noqa: BLE001  any reason: the state did not come
        check(False, name, page.evaluate(NOW))


def same_word(page, name):
    s = page.evaluate(NOW)
    check(s["word"] == s["control"] and s["small"] in (s["word"], None), f"{name}: the card, the control and the small screen say {s['word']}", s)


def hold(page):
    """One tap on the brake, with the car standing still."""
    page.wait_for_timeout(400)
    page.keyboard.press(" ")
    page.wait_for_selector(".rc-hold.is-visible")


def fault(page, case):
    """A button of the bar, or of its list, which opens first."""
    if not page.is_visible(f"[data-id={case}]"):
        page.click("#more-faults")
    page.click(f"[data-id={case}]")


def to_auto(page, hand, name):
    hand.gear("d")
    hand.gas(True)
    until(page, f"{name}: the throttle moves it, in blue", "s.word === 'DRIVER' && s.loop === 'driver' && s.film === 'drive' && s.plays")
    check("is-off" in page.get_attribute(".rc-give", "class"), f"{name}: it is not given back while it rolls")
    hand.gas(False)
    until(page, f"{name}: the throttle up, and it stands still where it was", "(!s.plays || !s.has) && s.film === 'drive' && s.loop === 'driver'")
    for _ in range(20):  # until the car could be given back, which a slow browser reaches later: without the brake it never is
        page.click("#press", force=True)
        page.wait_for_timeout(100)
        if page.inner_text(".rc-cause") == "Brake first" or page.inner_text("#word") != "DRIVER":
            break
    check(page.inner_text(".rc-cause") == "Brake first" and page.inner_text("#word") == "DRIVER", f"{name}: without the brake it is not given: Brake first", page.inner_text(".rc-cause"))
    hold(page)
    page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
    page.click("#press")
    until(page, f"{name}: given to the autopilot, standing still: AUTO, in green", "s.word === 'AUTO' && s.loop === 'auto' && s.plays")


def thirty_seconds(browser, name, shots, with_hand=Keys, size=(1440, 900)):
    errors = []
    page = open_page(browser, size, errors)
    sit(page)
    hand = with_hand(page)
    page.wait_for_timeout(1500)
    to_auto(page, hand, name)
    same_word(page, name)
    page.click("[data-id=laser]")
    until(page, f"{name}: the laser breaks: TAKE OVER at once, with its seconds",
          "s.word === 'TAKE OVER' && s.tone === 'takeover' && s.cause === 'A sensor is missing' && /^10 s/.test(s.more) && ['10', undefined].includes(s.left)", 1000)
    same_word(page, name)
    until(page, f"{name}: the car goes on, in amber", "s.word === 'TAKE OVER' && s.loop === 'takeover' && s.plays", 4000)
    until(page, f"{name}: the seconds go down", "/^[76] s/.test(s.more)")
    if shots:
        page.screenshot(path=os.path.join(shots, f"drive-take-over-{size[0]}.png"))
    hand.wheel(True)
    until(page, f"{name}: a hand on the wheel: DRIVER at once, and it slows down in blue", "s.word === 'DRIVER' && s.plays && (s.rate < .9 || !s.has) && /sensor/.test(s.more)", 2500)
    until(page, f"{name}: and it stands still, with its beams as they are", "!s.plays && s.film === 'off'")
    hand.wheel(False)
    hand.gas(True)
    until(page, f"{name}: the person drives, with the laser still out", "s.word === 'DRIVER' && s.plays && s.loop === 'driver'")
    hand.gas(False)
    check(not errors, f"{name}: no errors, and nothing was sent", errors)
    page.context.close()


def opens(browser, name, shots):
    """The Demo is for driving: it opens with the controls and the keys, and the replay is one press away."""
    errors = []
    page = open_page(browser, (1440, 900), errors, url=URL + "viewer?mode=demo")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    page.wait_for_timeout(600)
    check(page.is_visible(".keys") and not page.is_visible(".transport"), f"{name}, opens: with the controls and the keys, and nobody pressed Drive it")
    check(page.inner_text(".rc-cause") == "Tap the brake to hold the car", f"{name}, opens: it says what to do first", page.inner_text(".rc-cause"))
    if shots:
        page.screenshot(path=os.path.join(shots, "drive-opens.png"))
    paddles = lambda: "is-off" not in page.get_attribute(".rc-plus", "class")  # noqa: E731
    page.click(".rc-brake")
    check(page.is_visible(".rc-hold.is-visible") and page.inner_text(".rc-cause") == "Choose a gear", f"{name}, opens: one tap on the brake leaves HOLD", page.inner_text(".rc-cause"))
    page.evaluate("dispatchEvent(new Event('blur'))")  # the person looks at another window, as a phone does at a notification
    page.wait_for_timeout(200)
    check(page.is_visible(".rc-hold.is-visible"), f"{name}, opens: HOLD stays when the page loses the focus, as the auto hold of a real car")
    legend = page.eval_on_selector_all(".keys kbd", "(ks) => ks.map((k) => k.textContent)")
    check(all(k in legend for k in ("W", "A", "S", "D", "Q", "E", "Enter", "space")), f"{name}, opens: the keys say W A S D, Q and E for the gear, and Enter", legend)
    letter = lambda: page.text_content(".rc-letter")  # noqa: E731
    off, gears = not paddles(), []
    for key in "qqqeQ":
        page.keyboard.press(key)
        page.wait_for_timeout(80)
        gears.append(letter())
    check(gears == list("RNDND") and off and paddles(), f"{name}, opens: Q moves the lever down the strip and E up, also with Shift, and the paddles work only in D", gears)
    for key in "pPrn":
        page.keyboard.press(key)
    page.wait_for_timeout(500)
    check(letter() == "D", f"{name}, opens: the letters of the strip choose no gear in the Demo", letter())
    page.keyboard.down("ArrowUp")
    page.keyboard.down("ArrowLeft")
    until(page, f"{name}, opens: the arrows drive it, and HOLD lets go", "s.word === 'DRIVER' && s.plays && !document.querySelector('.rc-hold').classList.contains('is-visible')")
    turned = float(page.get_attribute(".rc-rotor", "aria-valuenow"))
    page.keyboard.up("ArrowLeft")
    page.keyboard.up("ArrowUp")
    page.keyboard.press(" ")
    until(page, f"{name}, opens: space stops it", "!s.plays", 1500)
    check(turned < -5 and page.evaluate("scrollY") == 0, f"{name}, opens: the left arrow turned the wheel, and no key moved the page", turned)
    page.wait_for_timeout(700)
    page.keyboard.down("w")
    page.keyboard.down("a")
    until(page, f"{name}, opens: W and A drive it too", "s.word === 'DRIVER' && s.plays")
    page.wait_for_timeout(300)
    left = float(page.get_attribute(".rc-rotor", "aria-valuenow"))
    page.keyboard.up("a")
    page.keyboard.down("Shift")
    page.keyboard.down("D")
    page.wait_for_timeout(900)
    right = float(page.get_attribute(".rc-rotor", "aria-valuenow"))
    page.keyboard.up("Shift")
    page.keyboard.up("d")
    check(left < -5 and right > 50 and letter() == "D", f"{name}, opens: A turns the wheel left, and Shift with D to the end on the right instead of choosing D", (left, right, letter()))
    page.keyboard.up("w")
    page.keyboard.down("s")
    until(page, f"{name}, opens: S stops it", "!s.plays", 1500)
    page.keyboard.up("s")
    page.wait_for_timeout(900)
    for _ in range(20):  # until the car could be given back, which a slow browser reaches later
        page.keyboard.press("Enter")
        page.wait_for_timeout(100)
        if page.inner_text(".rc-cause") == "Brake first" or page.inner_text("#word") != "DRIVER":
            break
    check(page.inner_text(".rc-cause") == "Brake first" and page.inner_text("#word") == "DRIVER", f"{name}, opens: Enter is the button, and without the brake it says Brake first", page.inner_text(".rc-cause"))
    page.wait_for_timeout(400)
    page.keyboard.press(" ")
    page.wait_for_selector(".rc-hold.is-visible")
    page.keyboard.press("Enter")
    until(page, f"{name}, opens: with HOLD, Enter gives it to the autopilot", "s.word === 'AUTO' && s.plays")
    try:  # they go 6 s after the controls open, however fast the steps above went
        page.wait_for_selector(".keys", state="hidden", timeout=8000)
        gone = True
    except Exception:
        gone = False
    check(gone, f"{name}, opens: the keys are gone after a few seconds")
    page.click("#leave")
    check(page.is_visible(".transport") and page.is_visible("#cases"), f"{name}, opens: and the replay is one press away")
    check(not errors, f"{name}, opens: no errors", errors)
    page.context.close()


def nobody(browser, name):
    errors = []
    page = open_page(browser, (1440, 900), errors)
    sit(page)
    hand = Keys(page)
    page.wait_for_timeout(1500)
    to_auto(page, hand, f"{name}, nobody")
    page.click("[data-id=laser]")
    until(page, f"{name}, nobody: TAKE OVER", "s.word === 'TAKE OVER' && s.plays")
    until(page, f"{name}, nobody: after four seconds it insists", "document.querySelector('#show').classList.contains('raised') && document.querySelector('.rc-screen').classList.contains('is-raised')")
    until(page, f"{name}, nobody: ten seconds, and the amber clip brakes it", "s.word === 'DRIVER' && s.film === 'brake' && s.loop === 'takeover'", 12000)
    until(page, f"{name}, nobody: it stands still, and the page says that nobody took over",
          "s.film === 'off' && s.cause === 'Nobody took over' && s.more === 'Still there: a sensor is missing'")
    check("is-off" in page.get_attribute(".rc-give", "class"), f"{name}, nobody: no way back to AUTO with the laser out")
    page.click("#record")
    words = page.eval_on_selector_all(".steps li b", "(all) => all.map((b) => b.textContent)")
    check(words == ["AUTO", "TAKE OVER", "TAKE OVER", "DRIVER"], f"{name}, nobody: the record has the warning, the one that insists and the end", words)
    with page.expect_download() as d:
        page.click("[data-part=csv]")
    rows = list(csv.DictReader(io.StringIO(open(d.value.path(), encoding="utf-8", newline="").read())))
    said = [(r["decision"], r["reason"], r["seconds_left"], r["raised"], r["still_wrong"], r["wheels"]) for r in rows]
    check(d.value.suggested_filename == "chaka-simulated.csv" and ("DRIVER", "driver took over", "", "", "", "by hand") in said and ("TAKEOVER", "sensor missing", "10", "", "", "") in said
          and ("DRIVER", "nobody took over", "", "", "sensor missing", "") in said and {r["source"] for r in rows} == {"Simulated, driven by you"}, f"{name}, nobody: and so does its file", said)
    page.click("[data-id=laser]")
    page.wait_for_timeout(900)
    page.click("#press", force=True)  # it looks off: that press gives nothing back
    page.wait_for_timeout(1000)
    hold(page)
    page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
    check(page.inner_text("#word") == "DRIVER", f"{name}, nobody: the first press only answers")
    page.wait_for_timeout(1100)
    page.click("#press")
    until(page, f"{name}, nobody: and the second one gives it back", "s.word === 'AUTO' && s.plays")
    check(not errors, f"{name}, nobody: no errors", errors)
    page.context.close()


def breaks(browser):
    """What each button does while the autopilot drives, and an obstacle for a person."""
    errors = []
    want = {"obstacle": ("STOP", "Obstacle ahead", []), "sensors": ("TAKE OVER", "The sensors disagree", []), "can": ("UNSURE", "CAN cable out", ["can"]),
            "wifi": ("UNSURE", "No Wi-Fi", ["bridge"]), "qnx": ("UNSURE", "QNX lost", ["qnx"]), "nobody": ("TAKE OVER", "The pilot is not answering", [])}
    for case, (word, cause, lost) in want.items():
        page = open_page(browser, (1440, 900), errors, reduced_motion="reduce" if case == "can" else "no-preference")
        sit(page)
        hand = Keys(page)
        hand.gear("d")
        hold(page)
        page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
        page.click("#press")
        page.wait_for_function("() => document.querySelector('#word').textContent === 'AUTO'")
        fault(page, case)
        page.wait_for_timeout(2600)
        s = page.evaluate(NOW)
        tags = page.eval_on_selector_all(".chain .lost", "(all) => all.map((li) => li.dataset.node)")
        check((s["word"], s["cause"], tags) == (word, cause, lost) and s["control"] == word and page.get_attribute(f"[data-id={case}]", "aria-pressed") == "true", f"breaks: {case} says {word}: {cause}", (s, tags))
        check((s["film"] == "drive") == (word == "TAKE OVER"), f"breaks: {case}, the car {'goes on' if word == 'TAKE OVER' else 'stands still'}", s)
        fault(page, case)
        page.wait_for_timeout(1500)
        back = page.inner_text("#word")
        check(back == {"obstacle": "AUTO", "nobody": "TAKE OVER", "sensors": "TAKE OVER"}.get(case, "DRIVER"), f"breaks: {case} mended, {'it goes on by itself' if case == 'obstacle' else 'and no AUTO without a person'}", back)
        page.context.close()
    page = open_page(browser, (1440, 900), errors)
    sit(page)
    hand = Keys(page)
    page.wait_for_timeout(2500)
    hand.gear("d")
    hand.gas(True)
    until(page, "obstacle: a person drives", "s.loop === 'driver' && s.plays")
    page.click("[data-id=obstacle]")
    until(page, "obstacle: towards it the car stops dead, with the throttle down", "s.word === 'STOP' && s.film === 'off' && !s.plays", 1500)
    hand.gas(False)
    page.wait_for_timeout(600)
    hand.gear("r")
    hand.gas(True)
    until(page, "obstacle: reverse gets it out, with the film backwards", "s.loop === 'back' && s.plays")
    until(page, "obstacle: and then it is out of the way", "document.querySelector('[data-id=obstacle]').getAttribute('aria-pressed') === 'false' && s.word === 'DRIVER'")
    hand.gas(False)
    page.click("#chain [data-node=qnx] button")
    until(page, "the path: its parts break here too", "s.word === 'UNSURE' && document.querySelector('[data-id=qnx]').getAttribute('aria-pressed') === 'true'")
    check(not errors, "breaks: no errors", errors)
    page.context.close()


def pace(browser):
    """The film goes as fast as the wheels, and each one comes only when it is needed."""
    errors = []
    page = open_page(browser, (1440, 900), errors)
    page.wait_for_function("() => document.querySelector('#show .brake').readyState > 2")
    page.wait_for_timeout(500)
    got = [n for n, _ in page.evaluate(WEIGHT)]
    check([n for n in got if n.startswith(FILMS)] == ["hero-loop.webm", "hero-brake.mp4"] and not {"car.wasm", "remote.css", "remote.js", "drive.js"} & set(got), "weight: before Drive it, only the film of the page", got)
    sit(page)
    page.wait_for_function("() => [...document.querySelectorAll('#show video')].every((v) => v.readyState > 1)", timeout=15000)
    films = [(n, size) for n, size in page.evaluate(WEIGHT) if n.startswith(FILMS)]
    check(len(films) == len(FILMS) and sum(n.endswith(".webm") for n, _ in films) == 5, "weight: the others come then, each one once and in one format", films)
    print("     films of driving, KB:", {n: size // 1024 for n, size in films[2:]}, flush=True)
    hand = Keys(page)
    hand.gear("d")
    rates = []
    for level in "123":
        page.keyboard.press(level)
        hand.gas(True)
        page.wait_for_timeout(700)
        rates.append(page.evaluate(NOW)["rate"])
        hand.gas(False)
    check(rates == [1, 1.5, 2], "pace: the film goes as fast as the wheels, in each of the three speeds", rates)
    check(not errors, "pace: no errors", errors)
    page.context.close()


def fits(browser, name, shots):
    for size in SIZES:
        errors = []
        page = open_page(browser, size, errors, reduced_motion="reduce")
        sit(page)
        page.wait_for_timeout(400)
        bad = page.evaluate(FITS)
        Keys(page).gear("d")
        hold(page)
        page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
        page.click("#press")
        page.wait_for_function("() => document.querySelector('#word').textContent === 'AUTO'")
        page.click("[data-id=laser]")
        page.wait_for_function("() => document.querySelector('#word').textContent === 'TAKE OVER'")
        bad += page.evaluate(FITS)
        still = page.evaluate("() => [...document.querySelectorAll('#show video')].every((v) => v.hidden) && document.querySelector('#show .film img').src.split('/').pop()")
        check(not bad and not errors and still == "take-over-loop-poster.webp", f"{name} {size[0]}x{size[1]}: it fits while somebody drives, and with reduced motion the picture is still and amber", (bad, errors, still))
        if shots and size in ((375, 812), (812, 375), (768, 1024)):
            page.screenshot(path=os.path.join(shots, f"drive-{name}-{size[0]}.png"))
        page.click("#leave")
        check(page.inner_text("#word") == "AUTO" and page.is_visible(".transport") and not page.is_visible(".wheel") and page.locator(".rc-screen").count() == 0 and page.evaluate("document.activeElement.id") == "drive",
              f"{name} {size[0]}x{size[1]}: and Replay goes back to the step where it was", page.evaluate(NOW))
        page.context.close()


def mouse_then_enter(browser):
    """Enter stays the button after the mouse pressed a paddle, a gear or a part that breaks: none of them keeps the key."""
    errors = []
    page = open_page(browser, (1440, 900), errors, url=URL + "viewer?mode=demo")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    page.wait_for_timeout(600)
    page.keyboard.press(" ")
    page.wait_for_selector(".rc-hold.is-visible")
    for key in "qqq":
        page.keyboard.press(key)
        page.wait_for_timeout(80)
    page.click(".rc-plus")
    page.click(".rc-minus")
    page.wait_for_timeout(300)
    page.keyboard.press("Enter")
    until(page, "mouse, then Enter: after a paddle, Enter gives it to the autopilot", "s.word === 'AUTO'")
    page.click("[data-id=laser]")
    until(page, "mouse, then Enter: the laser breaks: TAKE OVER", "s.word === 'TAKE OVER'", 2000)
    page.keyboard.down("w")
    page.wait_for_timeout(300)
    page.keyboard.up("w")
    page.keyboard.down("s")
    until(page, "mouse, then Enter: W takes it, and S stops it", "s.word === 'DRIVER' && !s.plays", 3000)
    page.keyboard.up("s")
    page.click("[data-id=laser]")
    page.wait_for_timeout(1500)
    page.keyboard.press(" ")
    page.wait_for_selector(".rc-hold.is-visible")
    page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
    page.keyboard.press("Enter")
    until(page, "mouse, then Enter: after the laser was mended with the mouse, Enter gives it back", "s.word === 'AUTO'", 3000)
    check(page.get_attribute("[data-id=laser]", "aria-pressed") == "false", "mouse, then Enter: and the laser stays mended")
    check(not errors, "mouse, then Enter: no errors", errors)
    page.context.close()


def rows_of(page):
    """The record of the drive, as its CSV file says it."""
    with page.expect_download() as d:
        page.click("[data-part=csv]")
    return list(csv.DictReader(io.StringIO(open(d.value.path(), encoding="utf-8", newline="").read())))


def abandoned(browser):
    """A give that starts and is then let go is no press: the record has what the car asked for, as live_server.py writes it."""
    errors = []
    page = open_page(browser, (1440, 900), errors, url=URL + "viewer?mode=demo")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    page.wait_for_timeout(800)
    page.keyboard.down(" ")
    page.wait_for_timeout(500)
    page.keyboard.press("Enter")
    page.wait_for_timeout(100)
    check("is-giving" in page.get_attribute(".rc-give", "class"), "abandoned: with the brake, the press puts the lever in D first")
    page.keyboard.up(" ")
    page.keyboard.down("w")
    page.wait_for_timeout(100)
    page.keyboard.up("w")
    page.wait_for_timeout(1500)
    check(page.inner_text("#word") == "DRIVER" and "is-giving" not in page.get_attribute(".rc-give", "class"), "abandoned: the throttle keeps the car with the person")
    page.click("#record")
    rows = rows_of(page)
    check(not [r for r in rows if r["button"]], "abandoned: and the record has no press", [(r["decision"], r["button"]) for r in rows])
    page.click("#record")
    page.keyboard.down("s")
    page.wait_for_timeout(600)
    page.keyboard.up("s")
    hold(page)
    page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
    page.click("#press")
    until(page, "abandoned: a give that goes on, with HOLD, gives it to the autopilot", "s.word === 'AUTO'", 3000)
    page.click("#record")
    rows = rows_of(page)
    check([(r["decision"], r["button"]) for r in rows if r["button"]] == [("AUTO", "give back")], "abandoned: and the record has that one press, on its AUTO",
          [(r["decision"], r["button"]) for r in rows])
    check(not errors, "abandoned: no errors", errors)
    page.context.close()


# The game screen (J1, J3, J4, J8): the scene on the whole screen under the bar of the page, the wheel in the bottom left corner, the
# strip and the pedals in the bottom right one, the state at the top in the middle, the path at the top left, the bar of faults at the
# bottom between the two corners, nothing over anything and nothing cut. In TAKE OVER the seconds stand on the pedals, and the wheel glows.
LAYOUT = """(takeOver) => {
  const bad = [], $ = (s) => document.querySelector(s), W = innerWidth, H = innerHeight;
  const box = (e) => (typeof e === 'string' ? $(e) : e).getBoundingClientRect();
  const text = (s) => { const r = document.createRange(); r.selectNodeContents($(s)); return r.getBoundingClientRect(); };
  const top = box('.top'), under = getComputedStyle($('.top')).position === 'fixed' ? 0 : top.bottom, scene = box('.scene'), film = box('.frame');
  if (scene.left > 0.5 || scene.right < W - 0.5 || scene.bottom < H - 0.5 || Math.abs(scene.top - under) > 0.5) bad.push('the scene does not cover the screen');
  if (film.right < W - 0.5 || film.bottom < H - 0.5 || film.top > under + 0.5 || film.left > 0.2 * W) bad.push('the picture does not cover it');
  // The pedals as they are drawn: the photo of the brake is wider than its place.
  const union = (...all) => all.filter(Boolean).map(box).reduce((a, b) => { const u = { left: Math.min(a.left, b.left), top: Math.min(a.top, b.top), right: Math.max(a.right, b.right), bottom: Math.max(a.bottom, b.bottom) }; return { ...u, width: u.right - u.left, height: u.bottom - u.top }; });
  const h = H - under, wheel = box('.rc-wheel'), pedals = union($('.rc-pedals'), $('.rc-brake .rc-photo'), $('.rc-accel .rc-photo')), strip = box('.rc-slots'), bar = box('.breaks');
  if (wheel.left > 0.06 * W || wheel.bottom < H - 0.08 * h) bad.push('the wheel is not in the bottom left corner');
  if (pedals.right < 0.94 * W || pedals.bottom < H - 0.08 * h) bad.push('the pedals are not in the bottom right corner');
  if (strip.right > pedals.left || pedals.left - strip.right > 40 || Math.abs(strip.bottom - pedals.bottom) > 0.06 * h) bad.push('the strip is not next to the brake');
  const word = text('#word'), mid = (b) => (b.left + b.right) / 2;
  if (Math.abs(mid(word) - W / 2) > 0.02 * W || word.top - under > 0.12 * h) bad.push('the state is not at the top in the middle');
  const chain = box('#chain');
  if (chain.left > 0.04 * W || chain.top - under > 0.2 * h) bad.push('the path is not at the top left');
  if (H - bar.bottom > 0.08 * h || bar.left < wheel.right || bar.right > strip.left) bad.push('the faults are not in a bar at the bottom, between the corners');
  const parts = { home: box('.home'), record: box('#record'), modes: box('.modes'), chain, badge: box('.badge'), word: box('#word'), cause: box('#cause'), hint: box('#hint'), wheel, strip, pedals, bar };
  if ($('#press').checkVisibility()) parts.press = box('#press');
  if ($('#more').checkVisibility()) parts.more = box('#more');
  if ($('.meters').checkVisibility()) parts.meters = box('.meters');
  if ($('.keys').checkVisibility() && getComputedStyle($('.keys')).visibility === 'visible') parts.keys = box('.keys');
  const names = Object.keys(parts);
  names.forEach((a, i) => names.slice(i + 1).forEach((b) => { const p = parts[a], q = parts[b];
    if (Math.min(p.right, q.right) - Math.max(p.left, q.left) > 1 && Math.min(p.bottom, q.bottom) - Math.max(p.top, q.top) > 1) bad.push(a + ' over ' + b); }));
  for (const [n, b] of Object.entries(parts)) if (b.width * b.height && (b.left < -0.5 || b.top < -0.5 || b.right > W + 0.5 || b.bottom > H + 0.5)) bad.push(n + ' is cut by the screen');
  for (const e of document.querySelectorAll('.breaks button, .press, .chain button, .top a, .top button')) if (e.checkVisibility() && e.scrollWidth > e.clientWidth + 1) bad.push('cut: ' + e.textContent);
  const count = box('.rc-count'), shown = getComputedStyle($('.rc-count')).opacity === '1';
  if (takeOver) {
    if (!shown || mid(count) < pedals.left || mid(count) > pedals.right || (count.top + count.bottom) / 2 < pedals.top || (count.top + count.bottom) / 2 > pedals.bottom) bad.push('the seconds are not where the pedals are');
    const ring = getComputedStyle($('.rc-ring'));
    if (ring.boxShadow === 'none' || ring.borderTopColor === 'rgba(0, 0, 0, 0)') bad.push('the wheel does not glow');
    if (Number(getComputedStyle($('.rc-pedals')).opacity) > 0.5) bad.push('the pedals are not waiting under the seconds');
  } else if (shown) bad.push('seconds out of TAKE OVER');
  return bad; }"""
GAME = ((1440, 900), (1920, 1080), (1280, 720), (1024, 768), (844, 390), (667, 375), (390, 844))


def game(browser, shots):
    for size in GAME:
        phone, where, errors = size in ((844, 390), (667, 375), (390, 844)), f"game {size[0]}x{size[1]}", []
        top = open_page(browser, size, errors, url=URL + "viewer?mode=demo", ready=".turn iframe" if phone else ".rc-screen",
                        device_scale_factor=2, **({"has_touch": True, "is_mobile": True} if phone else {}))
        page = demo(top) if phone else top
        page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
        check(page.locator("#drive:visible").count() == 0 and page.is_visible(".rc-wheel"), f"{where}: it opens with the game, and no Drive it")
        page.evaluate("window.focus()")
        top.wait_for_timeout(900)
        bad = page.evaluate(LAYOUT, False) + (page.evaluate(TAPS, top.evaluate(SCALE)) if phone else [])
        check(not bad, f"{where}, opens: the game screen, before anything is touched{', and each thing a finger presses is 44 px on the glass' if phone else ''}", bad)
        k = top.keyboard
        k.press(" ")
        top.wait_for_timeout(300)
        for _ in range(3):
            k.press("q")
            top.wait_for_timeout(80)
        k.down("w")
        until(page, f"{where}: it drives", "s.word === 'DRIVER' && s.film === 'drive'", 3000)
        bad = page.evaluate(LAYOUT, False)
        check(not bad and page.inner_text("#press") == "Return to auto", f"{where}, DRIVER: the game screen, and Return to auto under the word", bad)
        if shots:
            top.screenshot(path=os.path.join(shots, f"game-{size[0]}x{size[1]}-driver.png"))
        k.up("w")
        k.down("s")
        top.wait_for_timeout(700)
        k.up("s")
        top.wait_for_timeout(500)
        k.press(" ")
        page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
        page.click("#press") if not phone else Thumbs(top, page).tap("#press")
        until(page, f"{where}: Return to auto gives it, with HOLD", "s.word === 'AUTO'", 3000)
        check(page.inner_text("#press") == "Take control", f"{where}, AUTO: Take control under the word", page.inner_text("#press"))
        bad = page.evaluate(LAYOUT, False)
        check(not bad, f"{where}, AUTO: the same screen", bad)
        page.evaluate("document.querySelector('[data-id=laser]').click()")
        until(page, f"{where}: TAKE OVER", "s.word === 'TAKE OVER'", 2000)
        page.wait_for_function("() => getComputedStyle(document.querySelector('.rc-count')).opacity === '1'", timeout=3000)  # it fades in
        top.wait_for_timeout(100)
        bad = page.evaluate(LAYOUT, True)
        check(not bad and not page.is_visible("#press"), f"{where}, TAKE OVER: the seconds on the pedals, the wheel glows, and no button", bad)
        if shots:
            top.screenshot(path=os.path.join(shots, f"game-{size[0]}x{size[1]}-take-over.png"))
        page.evaluate("document.querySelector('[data-id=laser]').click()")
        k.down("w")
        page.wait_for_timeout(300)
        k.up("w")
        until(page, f"{where}: W takes it", "s.word === 'DRIVER'", 2000)
        page.evaluate("document.querySelector('[data-id=obstacle]').click()")
        until(page, f"{where}: an obstacle: STOP", "s.word === 'STOP'", 2000)
        bad = page.evaluate(LAYOUT, False)
        check(not bad and page.inner_text("#press") == "Clear obstacle", f"{where}, STOP: Clear obstacle under the word", (bad, page.inner_text("#press")))
        top.wait_for_timeout(1500)  # standing in front of it, the car is the person's again, and the button stays
        check(page.inner_text("#press") == "Clear obstacle", f"{where}: and Clear obstacle stays while it is in the way", (page.inner_text("#word"), page.inner_text("#press")))
        page.click("#press") if not phone else Thumbs(top, page).tap("#press")
        until(page, f"{where}: and it takes the obstacle away", "s.word !== 'STOP' && document.querySelector('[data-id=obstacle]').getAttribute('aria-pressed') === 'false'", 2000)
        check(not errors, f"{where}: no errors", errors)
        top.context.close()


# What a finger finds along the middle of each button of the record: on a phone lying down the record is a sheet over the game.
UNDER = """() => [...document.querySelectorAll('.drawer button')].filter((b) => b.checkVisibility()).flatMap((b) => [.1, .3, .5, .7, .9].map((x) => {
  const r = b.getBoundingClientRect(), e = document.elementFromPoint(r.left + r.width * x, (r.top + r.bottom) / 2);
  return e?.closest('.drawer') ? '' : `${b.textContent.trim() || b.getAttribute('aria-label')} under ${e?.closest('button')?.textContent.trim() || e?.className}`; })).filter(Boolean)"""


def sheet(browser):
    """Record while driving, on a phone lying down: the sheet is over the whole game, its bar of faults too."""
    for size in ((844, 390), (667, 375)):
        errors, where = [], f"sheet {size[0]}x{size[1]}"
        top = open_page(browser, size, errors, url=URL + "viewer?mode=demo", ready=".turn iframe", has_touch=True, is_mobile=True)
        page = demo(top)
        page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
        Thumbs(top, page).tap("#record")
        page.wait_for_selector(".drawer:not([hidden])")
        top.wait_for_timeout(500)
        under = page.evaluate(UNDER)
        check(not under and not errors, f"{where}: each button of the record is on top, where a finger finds it", (under, errors))
        top.context.close()


# What is read at the top of the game, with the record beside it: nothing over anything.
READ = """() => { const $ = (s) => document.querySelector(s), box = (e) => e.getBoundingClientRect(), bad = [];
  const parts = { chain: box($('#chain')), badge: box($('.badge')), word: box($('#word')), cause: box($('#cause')) };
  if ($('#press').checkVisibility()) parts.press = box($('#press'));
  const names = Object.keys(parts);
  names.forEach((a, i) => names.slice(i + 1).forEach((b) => { const p = parts[a], q = parts[b];
    if (Math.min(p.right, q.right) - Math.max(p.left, q.left) > 1 && Math.min(p.bottom, q.bottom) - Math.max(p.top, q.top) > 1) bad.push(a + ' over ' + b); }));
  return bad; }"""


def beside(browser):
    """Record while driving on a computer: the game is narrower beside the drawer, and the state still clears the path."""
    for size in ((1024, 768), (1100, 800), (1280, 720), (1440, 900)):
        errors, where = [], f"beside {size[0]}x{size[1]}"
        page = open_page(browser, size, errors, url=URL + "viewer?mode=demo", ready=".rc-screen")
        page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
        page.click("#record")
        page.wait_for_selector(".drawer:not([hidden])")
        page.wait_for_timeout(500)
        bad = page.evaluate(READ)
        check(not bad and not errors, f"{where}: with the record open, the state, the path and the label are each in their place", (bad, errors))
        page.context.close()


# With forced colours: what the game marks only with a colour, the gear, the R that is the way out, the faults that are on. Each must
# have a background of its own, mostly opaque and not the one of the page. Returns [what is marked, what of it is not].
MARKED = """() => { const c = document.createElement('i'); c.style.background = 'Canvas'; document.body.append(c); const canvas = getComputedStyle(c).backgroundColor; c.remove();
  const all = [...document.querySelectorAll('#show.driving .breaks [aria-pressed="true"], #show.driving .others:has([aria-pressed="true"]) .more-faults, #wheel .rc-gear.is-active:not(.is-behind), #wheel .rc-gear.is-suggested')]
    .filter((e) => e.checkVisibility()).map((e) => [e.dataset.id || (e.dataset.gear && 'gear ' + e.dataset.gear) || e.id, getComputedStyle(e).backgroundColor]);
  return [all.map(([n]) => n), all.filter(([, bg]) => bg === canvas || Number(bg.match(/rgba\\(.*, ([\\d.]+)\\)/)?.[1] ?? 1) < .5).map(([n, bg]) => n + ' ' + bg)]; }"""


def forced(browser):
    """With forced colours, the gear, the way out and the faults that are on are still told apart from the rest."""
    errors, seen, unmarked = [], set(), []
    page = open_page(browser, (1440, 900), errors, url=URL + "viewer?mode=demo", ready=".rc-screen", forced_colors="active")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    page.wait_for_timeout(900)

    def look():
        page.wait_for_timeout(500)  # the colours change with a transition
        marked, bad = page.evaluate(MARKED)
        seen.update(marked)
        unmarked.extend(bad)
    page.click(".rc-gear[data-gear=D]")
    hold(page)
    page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
    page.click("#press")
    page.wait_for_function("() => document.querySelector('#word').textContent === 'AUTO'")
    look()
    page.click("[data-id=obstacle]")
    page.wait_for_function("() => document.querySelector('#word').textContent === 'STOP'")
    page.wait_for_selector(".rc-gear.is-suggested")
    look()
    fault(page, "sensors")
    look()
    check({"gear D", "gear R", "obstacle", "more-faults"} <= seen and not unmarked and not errors, "forced colours: the gear, the way out and the faults that are on keep a colour of their own", (seen, unmarked, errors))
    page.context.close()


def offered(browser):
    """J8: the button under the word is offered only where it does what it says."""
    errors = []
    page = open_page(browser, (1440, 900), errors, url=URL + "viewer?mode=demo", ready=".rc-screen")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    page.wait_for_timeout(900)
    page.click("[data-id=laser]")
    page.click(".rc-gear[data-gear=D]")
    hold(page)
    page.wait_for_timeout(300)
    off = page.get_attribute(".rc-give", "aria-disabled") == "true"
    check(off and page.inner_text("#word") == "DRIVER" and page.get_attribute("#press", "aria-disabled") == "true",
          "offered: with the laser out the car cannot be given back, and Return to auto is off", (off, page.inner_text("#press"), page.get_attribute("#press", "aria-disabled")))
    page.click("[data-id=laser]")
    page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
    check(page.get_attribute("#press", "aria-disabled") == "false", "offered: mended, it is on again", page.get_attribute("#press", "aria-disabled"))
    page.context.close()
    # In the first seconds the key of the button is drawn beside it. Enter is the button of the car, which takes nothing away.
    page = open_page(browser, (1440, 900), errors, url=URL + "viewer?mode=demo", ready=".rc-screen")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    page.click("[data-id=obstacle]")
    page.wait_for_function("() => document.querySelector('#press').textContent === 'Clear obstacle'")
    key = "() => getComputedStyle(document.querySelector('.ask .key')).visibility === 'visible' && document.querySelector('.ask .key').checkVisibility()"
    check(page.is_visible(".keys") and not page.evaluate(key), "offered: Clear obstacle has no key Enter beside it, which would not clear it")
    page.click("#press")
    page.wait_for_function("() => document.querySelector('[data-id=obstacle]').getAttribute('aria-pressed') === 'false'")
    check(page.evaluate(key), "offered: and Enter is drawn again beside Return to auto", page.inner_text("#press"))
    # Another fault after the obstacle: the obstacle is still in the way, and only Clear obstacle takes it away.
    page.click(".rc-gear[data-gear=D]")
    hold(page)
    page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
    page.click("#press")
    page.wait_for_function("() => document.querySelector('#word').textContent === 'AUTO'")
    page.click("[data-id=obstacle]")
    page.wait_for_function("() => document.querySelector('#press').textContent === 'Clear obstacle'")
    fault(page, "sensors")
    page.wait_for_timeout(400)
    check(page.inner_text("#press") == "Clear obstacle", "offered: an obstacle and then another fault: Clear obstacle stays", (page.inner_text("#word"), page.inner_text("#press")))
    if page.is_visible("#press"):
        page.click("#press")
        page.wait_for_timeout(300)
    check(page.get_attribute("[data-id=obstacle]", "aria-pressed") == "false", "offered: and it clears the obstacle")
    check(not errors, "offered: no errors", errors)
    page.context.close()


def strip(browser):
    """J7: with a mouse, a letter alone moves the lever while the car stands still, as if the brake were pressed for it."""
    errors = []
    page = open_page(browser, (1440, 900), errors, url=URL + "viewer?mode=demo", ready=".rc-screen")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    page.wait_for_timeout(900)
    letters = []
    for letter in "RDN":
        page.click(f".rc-gear[data-gear={letter}]")
        page.wait_for_timeout(450)
        letters.append(page.text_content(".rc-letter"))
    check(letters == list("RDN"), "strip: a click on a letter, with nothing else, moves the lever there", letters)
    page.click(".rc-gear[data-gear=D]")
    page.keyboard.down("w")
    until(page, "strip: and it drives in D", "s.word === 'DRIVER' && s.plays", 2000)
    page.click(".rc-gear[data-gear=R]")
    page.wait_for_timeout(500)
    check(page.text_content(".rc-letter") == "D", "strip: rolling, a letter does not move it", page.text_content(".rc-letter"))
    check(page.inner_text("#hint") == "Release the throttle to move the lever", "strip: and it says why, which is not the brake", page.inner_text("#hint"))
    page.keyboard.up("w")
    # In AUTO the strip is drawn, dimmed: a letter takes the car, as any control does, and the car is still moving.
    page.keyboard.down("s")
    page.wait_for_timeout(1500)
    page.keyboard.up("s")
    hold(page)
    page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
    page.click("#press")
    page.wait_for_function("() => document.querySelector('#word').textContent === 'AUTO'")
    page.wait_for_timeout(1500)
    page.click(".rc-gear[data-gear=R]")
    page.wait_for_timeout(500)
    check(page.text_content(".rc-letter") == "D" and page.inner_text("#hint") == "Stand still to move the lever", "strip: in AUTO a letter takes the car, keeps D while it moves, and says why",
          (page.inner_text("#word"), page.text_content(".rc-letter"), page.inner_text("#hint")))
    check(not errors, "strip: no errors", errors)
    page.context.close()


def finger(browser, name):
    """With a finger, on a phone: the brake and the lever need two, so here the browser gets two."""
    errors = []
    top = open_page(browser, (812, 375), errors, ready=".turn iframe", has_touch=True, is_mobile=True)
    page = demo(top)  # on a phone the Demo is in its frame, here lying down as the phone is
    page.tap("#drive")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    check(not page.is_visible(".keys"), f"{name}: a phone has no keys, and none is drawn")
    page.wait_for_timeout(1500)
    client = top.context.new_cdp_session(top)

    def at(selector, up=.5):
        b = page.locator(selector).bounding_box()
        return {"x": b["x"] + b["width"] / 2, "y": b["y"] + b["height"] * up}

    def touch(kind, *points):
        client.send("Input.dispatchTouchEvent", {"type": kind, "touchPoints": list(points)})

    # When all leave at once the browser lifts them by their number: the lever first, and the brake after it.
    brake, gear, gas = {**at(".rc-brake"), "id": 2}, {**at(".rc-gear[data-gear=D]"), "id": 1}, {**at(".rc-accel-well", .05), "id": 1}
    touch("touchStart", brake)
    page.wait_for_timeout(500)
    touch("touchStart", brake, gear)
    page.wait_for_timeout(60)
    touch("touchEnd")
    page.wait_for_timeout(150)
    touch("touchStart", gas)
    until(page, f"{name}: two thumbs put it in D and drive it", "s.word === 'DRIVER' && s.loop === 'driver' && s.plays")
    touch("touchEnd")
    until(page, f"{name}: and it stops", "!s.plays")
    check(page.evaluate("scrollY") == 0 and not errors, f"{name}: the page does not move under them", errors)
    top.context.close()


def demo(top):
    """On a phone the Demo is a frame of the page (viewer.js, turn): what it shows and what it is told are in there."""
    frame = top.query_selector(".turn iframe").content_frame()
    frame.wait_for_selector("#cases button", state="attached")
    return frame


# Where a point of the Demo, as the person who holds the phone sideways sees it, is on the glass of the phone.
ON_GLASS = """([x, y]) => { const f = document.querySelector('.turn iframe'), t = getComputedStyle(f).transform;
  const p = new DOMMatrix(t === 'none' ? undefined : t).transformPoint(new DOMPoint(x, y)); return [p.x + f.offsetLeft, p.y + f.offsetTop]; }"""
NOTE = "() => { const n = document.querySelector('.turn p'); return getComputedStyle(n).visibility === 'visible' ? n.textContent : ''; }"
TURNED = "() => getComputedStyle(document.querySelector('.turn iframe')).transform"
# How big the frame is drawn on the glass, and what of it a finger presses that is smaller than 44 px there: high, and the letters
# of the strip, which stand in a column, also wide.
SCALE = "() => { const f = document.querySelector('.turn iframe'), b = f.getBoundingClientRect(); return Math.min(b.width, b.height) / Math.min(f.offsetWidth, f.offsetHeight); }"
TAPS = """(k) => [...document.querySelectorAll('.breaks button, .top a, .top button, .transport button, .press, .chain button, .rc-gear')]
  .filter((e) => { const b = e.getBoundingClientRect(); return b.width * b.height > 0 && (e.matches('.rc-gear') ? Math.min(b.width, b.height) : b.height) * k < 43.5; })
  .map((e) => { const b = e.getBoundingClientRect(); return `${e.id || e.textContent.trim()} ${Math.round(b.width * k)}x${Math.round(b.height * k)}`; })"""


class Thumbs:
    """Real touches of the browser on the glass, aimed at the Demo as it is seen lying down: the browser turns them back itself."""
    def __init__(self, top, page):
        self.top, self.page, self.cdp = top, page, top.context.new_cdp_session(top)

    def at(self, selector, x=.5, y=.5):
        b = self.page.eval_on_selector(selector, "(e) => { const b = e.getBoundingClientRect(); return [b.left, b.top, b.width, b.height]; }")
        return self.glass(b[0] + b[2] * x, b[1] + b[3] * y)

    def glass(self, x, y):
        return self.top.evaluate(ON_GLASS, [x, y])

    def send(self, kind, *points):
        self.cdp.send("Input.dispatchTouchEvent", {"type": kind, "touchPoints": [{"x": x, "y": y, "id": 1} for x, y in points]})

    def tap(self, selector, x=.5, y=.5):
        self.send("touchStart", self.at(selector, x, y))
        self.page.wait_for_timeout(90)
        self.send("touchEnd")
        self.page.wait_for_timeout(150)

    def drag(self, selector, x, y, by, steps=10):
        """Down at a point of the control, and along the Demo by (dx, dy) as the person sees it. The finger stays down."""
        b = self.page.eval_on_selector(selector, "(e) => { const b = e.getBoundingClientRect(); return [b.left, b.top, b.width, b.height]; }")
        x, y = b[0] + b[2] * x, b[1] + b[3] * y
        self.send("touchStart", self.glass(x, y))
        for i in range(1, steps + 1):
            self.page.wait_for_timeout(16)
            self.send("touchMove", self.glass(x + by[0] * i / steps, y + by[1] * i / steps))
        return lambda: self.send("touchEnd")


def turned(browser, shots):
    """J5: on a phone the Demo is always lying down. Held upright it is drawn turned a quarter, with a notice that stands upright
    for two seconds, and it is driven by touch as if the screen had turned: the browser turns each finger back."""
    for size in ((390, 844), (375, 667)):
        where, errors = f"turned {size[0]}x{size[1]}", []
        top = open_page(browser, size, errors, url=URL + "viewer?mode=demo", ready=".turn iframe", has_touch=True, is_mobile=True, device_scale_factor=2)
        check(top.evaluate(NOTE) == "Turn your phone", f"{where}: the notice says Turn your phone at once", top.evaluate(NOTE))
        seen = top.evaluate("performance.now()")
        page = demo(top)
        page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
        note = top.eval_on_selector(".turn p", "(n) => { const b = n.getBoundingClientRect(); return [b.width, b.height, n.parentElement.className]; }")
        check(note[0] > note[1] and note[2] == "turn", f"{where}: and it stands upright, over the frame and not in it", note)
        if shots and size == (390, 844):
            top.wait_for_timeout(700)
            top.screenshot(path=os.path.join(shots, "turned-390x844-notice.png"))
        wide = page.evaluate("[innerWidth, innerHeight]")
        corners = [top.evaluate(ON_GLASS, point) for point in ([0, 0], wide)]
        check(wide == [size[1], size[0]] and [[round(v) for v in c] for c in corners] == [[size[0], 0], [0, size[1]]],
              f"{where}: the Demo is the phone lying down, {wide[0]}x{wide[1]}, turned a quarter to the right: its top is the right edge of the glass", (wide, corners))
        top.wait_for_function(f"() => !({NOTE})()", timeout=4000)
        gone = (top.evaluate("performance.now()") - seen) / 1000
        check(1.6 < gone < 2.8, f"{where}: the notice goes after two seconds", f"{gone:.2f} s")
        bad = page.evaluate(FITS)
        box = top.eval_on_selector(".turn iframe", "(f) => { const b = f.getBoundingClientRect(); return [b.left, b.top, b.right, b.bottom].map(Math.round); }")
        check(not bad and box == [0, 0, size[0], size[1]], f"{where}: the controls fit, and nothing is cut", (bad, box))
        if shots and size == (390, 844):
            top.screenshot(path=os.path.join(shots, "turned-390x844.png"))
        if shots and size == (375, 667):
            top.screenshot(path=os.path.join(shots, "turned-375x667.png"))
        t = Thumbs(top, page)
        t.tap(".rc-brake")
        page.wait_for_selector(".rc-hold.is-visible", timeout=2000)
        check(page.inner_text(".rc-cause") == "Choose a gear", f"{where}: a touch on the brake gives HOLD", page.inner_text(".rc-cause"))
        letters = []
        for letter in "RD":
            t.tap(f".rc-gear[data-gear={letter}]")
            page.wait_for_timeout(250)
            letters.append(page.text_content(".rc-letter"))
        check(letters == ["R", "D"], f"{where}: a tap on a letter of P R N D moves the lever there", letters)
        page.wait_for_selector(".rc-give:not(.is-off)", state="attached")
        t.tap("#press")
        until(page, f"{where}: a tap on the button gives it to the autopilot", "s.word === 'AUTO' && s.plays")
        t.tap("[data-id=laser]")
        until(page, f"{where}: a tap on Laser out breaks it: TAKE OVER", "s.word === 'TAKE OVER' && document.querySelector('[data-id=laser]').getAttribute('aria-pressed') === 'true'", 2000)
        if shots and size == (390, 844):
            page.wait_for_timeout(1200)
            top.screenshot(path=os.path.join(shots, "turned-390x844-take-over.png"))
        check(page.is_visible("#record"), f"{where}: while it drives, Record is there")
        if page.is_visible("#record"):
            t.tap("#record")
            page.wait_for_selector(".steps li", timeout=2000)
            words = page.eval_on_selector_all(".steps li b", "(all) => all.map((b) => b.textContent)")
            with top.expect_download() as d:
                t.tap("[data-part=csv]")
            sources = {r["source"] for r in csv.DictReader(io.StringIO(open(d.value.path(), encoding="utf-8", newline="").read()))}
            check(words[-2:] == ["AUTO", "TAKE OVER"] and sources == {"Simulated, driven by you"}, f"{where}: while it drives, Record opens the record of this drive, and its file", (words, sources))
            t.tap("[data-part=close]")
            page.wait_for_selector(".drawer", state="hidden")
        # Along the top of the wheel, to the right as the person sees it: on the glass that is downwards. Of what does not turn.
        start, end = (t.at(".rc-wheel", x, .12) for x in (.5, .5 + 70 / page.eval_on_selector(".rc-wheel", "(e) => e.getBoundingClientRect().width")))
        lift = t.drag(".rc-wheel", .5, .12, (70, 0))
        right = float(page.get_attribute(".rc-rotor", "aria-valuenow"))
        until(page, f"{where}: a hand on the wheel takes it: DRIVER", "s.word === 'DRIVER'", 2000)
        lift()
        lift = t.drag(".rc-wheel", .5, .12, (-140, 0), 16)
        left = float(page.get_attribute(".rc-rotor", "aria-valuenow"))
        lift()
        check(right > 5 and left < right - 10 and end[1] > start[1] + 50 and abs(end[0] - start[0]) < 2,
              f"{where}: a real drag along the top of the wheel turns it to the right, and back to the left, as seen sideways", (right, left, start, end))
        lift = t.drag(".rc-accel-well", .5, .05, (0, 4), 2)
        until(page, f"{where}: a thumb on the throttle drives it", "s.word === 'DRIVER' && s.plays && s.loop === 'driver'")
        lift()
        until(page, f"{where}: and it stops when the thumb leaves", "!s.plays")
        check(page.evaluate("scrollY") == 0 and top.evaluate("scrollY") == 0, f"{where}: nothing moved the page under the thumbs")
        if size == (390, 844):  # the screen turns by itself: the frame only stops being turned, and the car goes on
            page.evaluate("window.same = true")
            top.set_viewport_size({"width": 844, "height": 390})
            top.wait_for_timeout(400)
            check(top.evaluate(TURNED) == "none" and page.evaluate("[innerWidth, innerHeight, window.same]") == [844, 390, True] and not top.evaluate(NOTE),
                  f"{where}: when the screen turns by itself, nothing is turned and the same car goes on, without a notice", (top.evaluate(TURNED), page.evaluate("[innerWidth, innerHeight, window.same]")))
            top.set_viewport_size({"width": 390, "height": 844})
            top.wait_for_timeout(200)
            check(top.evaluate(NOTE) == "Turn your phone" and top.evaluate(TURNED) != "none", f"{where}: and upright again, turned again with its notice")
        check(not errors, f"{where}: no errors, and nothing was sent", errors)
        top.context.close()
    for size in ((844, 390), (667, 375)):
        where, errors = f"lying {size[0]}x{size[1]}", []
        top = open_page(browser, size, errors, url=URL + "viewer?mode=demo", ready=".turn iframe", has_touch=True, is_mobile=True, device_scale_factor=2)
        page = demo(top)
        page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
        top.wait_for_timeout(300)
        bad = page.evaluate(FITS)
        check(top.evaluate(TURNED) == "none" and not top.evaluate(NOTE) and page.evaluate("[innerWidth, innerHeight]") == list(size) and not bad,
              f"{where}: a phone that is already lying down: nothing is turned, no notice, and the layout of a phone lying down", (top.evaluate(TURNED), bad))
        t = Thumbs(top, page)
        t.tap(".rc-brake")
        page.wait_for_selector(".rc-hold.is-visible", timeout=2000)
        lift = t.drag(".rc-wheel", .5, .12, (70, 0))
        check(float(page.get_attribute(".rc-rotor", "aria-valuenow")) > 5, f"{where}: and the wheel turns to the right")
        lift()
        if shots and size == (844, 390):
            top.screenshot(path=os.path.join(shots, "lying-844x390.png"))
        check(not errors, f"{where}: no errors", errors)
        top.context.close()
    # Smaller phones, and an iPhone SE with the bars of Safari: the Demo gets the room of the smallest phone lying down, scaled.
    for size in ((360, 740), (375, 553), (320, 568)):
        where, errors = f"turned {size[0]}x{size[1]}", []
        top = open_page(browser, size, errors, url=URL + "viewer?mode=demo", ready=".turn iframe", has_touch=True, is_mobile=True)
        page = demo(top)
        page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
        top.wait_for_timeout(300)
        bad, wide = page.evaluate(FITS), page.evaluate("[innerWidth, innerHeight]")
        box = top.eval_on_selector(".turn iframe", "(f) => { const b = f.getBoundingClientRect(); return [b.left, b.top, b.right, b.bottom].map(Math.round); }")
        check(not bad and wide[0] >= 667 and box == [0, 0, size[0], size[1]] and not errors, f"{where}: it fits, at least 667 px wide inside, and it fills the glass", (bad, wide, box, errors))
        bad = page.evaluate(LAYOUT, False)
        check(not bad, f"{where}: and inside it is the game screen of a phone lying down", bad)
        k = top.evaluate(SCALE)
        small = page.evaluate(TAPS, k)
        page.click("#leave")
        page.wait_for_timeout(300)
        small += page.evaluate(TAPS, k)
        check(not small, f"{where}: drawn {k:.2f} as big, what a finger presses is still 44 px on the glass, driving and in the replay", small)
        top.context.close()
    # Not a phone: a computer, a tablet, or a narrow window with a mouse. Nothing changes there.
    for size, touch in (((1440, 900), False), ((1024, 768), False), ((768, 1024), True), ((390, 844), False)):
        errors = []
        page = open_page(browser, size, errors, url=URL + "viewer?mode=demo", ready=".rc-screen", **({"has_touch": True, "is_mobile": True} if touch else {}))
        check(page.locator(".turn").count() == 0 and page.is_visible(".wheel") and not errors, f"not turned {size[0]}x{size[1]}{' with touch' if touch else ''}: no frame, the page as it was", (page.locator(".turn").count(), page.is_visible(".wheel"), errors))
        if shots and size == (1440, 900):
            page.wait_for_timeout(600)
            page.screenshot(path=os.path.join(shots, "desktop-1440x900.png"))
        page.context.close()


def without(browser):
    """A browser that cannot compile it, or a file that is missing: the replay goes on."""
    for name, script, block in (("no WebAssembly", "delete window.WebAssembly", None), ("no car.wasm", "", "**/car.wasm")):
        page = browser.new_context(viewport={"width": 1440, "height": 900}).new_page()
        page.add_init_script(script)
        if block:
            page.route(block, lambda r: r.fulfill(status=404))
        page.goto(VIEWER)
        page.click("#drive")
        expect(page.locator("#what")).to_contain_text("cannot run the car")
        check(page.is_visible(".transport") and not page.is_visible(".wheel"), f"without: {name}, and the replay stays")
        page.click("#next")
        check(page.inner_text("#word") == "STOP", f"without: {name}, and it goes on")
        page.context.close()
    page = browser.new_context().new_page()
    page.goto(URL + "viewer?mode=live&step=1")
    page.wait_for_selector("#cases button")
    check(not page.is_visible("#drive"), "live: nobody drives the recorded run")
    page.context.close()


def main():
    shots = sys.argv[1] if len(sys.argv) > 1 else None
    server = subprocess.Popen([sys.executable, os.path.join(HERE, "..", "live_server.py"), "--port", str(PORT)], stdout=subprocess.PIPE)
    try:
        if not server.stdout.readline():
            sys.exit(f"check_drive: port {PORT} is taken, so nothing here would count")
        with sync_playwright() as p:
            chromium = p.chromium.launch()
            opens(chromium, "chromium", shots)
            thirty_seconds(chromium, "keys", shots)
            thirty_seconds(chromium, "mouse", None, Mouse)
            thirty_seconds(chromium, "phone upright", shots, Mouse, (375, 812))
            nobody(chromium, "keys")
            breaks(chromium)
            pace(chromium)
            finger(chromium, "fingers")
            fits(chromium, "chromium", shots)
            game(chromium, shots)
            sheet(chromium)
            beside(chromium)
            forced(chromium)
            strip(chromium)
            offered(chromium)
            mouse_then_enter(chromium)
            abandoned(chromium)
            turned(chromium, shots)
            without(chromium)
            chromium.close()
            for name in ("firefox", "webkit"):
                browser = getattr(p, name).launch()
                thirty_seconds(browser, name, None)
                fits(browser, name, None)
                browser.close()
    finally:
        server.kill()
        server.wait()
    print(f"{len(failed)} failed" if failed else "all passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
