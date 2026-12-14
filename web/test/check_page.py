#!/usr/bin/env python3
"""check_page.py: the pages in a real browser: the landing and every step of the viewer at every width, keyboard, reduced
motion, the wait for the button, a changed line of the record, the two files of the data, the run recorded from the real QNX,
and the live view with a made-up one. Starts and stops its own server.
Run: python web/test/check_page.py [folder for screenshots]   Needs Playwright with Chromium, Firefox and WebKit, and the ports 8021
(or the one in CHAKA_PORT) and 8013 free. Driving the car of the demo is in check_drive.py.
"""
import csv
import http.server
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading

from check_tour import tour
from playwright.sync_api import Error, expect, sync_playwright

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = int(os.environ.get("CHAKA_PORT", 8021))
SERVER, URL = os.path.join(HERE, "..", "live_server.py"), f"http://127.0.0.1:{PORT}/"
VIEWER, LIVE = URL + "viewer?mode=demo", URL + "viewer?mode=live"
STORY = VIEWER + "#story"  # the Demo opens with the controls (check_drive.py); this is the replay, as it was when it opened
RUN, REAL = (json.load(open(os.path.join(HERE, "..", "site", "data", name), encoding="utf-8")) for name in ("run.json", "real-run.json"))
STEPS = [s for c in RUN["cases"] for s in c["steps"]]
TOTAL = len(STEPS)
FAULT = next(i for i, s in enumerate(STEPS, 1) if s["reason"] == "sensors disagree")
SIZES = [(256, 500), (320, 640), (375, 812), (390, 844), (430, 932), (759, 900), (768, 1024), (800, 691), (1024, 768), (1366, 625), (1440, 900), (1920, 1080)]
ONE_SCREEN = [(1024, 768), (1366, 625), (1440, 900), (1920, 1080)]
failed = []

# What must be empty on every step: small targets, sideways scroll, text cut or covered, overlapping layers.
MEASURE = """() => {
  const bad = [], box = (e) => e.getBoundingClientRect(), shown = (e) => box(e).height > 0;
  for (const e of document.querySelectorAll('a,button')) if (shown(e) && box(e).height < 44) bad.push('small ' + e.textContent);
  if (document.documentElement.scrollWidth > document.documentElement.clientWidth) bad.push('sideways scroll');
  if (document.querySelectorAll('h1').length !== 1) bad.push('h1');
  const layers = ['.top', '.badge', '.card', '.chain', '.now', '.transport', '.cases'].map((s) => [s, box(document.querySelector(s))]);
  layers.forEach(([s, a], i) => layers.slice(i + 1).forEach(([t, b]) => {
    if (a.right > b.left + 1 && b.right > a.left + 1 && a.bottom > b.top + 1 && b.bottom > a.top + 1) bad.push(s + ' over ' + t); }));
  const card = box(document.querySelector('.card')), stage = document.querySelector('.stage');
  for (const s of ['.word', '.cause', '.press', '.hint']) { const r = document.createRange(); r.selectNodeContents(document.querySelector(s));
    const b = r.getBoundingClientRect(); if (b.right > card.right || b.bottom > card.bottom) bad.push(s + ' out of the card'); }
  for (const d of document.querySelectorAll('.device')) for (const s of ['word', 'cause'])
    if (d.dataset[s] !== document.getElementById(s).textContent) bad.push('the small screen says ' + d.dataset[s]);
  if (getComputedStyle(stage).display !== 'contents' && card.height && card.top < box(stage).top) bad.push('card out of the stage');
  return bad; }"""

# The same for the landing. The box of the car is in pixels of data/scene.json.
LANDING = """() => {
  const bad = [], $ = (s) => document.querySelector(s), box = (e) => e.getBoundingClientRect();
  for (const e of document.querySelectorAll('a,button')) if (box(e).height > 0 && box(e).height < 44) bad.push('small ' + e.textContent);
  if (document.documentElement.scrollWidth > document.documentElement.clientWidth) bad.push('sideways scroll');
  if (document.querySelectorAll('h1').length !== 1) bad.push('h1');
  const f = box($('.photo .frame')), s = f.width / 2000;
  const part = (x, y, w, h) => ({ left: f.left + x * s, top: f.top + y * s, right: f.left + (x + w) * s, bottom: f.top + (y + h) * s });
  const layers = { title: box($('h1')), lead: box($('.lead')), go: box($('.go')), chain: box($('.chain')), answer: box($('.answer')), strip: box($('.strip')),
    label: box($('.about .tag')), hold: box($('#hold')), car: part(160, 500, 475, 425) };
  const list = Object.entries(layers).filter(([n]) => innerWidth >= 1024 || n !== 'car');
  list.forEach(([n, a], i) => list.slice(i + 1).forEach(([m, b]) => {
    if (a.right > b.left + 1 && b.right > a.left + 1 && a.bottom > b.top + 1 && b.bottom > a.top + 1) bad.push(n + ' over ' + m); }));
  if (layers.answer.right > innerWidth || layers.chain.right > innerWidth) bad.push('path cut');
  for (const e of document.querySelectorAll('.said, .state, .doors section, .tag')) if (e.scrollWidth > e.clientWidth + 1) bad.push('text out of ' + e.className);
  if (innerWidth < 1024) return bad;
  const path = box($('.path')), end = part(682, 908, 0, 0);
  if (Math.hypot(path.left - end.left, path.bottom - end.top) > 2) bad.push('the line is broken');
  if (layers.title.right > f.left + 160 * s) bad.push('title over the car');
  if (Math.abs(layers.strip.bottom + scrollY - innerHeight) > 2 && innerWidth / innerHeight > 1.4) bad.push('first screen ' + layers.strip.bottom);
  return bad; }"""


NOTES = """() => {
  const bad = [], d = document.querySelector('#honesty'), b = d.getBoundingClientRect(), close = document.querySelector('#close').getBoundingClientRect();
  if (!d.open || b.left < 0 || b.right > innerWidth || b.top < 0 || b.bottom > innerHeight || d.scrollWidth > d.clientWidth) bad.push('notes out of the screen');
  if (innerWidth >= 640 && innerHeight >= 700 && d.scrollHeight > d.clientHeight) bad.push('the notes scroll');
  d.scrollTop = 9999;
  if (close.height < 44 || document.querySelector('#close').getBoundingClientRect().top < b.top) bad.push('the cross goes away');
  return bad; }"""


def check(ok, name, why=""):
    print("PASS" if ok else "FAIL", name, why if not ok else "", flush=True)
    if not ok:
        failed.append(name)


def serve(*more, port=PORT):
    p = subprocess.Popen([sys.executable, SERVER, "--port", str(port), *more], stdout=subprocess.PIPE)
    if not p.stdout.readline():
        sys.exit(f"check_page: port {port} is taken, so nothing here would count")
    return p


def open_page(browser, size, errors, url=STORY, **context):
    page = browser.new_context(viewport=dict(zip(("width", "height"), size)), **context).new_page()
    page.on("console", lambda m: errors.append(m.text) if m.type in ("error", "warning") else None)
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.on("request", lambda r: None if r.url.startswith((URL, "blob:")) else errors.append("outside request " + r.url))
    page.goto(url)
    page.wait_for_selector({STORY: "#cases button", LIVE: "#show:not([hidden])"}.get(url, "body"), state="attached")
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


def landing(browser, name, shots):
    for size in SIZES:
        errors = []
        page = open_page(browser, size, errors, URL, reduced_motion="reduce")
        expect(page.locator("button.state")).to_have_count(3)
        bad, tops = page.evaluate(LANDING), set()
        for i, word in enumerate(("STOP", "DRIVER", "UNSURE")):
            page.click(f".state >> nth={i}")
            bad += [f"{word}: {b}" for b in page.evaluate(LANDING)]
            tops.add(page.evaluate("document.querySelector('#proof-title').getBoundingClientRect().top + scrollY"))
            if page.evaluate("new Set([...document.querySelectorAll('button.state')].map((b) => getComputedStyle(b).borderColor)).size") != 2:
                bad.append(f"{word}: picked, and its border does not say it")
        if size[0] >= 375 and max(tops) - min(tops) > 1:
            bad.append(f"the page jumps from state to state {tops}")
        if shots:
            page.evaluate("scrollTo(0, 0)")
            page.screenshot(path=os.path.join(shots, f"landing-{size[0]}.png"), full_page=True)
        page.click(".truth")
        bad += page.evaluate(NOTES)
        if shots:
            page.screenshot(path=os.path.join(shots, f"notes-{size[0]}.png"))
        check(not bad and not errors, f"{name} landing {size[0]}x{size[1]}", bad[:4] + errors[:3])
        page.context.close()


def story(browser):
    """What the landing does: the player, the limits, the links, and the page without JavaScript."""
    errors = []
    page = open_page(browser, (1440, 900), errors, URL, reduced_motion="reduce")
    said, pressed = page.locator("#said"), page.locator(".state[aria-pressed=true] b")
    expect(said).to_contain_text("STOP")
    page.wait_for_timeout(6000)
    small = page.eval_on_selector_all(".device", "(all) => all.map((d) => d.dataset.word + ': ' + d.dataset.cause + ' ' + d.dataset.clip)")
    check(small == ["STOP: Obstacle ahead stop_loop"], "landing: the small screen says what is beside it", small)
    check(pressed.inner_text() == "STOP" and page.evaluate("document.getAnimations().length") == 0, "landing: with reduced motion the player waits")
    for i, (word, line) in enumerate((("STOP", "QNX 8.0 · STOP · obstacle ahead · 200 mm / 210 mm"), ("DRIVER", "QNX 8.0 · DRIVER · sensors disagree · 900 mm / 200 mm"),
                                      ("UNSURE", "No answer from QNX · Wi-Fi lost"))):
        page.focus(f".state >> nth={i}")
        page.keyboard.press("Enter")
        got = said.inner_text().replace("\u00a0", " ")
        check((pressed.inner_text(), got) == (word, line) and word in page.inner_text("#picked"), f"landing: {word} shows its line", got)
    check(page.inner_text("#tag") == "Simulated preview", "landing: the scene says that it is simulated")
    open_, focus = lambda: page.is_visible("#honesty .says"), lambda: page.evaluate("document.activeElement.id || document.activeElement.className || document.activeElement.textContent")
    for link, name in ((".links a >> nth=2", "What is real"), (".truth", "truth")):
        page.focus(link)
        page.keyboard.press("Enter")
        got = [open_(), focus(), page.locator("#honesty .says").count()]
        page.keyboard.press("Tab")
        got.append(focus())
        page.keyboard.press("Escape")
        check(got + [open_(), focus()] == [True, "notes-title", 7, "close", False, name], f"landing: {name} opens the notes with the keyboard, and Esc goes back", got + [open_(), focus()])
    page.click(".truth")
    page.mouse.click(20, 450)
    check(not open_(), "landing: a click outside closes the notes")
    page.click(".truth")
    page.click("#close")
    check(not open_() and page.url == URL, "landing: and so does the cross", page.url)
    for link in ("Story", "Rules"):
        page.click(f".links a:text-is('{link}')")
        check(page.evaluate("document.querySelector(location.hash).getBoundingClientRect().top") >= 64, f"landing: {link} stops under the bar")
    links = page.eval_on_selector_all("main a, .top .pill", "(all) => all.map((a) => [a.textContent, a.getAttribute('href')])")
    want = {"Open viewer": "demo", "Try demo": "demo", "See the real run": "live", "Enter demo": "demo", "Simulated autopilot \u00b7 Real QNX 8.0 VM \u00b7 Single-point laser Read notes": None}
    check(dict(map(tuple, links)) == {text: f"/viewer?mode={mode}" if mode else "#honesty" for text, mode in want.items()} and len(links) == 6, "landing: every button goes to its mode", links)
    page.context.close()

    page = open_page(browser, (1440, 900), errors, URL)
    page.evaluate("document.querySelector('#story').scrollIntoView({ behavior: 'instant' })")
    said, pressed = page.locator("#said"), page.locator(".state[aria-pressed=true] b")
    for text in ("AUTO", "STOP", "AUTO", "DRIVER", "AUTO", "No answer"):
        expect(said).to_contain_text(text, timeout=6000)
    check(True, "landing: the player goes through the three states, each from the clear road")
    page.click(".state >> nth=1")
    page.wait_for_timeout(9000)
    check(pressed.inner_text() == "DRIVER", "landing: it stays on the one picked")
    page.click("#play")
    line = said.inner_text()
    page.wait_for_timeout(5000)
    check(said.inner_text() == line and page.get_attribute("#play", "aria-label") == "Play", "landing: pause stops it")
    page.goto(URL + "#honesty")
    page.reload()
    expect(page.locator("#honesty .says").first).to_be_visible()
    page.keyboard.press("Escape")
    expect(page).to_have_url(URL)  # the dialog says that it closed a moment after it does
    check(True, "landing: the link of the viewer finds the notes open, and closing them cleans the address")
    page.context.close()

    page = browser.new_context(java_script_enabled=False, viewport={"width": 375, "height": 812}).new_page()
    page.goto(URL)
    check(page.evaluate("document.querySelector('.photo .film img').naturalWidth") == 1920 and page.inner_text("#rules").count("\n") >= 2 and not page.is_visible("#play") and page.is_visible("#honesty .says") and page.evaluate(LANDING) == [],
          "landing without JavaScript: the picture, the three rules, the links and the notes", page.evaluate(LANDING))
    page.context.close()
    check(not errors, "landing: no errors in the console", errors)


def clip(folder, name, *more):
    """A short film made here, only for the tests. Nothing without ffmpeg."""
    path = os.path.join(folder, name)
    if not shutil.which("ffmpeg"):
        return None
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=24:d=1", *more, "-c:v", "libvpx", "-b:v", "400k", "-y", path], check=True)
    return path


def film(browser):
    """The place of the real car in the second screen: the file and one line of data/hardware.json, and nothing else."""
    with tempfile.TemporaryDirectory() as folder:
        path = clip(folder, "hardware.webm")
        if not path:
            return print("SKIP film: no ffmpeg on this computer", flush=True)
        data = {**json.load(open(os.path.join(HERE, "..", "site", "data", "hardware.json"), encoding="utf-8")), "video": "assets/hardware.webm"}
        for there in (True, False):
            page = browser.new_context(viewport={"width": 1440, "height": 900}).new_page()
            page.route("**/data/hardware.json", lambda r: r.fulfill(json=data))
            page.route("**/assets/hardware.webm", lambda r: r.fulfill(path=path, content_type="video/webm") if there else r.fulfill(status=404))
            page.goto(URL)
            page.evaluate("document.querySelector('#story').scrollIntoView({ behavior: 'instant' })")
            if there:
                page.wait_for_selector(".view > video")
                check((page.inner_text("#tag"), page.is_visible(".said"), page.locator("button.state").count(), page.evaluate("document.querySelector('.view > video').controls")) == ("Real hardware", False, 0, True) and page.evaluate(LANDING) == [],
                      "film: the file and one line put the real car there", page.evaluate(LANDING))
            else:
                expect(page.locator("button.state")).to_have_count(3)
                check((page.inner_text("#tag"), page.locator(".view > video").count()) == ("Simulated preview", 0), "film: without the file the drawing stays, and says what it is")
            page.context.close()


# What moves: the word and the cause of the card and of the small screen, what shows on it, and the film of the car that drives.
PICTURE = """() => {
  const $ = (s) => document.querySelector(s), d = $('#show .device'), seen = (e) => Boolean(e) && getComputedStyle(e).opacity === '1';
  const block = $('[data-prop=block]'), film = $('#show .film'), videos = [...film.querySelectorAll('video')];
  return { card: [$('#word').textContent, $('#cause').textContent], small: d && [d.dataset.word, d.dataset.cause], clip: seen(d) ? d.dataset.clip : null,
    icon: seen($('#show .screen')) && [...document.querySelectorAll('#show .screen path')].filter(seen).map((p) => p.dataset.icon).join(), table: $('.table').naturalWidth,
    film: film.dataset.film, shown: +getComputedStyle(film).opacity, plays: videos.filter((v) => !v.paused).map((v) => v.className).join(), block: seen(block) }; }"""

# The film at rest for a word: it plays and hides the picture whole, or it is gone and nothing in it moves.
RESTS = """({ clip, drives }) => {
  const $ = (s) => document.querySelector('#show ' + s), loop = $('.loop.on'), opacity = getComputedStyle($('.film')).opacity;
  return $('.device').dataset.clip === clip && $('.film').dataset.film === (drives ? 'drive' : 'off') && opacity === (drives ? '1' : '0') && loop.paused === !drives && $('.brake').paused; }"""

# Presses a button and looks at every frame after it: what the film shows, how much of it and of the brake clip is seen, and what plays.
FRAMES = """([press, time]) => new Promise((done) => {
  const $ = (s) => document.querySelector('#show ' + s), film = $('.film'), [loop, brake] = [$('.loop'), $('.brake')], list = [];
  document.querySelector(press).click();
  const from = performance.now(), look = () => {
    list.push({ film: film.dataset.film, shown: +getComputedStyle(film).opacity, over: +getComputedStyle(brake).opacity, loop: !loop.paused, brake: !brake.paused, at: brake.currentTime });
    performance.now() - from < time ? requestAnimationFrame(look) : done(list); };
  look(); })"""


# How many lights of a fault breathe now, and in which colour.
PULSE = """() => document.getAnimations().filter((a) => a.effect.target?.className === 'pulse')
  .map((a) => getComputedStyle(a.effect.target).getPropertyValue('--tone') === getComputedStyle(document.documentElement).getPropertyValue('--' + a.effect.target.closest('[data-tone]').dataset.tone))"""


def picture(browser):
    """The small screen, the film and the card say the same; without depth or without files the page stays as it was."""
    errors = []
    page = open_page(browser, (1440, 900), errors, VIEWER + "&step=1")
    page.wait_for_function("() => document.querySelector('#show .loop')?.currentTime > .2")
    for i, step in enumerate(STEPS):
        if i:
            page.click("#next")
        at_once, light = page.evaluate(PICTURE), page.evaluate(PULSE)
        fault = step["decision"] in (None, "TAKEOVER") or step["reason"] in ("sensors disagree", "car silent", "nobody took over") or "still" in step
        fault = fault and not step.get("raised")  # the same fault, that insists
        if step.get("raised"):
            light = []  # the one of the step before may not have ended
        check(light == [True] * fault, f"picture: step {i + 1}, {'the fault starts with its light' if fault else 'no fault and no light'}", light)
        word = page.inner_text("#word")
        page.wait_for_function(RESTS, arg={"clip": {"AUTO": "auto_loop", "STOP": "stop_loop", "DRIVER": "home_loop", "TAKE OVER": "auto_loop"}.get(word, "unsure_loop"), "drives": word in ("AUTO", "TAKE OVER")}, timeout=8000)
        page.wait_for_timeout(400)
        rest = page.evaluate(PICTURE)
        check(at_once["card"] == at_once["small"] == rest["card"] == rest["small"] and rest["block"] == (step["scene"] == "block"),
              f"picture: step {i + 1}, {' / '.join(rest['card'])}: one word and one cause, and the car {'drives' if rest['plays'] else 'stands still'}", (at_once, rest))
    page.context.close()
    check(not errors, "picture: no errors in the console", errors)

    for name, size in (("out of sight", (375, 500)), ("out of sight, reduced motion", (375, 500))):
        page = open_page(browser, size, errors, VIEWER + "&step=1", reduced_motion="reduce" if "reduced" in name else "no-preference")
        page.wait_for_selector(".device[data-clip=auto_loop]")
        page.evaluate("scrollTo(0, 5000)")
        page.wait_for_timeout(1500)
        check(page.evaluate(PICTURE)["plays"] == "", f"picture: {name}, the film waits")
        page.evaluate("document.querySelector('#cases button:nth-child(4)').click(); document.querySelector('#next').click()")
        page.wait_for_timeout(1500)
        clip = page.get_attribute(".device", "data-clip")
        check(clip == "unsure_loop", f"picture: {name}, the small screen does not keep the old picture", clip)
        page.context.close()

    flat = "const m = matchMedia; matchMedia = (q) => q.includes('transform-3d') ? { matches: false } : m(q);"
    for name, script, block in (("without depth", flat, None), ("without the clips", "", "**/*.clip"), ("without the film", "", re.compile(r"/hero-(loop|brake|poster)"))):
        page = browser.new_context(viewport={"width": 1440, "height": 900}).new_page()
        page.add_init_script(script)
        if block:
            page.route(block, lambda r: r.fulfill(status=404))
        page.goto(VIEWER + f"&step={FAULT}")
        page.wait_for_timeout(2000)
        got = page.evaluate(PICTURE)
        want = ("home_loop", False) if name == "without the film" else (None, "driver")
        check((got["clip"], got["icon"], got["table"], got["film"], got["shown"], got["plays"]) == (*want, 1920, "off", 0, "") and got["card"] == ["DRIVER", "The sensors disagree"], f"picture: {name}, what was there stays", got)
        page.context.close()


FILMS = "() => performance.getEntriesByType('resource').filter((e) => /(story|hero-loop|hero-brake)\\./.test(e.name)).map((e) => [e.name.split('/').pop(), e.startTime >= performance.getEntriesByType('navigation')[0].loadEventStart])"
FIRST = "() => { const [page] = performance.getEntriesByType('navigation'); return page.encodedBodySize + performance.getEntriesByType('resource').filter((e) => e.startTime < page.loadEventStart).reduce((sum, e) => sum + e.encodedBodySize, 0); }"
HOLDS = "() => [document.querySelector('#film video').paused, document.querySelector('#hold').getAttribute('aria-label'), document.querySelector('#hold').hidden]"


def hero(browser):
    """The film of the first screen: after the page, in one format, with a button that stops it; and only its first frame for who wants little."""
    errors = []
    page = open_page(browser, (1440, 900), errors, URL)
    page.wait_for_selector("#hold:not([hidden])")
    page.wait_for_function("() => document.querySelector('#film video').currentTime > .3")
    video = page.evaluate("(({ muted, loop, playsInline, videoWidth }) => [muted, loop, playsInline, videoWidth])(document.querySelector('#film video'))")
    check(video == [True, True, True, 1920] and page.inner_text(".about .tag") == "Illustration", "hero: the film plays without sound, again and again, and says what it is", video)
    check(page.evaluate(FILMS) == [["story.webm", True]], "hero: it comes after the page, in one format, and only once", page.evaluate(FILMS))
    check(0 < page.evaluate(FIRST) < 400_000, "hero: what comes before the page is ready is light", page.evaluate(FIRST))
    told, line = [], []
    for second in (1, 3.2, 5.6, 7.2, 8.8, 11, 14):  # it plays on for 0.7 s before it is read
        page.evaluate("(t) => { document.querySelector('#film video').currentTime = t; }", second)
        page.wait_for_timeout(700)
        told.append(page.evaluate("() => [document.querySelector('#photo').dataset.tone, document.querySelector('#word').textContent, document.querySelector('#cause').textContent]"))
        line.append(page.evaluate("() => getComputedStyle(document.querySelector('.hero .leader')).opacity"))
    auto = ["auto", "AUTO", "Path clear"]
    check(told == [auto, ["stop", "STOP", "Obstacle ahead"], auto, ["unsure", "TAKE OVER", "A sensor is missing"], ["unsure", "TAKE OVER", "Slowing down"], ["driver", "DRIVER", "You are driving"], auto],
          "hero: the words tell what the film shows", told)
    check(line[:5] == ["1"] * 5 and line[5] == "0", "hero: the line to the car goes while the camera is behind it", line)
    while page.evaluate("document.activeElement.id") != "hold":
        page.keyboard.press("Tab")
    page.keyboard.press("Enter")
    got = [page.evaluate(HOLDS)]
    page.evaluate("document.querySelector('#story').scrollIntoView({ behavior: 'instant' })")
    page.wait_for_timeout(500)
    page.evaluate("scrollTo({ top: 0, behavior: 'instant' })")
    page.wait_for_timeout(500)
    got.append(page.evaluate(HOLDS))
    page.keyboard.press("Enter")
    page.wait_for_timeout(300)
    check(got + [page.evaluate(HOLDS)] == [[True, "Play the film", False]] * 2 + [[False, "Pause the film", False]], "hero: the keyboard stops it, it stays so, and goes on", got + [page.evaluate(HOLDS)])
    page.evaluate("document.querySelector('#story').scrollIntoView({ behavior: 'instant' })")
    page.wait_for_timeout(500)
    check(page.evaluate(HOLDS)[0], "hero: out of sight it does not play")
    page.emulate_media(reduced_motion="reduce")
    page.evaluate("scrollTo({ top: 0, behavior: 'instant' })")
    page.wait_for_timeout(500)
    check(page.evaluate(HOLDS) == [True, "Pause the film", True] and not page.is_visible("#film video"), "hero: who asks for less motion while it plays gets the first frame", page.evaluate(HOLDS))
    page.context.close()
    check(not errors, "hero: no errors in the console", errors)

    saver = "Object.defineProperty(navigator, 'connection', { value: { saveData: true } })"
    for name, script, motion, block, want in (("reduced motion", "", "reduce", None, 0), ("data saving", saver, "no-preference", None, 0), ("a missing file", "", "no-preference", re.compile(r"/(hero-loop|story)\."), 1)):
        for url in (URL, VIEWER + "&step=1"):
            page, broken = browser.new_context(viewport={"width": 1440, "height": 900}, reduced_motion=motion).new_page(), []
            page.on("pageerror", lambda e: broken.append(str(e)))
            page.add_init_script(script)
            if block:
                page.route(block, lambda r: r.fulfill(status=404))
            page.goto(url)
            page.wait_for_timeout(2000)
            got = page.evaluate("[...document.querySelectorAll('.film')].slice(0, 1).map((f) => [f.dataset.film, getComputedStyle(f).opacity, f.querySelector('img').naturalWidth, [...f.querySelectorAll('video')].every((v) => v.paused && !v.videoWidth)])[0]")
            check(got == ["drive", "1", 1920, True] and len(page.evaluate(FILMS)) == want and not page.locator("#hold:visible").count() and not broken,
                  f"hero: with {name}, {'the viewer' if 'viewer' in url else 'the landing'} shows the first frame and nothing breaks", (got, page.evaluate(FILMS), broken))
            page.context.close()


def brakes(browser):
    """The change from the film to the picture, frame by frame."""
    errors = []
    for step, name, softly in ((1, "an obstacle", False), (4, "sensors that disagree", True), (8, "the CAN cable", True), (12, "the Wi-Fi", True), (16, "QNX that goes away", True), (20, "the driver who takes it", True)):
        page = open_page(browser, (1440, 900), errors, f"{VIEWER}&step={step}")
        page.wait_for_function("() => document.querySelector('#show .loop')?.currentTime > .2 && document.querySelector('#show .brake').readyState > 2")
        seen = page.evaluate(FRAMES, ["#next", 3200])
        order, last = list(dict.fromkeys(f["film"] for f in seen)), seen[-1]
        check(order == (["drive", "brake", "off"] if softly else ["drive", "off"] if seen[0]["film"] == "drive" else ["off"]) and (last["shown"], last["loop"], last["brake"]) == (0, False, False),
              f"brakes: {name}, {'it brakes and then the picture comes' if softly else 'it stops dead'}", (order, last))
        gone = [f for f in seen if f["film"] == "off"]
        check(not any(f["loop"] or f["brake"] for f in gone) and len([f for f in gone if 0 < f["shown"] < 1]) > 1, f"brakes: {name}, nothing moves while the picture comes, and it comes little by little", gone[:3])
        if softly:
            check(gone[0]["at"] >= 1.5 and gone[0]["over"] == 1 and all(f["loop"] for f in seen if f["over"] < 1 and f["film"] != "off") and len([f for f in seen if 0 < f["over"] < 1]) > 1,
                  f"brakes: {name}, the brake clip comes over the loop that still runs, and the car is still when it goes", gone[0])
        check(page.evaluate(FILMS) == [["hero-loop.webm", True], ["hero-brake.mp4", True]] and page.evaluate(FIRST) < 410_000, f"brakes: {name}, the viewer loads one format, after the page", (page.evaluate(FILMS), page.evaluate(FIRST)))
        page.context.close()
    page = open_page(browser, (1440, 900), errors, f"{VIEWER}&step=4")
    page.wait_for_function("() => document.querySelector('#show .loop')?.currentTime > .2 && document.querySelector('#show .brake').readyState > 2")
    page.click("#next")
    page.wait_for_selector("#show .film[data-film=brake]")
    seen = page.evaluate(FRAMES, ["#back", 1000])
    check({f["film"] for f in seen} == {"drive"} and (seen[-1]["shown"], seen[-1]["over"], seen[-1]["loop"], seen[-1]["brake"]) == (1, 0, True, False), "brakes: back to AUTO while it brakes, and it drives", seen[-1])
    page.context.close()
    check(not errors, "brakes: no errors in the console", errors)


TIME = re.compile(r"\d\s*(ms|milliseconds?|seconds?|s)\b|\d\d:\d\d|\b20\d\d-|latency|timestamp", re.I)


def download(page, part):
    with page.expect_download() as d:
        page.click(f"[data-part={part}]")
    return d.value.suggested_filename, open(d.value.path(), encoding="utf-8", newline="").read()


def rows(page):
    return page.eval_on_selector_all(".steps li", "(all) => all.map((li) => [...li.firstChild.children].map((e) => e.textContent))")


# With the record open: the list is as wide as the drawer, and where the drawer is at the side it covers nothing.
DRAWER = """() => {
  const bad = [], box = (e) => e.getBoundingClientRect(), d = box(document.querySelector('.drawer')), list = document.querySelector('.list');
  if (d.bottom > innerHeight + 1 || d.right > innerWidth + 1 || d.left < 0) bad.push('drawer out of the screen');
  if (list.scrollWidth > list.clientWidth || list.clientHeight < 90) bad.push('list cut');
  for (const b of document.querySelectorAll('.files button')) if (box(b).bottom > innerHeight || b.scrollWidth > b.clientWidth) bad.push('files cut');
  if (innerWidth >= 760) for (const e of document.querySelectorAll('main button, .badge, .what')) if (box(e).width && box(e).right > d.left + 1) bad.push('the drawer covers ' + e.textContent);
  if (innerWidth >= 1024 && document.documentElement.scrollHeight > innerHeight) bad.push('more than one screen');
  return bad; }"""


# What has the focus, and whether the drawer covers any of it.
FOCUS = """() => { const e = document.activeElement, r = e.getBoundingClientRect(), d = document.querySelector('.drawer').getBoundingClientRect();
  return [e === document.body ? 'nobody' : e.textContent.trim() || e.ariaLabel, e !== document.body && !e.closest('.drawer') && (r.bottom > d.top + 1 || r.top < 0)]; }"""


def data(browser, name, shots):
    """The record of the demo: the drawer with the steps of one case, the jump to each one, the keyboard, and the two files."""
    errors = []
    page = open_page(browser, (1440, 900), errors, f"{VIEWER}&step={FAULT}", reduced_motion="reduce")
    page.wait_for_selector("#cases button")
    focus = lambda: page.evaluate("[document.activeElement.id, document.querySelector('#record').getAttribute('aria-expanded'), !document.querySelector('#drawer').hidden]")
    check(not page.is_visible("#drawer"), f"{name} record: closed until somebody asks")
    page.focus("#record")
    page.keyboard.press("Enter")
    check(focus() == ["drawer-title", "true", True], f"{name} record: its button opens it, and the focus goes in", focus())
    want = [["Step 1", "AUTO", "Path clear"], ["Step 2", "DRIVER", "The sensors disagree"], ["Step 3", "DRIVER", "You are driving"], ["Step 4", "AUTO", "Give back control"]]
    check(rows(page) == want, f"{name} record: only the steps of the case on screen", rows(page))
    said = [page.inner_text(f"[data-part={p}]") for p in ("label", "laser", "sound")]
    check(said == ["Simulated replay", "900 mm", "200 mm"] and not page.is_visible("[data-part=link]") and not page.is_visible("[data-part=pilot]"), f"{name} record: where it comes from, and the readings", said)
    here = page.locator(".steps [aria-current=step]")
    page.keyboard.press("Tab")
    for _ in range(4):
        page.keyboard.press("Tab")
    page.keyboard.press("Enter")
    check((here.inner_text().split("\n")[0], "step 4 of 4" in page.inner_text("#count"), page.url) == ("Step 4", True, f"{VIEWER}&step={FAULT + 2}"), f"{name} record: a step takes the replay there, with the keyboard", page.inner_text("#count"))
    page.click("#next")
    check([r[0] for r in rows(page)] == ["Step 1", "Step 2", "Step 3", "Step 4"] and here.count() == 1 and page.get_attribute(".steps", "aria-label") == "Steps of CAN cable out", f"{name} record: the next case brings its own steps")
    page.keyboard.press("Escape")
    check(focus() == ["record", "false", False], f"{name} record: Esc closes it, and the focus goes back to its button", focus())
    page.click("#record")
    page.click("[data-part=close]")
    check(focus() == ["record", "false", False], f"{name} record: and so does its cross", focus())
    page.click("#record")
    page.focus(".steps li:last-child button")
    page.evaluate("document.querySelector('#cases button:nth-child(1)').click()")  # as when the replay gets there by itself
    check(page.evaluate("document.activeElement.matches('.steps li:first-child [aria-current=step]')"), f"{name} record: the focus goes to the step of the next case, and is not lost", page.evaluate("document.activeElement.outerHTML.slice(0, 80)"))
    page.evaluate("document.querySelector('#play').click()")  # still, so that only Tab moves the page
    for size in [(320, 640), (375, 812)]:
        page.set_viewport_size(dict(zip(("width", "height"), size)))
        page.focus(".home")
        seen, behind = set(), []
        for _ in range(20):
            page.keyboard.press("Tab")
            what, hidden = page.evaluate(FOCUS)
            seen.add(what)
            behind += [what] if hidden else []
        check(not behind and {"Obstacle", "Driver steps in"} <= seen, f"{name} record: Tab takes nobody behind the sheet, {size[0]}", behind or seen)
    for size in [(256, 500), (320, 640), (375, 812), (759, 900), (768, 1024), (800, 691), *ONE_SCREEN]:
        page.set_viewport_size(dict(zip(("width", "height"), size)))
        bad = []
        for c in range(1, 7):
            page.evaluate("(c) => document.querySelector(`#cases button:nth-child(${c})`).click()", c)
            for s in (2, 3):
                page.evaluate("(s) => document.querySelector(`.steps li:nth-child(${s}) button`).click()", s)
                bad += [f"case {c}, step {s}: {b}" for b in page.evaluate(MEASURE) + page.evaluate(DRAWER)]
        check(not bad, f"{name} record: open, it fits {size[0]}x{size[1]}", bad[:4])
        if shots:
            page.screenshot(path=os.path.join(shots, f"record-{size[0]}.png"))
    (as_csv, table), (as_json, text) = download(page, "csv"), download(page, "json")
    table, run = list(csv.DictReader(table.splitlines())), json.loads(text)
    check((as_csv, as_json) == ("chaka-simulated.csv", "chaka-simulated.json") and run["cases"] == RUN["cases"] and run["source"] == RUN["source"], f"{name} record: the JSON is the whole record", run["source"])
    check([(r["decision"], r["laser_mm"], r["source"]) for r in table] == [(s["decision"] or "", "" if s["laser"] is None else str(s["laser"]), "Simulated replay") for s in STEPS],
          f"{name} record: the CSV has a line for every step, and each one says that it is simulated", table[:2])
    check((page.is_visible(".date"), run["date"], [r["date"] for r in table]) == (False, "Simulated", ["Simulated"] + [""] * (TOTAL - 1)), f"{name} record: no date, and both files say Simulated once")
    check(not TIME.search(str(table) + text + page.inner_text("body")), f"{name} record: no times, in the page or in the files")
    page.context.close()
    check(not errors, f"{name} record: no errors in the console", errors)


def recording(browser):
    """The panel in live, with the made-up QNX of the server."""
    p, errors, sent = serve("--simulate"), [], []
    try:
        page = open_page(browser, (1440, 900), errors, LIVE)
        page.on("request", lambda r: sent.append(r.method))
        page.click("#record")
        page.wait_for_timeout(13000)  # the made-up QNX is in its second case
        agree = page.evaluate("() => [document.querySelector('.steps li:last-child [aria-current] b').textContent, document.querySelector('.device').dataset.word, document.querySelector('#word').textContent]")
        check(len(set(agree)) == 1, "live data: the last step, the small screen and the card say the same", agree)
        labels = [page.inner_text(s) for s in ("#source", "[data-part=label]")]
        check(labels == ["Simulated source"] * 2, "live data: it says that the source is simulated", labels)
        p.kill()
        page.wait_for_function("() => document.querySelector('[data-part=link]').textContent === 'Not connected'")
        seen, (as_csv, table), (as_json, text) = rows(page), download(page, "csv"), download(page, "json")
        table, run = list(csv.DictReader(table.splitlines())), json.loads(text)
        check(len(table) == sum(len(c["steps"]) for c in run["cases"]) >= 5 and len(seen) == len(run["cases"][-1]["steps"]) and page.locator(".steps button").count() == 0,
              "live data: without the server the steps stay, and both files have them", (len(seen), len(table)))
        check(as_csv == "chaka-simulated.csv" and {r["source"] for r in table} == {"Simulated source"} == {run["source"]["label"]}, "live data: both files say that it is simulated", run["source"])
        main = page.evaluate("document.querySelector('main').innerText.replace(document.querySelector('#onair').innerText, '')")  # the age of the data, which W3 asks for
        check(not TIME.search(str(table) + text + main), "live data: no times, in the page or in the files")
        check(set(sent) == {"GET"}, "live data: the page only reads", set(sent))
        page.context.close()
        errors = [e for e in errors if "ERR_CONNECTION" not in e]
        check(not errors, "live data: no errors in the console", errors)
        page = browser.new_context(viewport={"width": 1440, "height": 900}).new_page()
        waiting = {"server": 1, "state": "live", "label": "Live from QNX", "note": "Waiting.", "source": None, "last": 0, "events": [], "step": STEPS[0]}
        page.route("**/live.json*", lambda r: r.fulfill(json=waiting))
        page.route("**/viewer?mode=live", lambda r: r.fulfill(path=os.path.join(HERE, "..", "site", "viewer.html")))
        page.route(re.compile(r"/(js|data|assets)/|\.css"), lambda r: r.fulfill(path=os.path.join(HERE, "..", "site", r.request.url.removeprefix(URL))))
        page.goto(LIVE)
        expect(page.locator("[data-part=link]")).to_have_text("Connected")
        check(page.click("#record") or page.is_visible(".empty") and page.is_disabled("[data-part=csv]") and not page.is_visible(".steps"), "live data: before the first frame of the car there is nothing to download")
        waiting["step"] = STEPS[FAULT - 1]
        expect(page.locator("#cause")).to_have_text("The sensors disagree")
        begins = page.evaluate(PULSE)
        page.wait_for_timeout(4000)
        box = page.evaluate("() => [document.querySelector('#box canvas').dataset.word, document.querySelector('#box canvas').dataset.cause, getComputedStyle(document.querySelector('.scene')).display]")
        check((begins, page.evaluate(PULSE), box) == ([], [], ["DRIVER", "The sensors disagree", "none"]), "live data: the box in big says the fault, and there is no scene to breathe", (begins, box))
        page.context.close()
    finally:
        p.kill()
        p.wait()


def behavior(browser):
    errors = []
    page = open_page(browser, (1280, 800), errors)
    word = lambda: page.inner_text("#word")
    expect(page.locator("#word")).to_have_text("STOP", timeout=9000)
    expect(page.locator("#word")).to_have_text("AUTO", timeout=9000)
    check(True, "it plays by itself, and the obstacle needs nobody")
    page.wait_for_function("() => document.querySelector('.your-turn') && document.querySelector('#word').textContent === 'DRIVER'", timeout=20000)
    page.wait_for_timeout(5500)
    check(word() == "DRIVER" and "step 3 of 4" in page.inner_text("#count"), "after a fault it gives the person time to press", page.inner_text("#count"))
    page.click("#press")
    check(word() == "AUTO", "the press gives the car back", word())
    page.context.close()

    page = open_page(browser, (1280, 800), errors, reduced_motion="reduce")
    page.wait_for_timeout(5000)
    moving = page.evaluate("document.getAnimations().length")
    check("step 1 of 3" in page.inner_text("#count") and moving == 0, "reduced motion: nothing starts by itself")
    page.click("#cases button:nth-child(2)")
    expect(page.locator("#word")).to_have_text("DRIVER")
    check(page.evaluate("document.getAnimations().length") == 0, "reduced motion: nothing is animated")
    page.focus("#cases button:nth-child(2)")
    page.keyboard.press("ArrowRight")
    page.keyboard.press("ArrowLeft")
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
    want = ["demo-link", "live-link", "press", "back", "play", "next", "Obstacle", "Driver steps in", "record"]
    check(all(w in seen for w in want), "keyboard: Tab reaches every control", seen)
    page.set_viewport_size({"width": 375, "height": 812})
    page.click("#cases button:nth-child(2)")
    expect(page.locator("#count")).to_have_text("Sensors disagree, step 3 of 4", timeout=9000)
    page.evaluate("scrollTo(0, 0)")
    check(page.evaluate("document.querySelector('.your-turn .press').getBoundingClientRect().bottom <= innerHeight"),
          "phone: the button is in sight when the replay waits for it")
    check(page.evaluate(MEASURE) == [], "resized without reloading")
    page.context.close()

    page = browser.new_context(viewport={"width": 1280, "height": 800}, reduced_motion="reduce").new_page()
    page.route("**/data/run.json", lambda r: r.fulfill(json={**RUN, "cases": [{**RUN["cases"][0], "steps": [
        {**RUN["cases"][0]["steps"][0], "decision": "DRIVER", "reason": "low confidence", "laser": None}]}]}))
    page.goto(STORY)
    page.wait_for_selector("#cases button")
    check((word(), page.inner_text("#cause"), page.inner_text("#laser .value")) == ("DRIVER", "The pilot is not sure", "no reading"),
          "another line in the record, another card")
    page.context.close()

    page = browser.new_context(java_script_enabled=False).new_page()
    page.goto(STORY)
    check(page.is_visible(".nojs") and not page.is_visible(".transport") and page.inner_text("#source") == "Simulated replay", "without JavaScript: the first step, and where the rule is")
    page.click(".nojs a")
    check(page.url == URL + "#rules" and page.is_visible("#rules"), "without JavaScript the rule can be read")
    page.context.close()
    check(not errors, "no errors in the console", errors)


# After a press: what is on screen until the fault shows, and what is marked.
PRESSED = """async (button) => {
  const $ = (s) => document.querySelector(s), start = performance.now(), word = $('#word').textContent;
  document.querySelector(button).click();
  const got = { first: $('#word').textContent, marked: $('#cases [aria-pressed=true]').textContent, play: $('#play-label').textContent };
  while ($('#word').textContent === 'AUTO' && performance.now() - start < 3000) await new Promise(requestAnimationFrame);
  return { ...got, word: $('#word').textContent, cause: $('#cause').textContent, soon: performance.now() - start < 1000 }; }"""


def in_sight(page, what="#word"):
    page.wait_for_timeout(700)  # the page may be going there
    return page.evaluate("(s) => { const b = document.querySelector(s).getBoundingClientRect(); return b.top >= 0 && b.bottom <= innerHeight; }", what)


def cards(browser):
    """Every card answers at once, wherever the replay is: marked, playing from AUTO, and its fault on screen in less than a second."""
    errors = []
    for size, motion in (((1440, 900), "no-preference"), ((1440, 900), "reduce"), ((375, 812), "no-preference")):
        page = open_page(browser, size, errors, VIEWER + "&step=1", reduced_motion=motion)  # paused
        for i, c in enumerate(RUN["cases"]):
            got = page.evaluate(PRESSED, f"#cases button:nth-child({i + 1})")
            want = {"first": "AUTO", "marked": c["title"], "play": "Pause", "word": {None: "UNSURE", "TAKEOVER": "TAKE OVER"}.get(c["steps"][1]["decision"], c["steps"][1]["decision"]), "soon": True}
            check({k: got[k] for k in want} == want and in_sight(page) and in_sight(page, "#what"), f"cards {size[0]}, {motion}: {c['title']} shows {want['word']} at once", got)
        page.context.close()

    parts = {"CAN bus": "can", "Bridge": "wifi", "QNX guard": "qnx"}
    # ?step= is the replay too, and it has to go before the hash: after #story it would be read as part of it, and the step lost
    for size, where, run in (((1440, 900), VIEWER, RUN), ((375, 812), VIEWER, RUN), ((1440, 900), LIVE.replace("127.0.0.1", "chaka.test"), REAL)):
        page = browser.new_context(viewport=dict(zip(("width", "height"), size))).new_page()
        page.goto(where + "&step=1")
        page.wait_for_selector("#cases button")
        names = page.eval_on_selector_all(".chain button", "(all) => all.map((b) => [b.textContent, b.getAttribute('aria-label')])")
        titles = {text: next(c["title"] for c in run["cases"] if c["id"] == id) for text, id in parts.items()}
        check(dict(map(tuple, names)) == {text: f"{text}: play {title}" for text, title in titles.items()} and page.inner_text("#break") == "Press CAN bus, Bridge or QNX guard to break it.",
              f"path {size[0]}, {run['source']['kind']}: its three links are buttons with a name, the car is text, and a hint says so", names)
        for i, (text, title) in enumerate(titles.items()):
            page.focus(f".chain button >> nth={i}")
            page.keyboard.press("Shift+Tab")
            page.keyboard.press("Tab")
            ring = page.evaluate("[document.activeElement.textContent, getComputedStyle(document.activeElement).outlineStyle]")
            got = page.evaluate(PRESSED, f".chain li:nth-child({i + 2}) button")
            lost = page.eval_on_selector_all(".chain .lost button", "(all) => all.map((b) => b.textContent)")
            check((ring, got["marked"], got["play"], got["soon"], lost) == ([text, "solid"], title, "Pause", True, [text]) and in_sight(page),
                  f"path {size[0]}, {run['source']['kind']}: {text} fails at once, and it is marked there", (ring, got, lost))
        page.context.close()

    page = open_page(browser, (1440, 900), errors, VIEWER + "&step=1")
    page.focus(".chain button >> nth=1")
    page.keyboard.press("Enter")
    expect(page.locator("#cause")).to_have_text("No Wi-Fi", timeout=1500)
    check(True, "path: it works with the keyboard")
    page.click("#cases button:nth-child(2)")
    count = page.locator("#count")
    expect(count).to_have_text("Sensors disagree, step 3 of 4", timeout=9000)
    check(page.is_visible(".your-turn"), "cards: the driver can press the button of the replay")
    expect(count).to_have_text("Sensors disagree, step 4 of 4", timeout=12000)
    check(page.inner_text("#word") == "AUTO", "cards: the case goes on by itself to AUTO")
    expect(count).to_have_text("CAN cable out, step 2 of 4", timeout=9000)
    check(True, "cards: and to the next case")
    page.click("#play")
    page.wait_for_timeout(5000)
    check(count.text_content() == "CAN cable out, step 2 of 4" and page.inner_text("#play-label") == "Play", "cards: pause stops it", count.text_content())
    page.click("#play")
    check(count.text_content() == "CAN cable out, step 3 of 4", "cards: play goes on at once", count.text_content())
    page.click("#back")
    page.wait_for_timeout(5000)
    check(count.text_content() == "CAN cable out, step 2 of 4", "cards: previous goes back, and waits there", count.text_content())
    page.context.close()
    check(not errors, "cards: no errors in the console", errors)


# The card of Live: nothing cut, covered or too small, and one screen on a desktop.
CARD = """() => {
  const bad = [], box = (e) => e.getBoundingClientRect(), shown = (e) => box(e).height > 0, inside = box(document.querySelector('.box'));
  for (const e of document.querySelectorAll('a,button')) if (shown(e) && box(e).height < 44) bad.push('small ' + e.textContent);
  if (document.documentElement.scrollWidth > document.documentElement.clientWidth) bad.push('sideways scroll');
  if (innerWidth >= 1024 && document.documentElement.scrollHeight > innerHeight) bad.push('more than one screen');
  for (const e of document.querySelectorAll('.box *')) if (shown(e) && !e.closest('.command') && (box(e).right > inside.right || box(e).bottom > inside.bottom)) bad.push('out of the card: ' + e.textContent);
  for (const e of document.querySelectorAll('.box button, .command')) if (e.scrollWidth > e.clientWidth) bad.push('cut ' + e.textContent);
  return bad; }"""
PUBLIC, LOCAL = "https://chaka-bridge.pages.dev/", "http://127.0.0.1:8013/"


def public_page(browser, asked, **context):
    """The page as Cloudflare serves it, with its name and its headers, and without leaving this computer."""
    site = os.path.join(HERE, "..", "site")
    headers = dict(line.strip().split(": ", 1) for line in open(os.path.join(site, "_headers"), encoding="utf-8") if line.startswith("  "))
    types = {"js": "text/javascript", "css": "text/css", "html": "text/html", "json": "application/json", "webp": "image/webp", "svg": "image/svg+xml", "woff": "font/woff"}

    def answer(route):
        path = route.request.url.removeprefix(PUBLIC).partition("?")[0] or "index.html"
        file = os.path.join(site, path + ("" if "." in path else ".html"))
        if not os.path.exists(file):
            return route.fulfill(status=404)
        route.fulfill(path=file, headers={**headers, "Content-Type": types.get(file.rpartition(".")[2], "application/octet-stream")})

    page = browser.new_context(viewport={"width": 1440, "height": 900}, **context).new_page()
    page.route(PUBLIC + "**", answer)
    page.on("request", lambda r: None if r.url.startswith((PUBLIC, "blob:")) else asked.append((r.method, r.url.partition("?")[0])))
    page.goto(PUBLIC + "viewer?mode=live")
    page.wait_for_selector("#connect:not([hidden])")
    return page


def connect(browser, name, shots):
    """The small way of the card: the QNX of this computer. The big one, with its receiver, is in check_live.py."""
    asked, allow = [], {"permissions": ["local-network-access"]} if name == "chromium" else {}  # Chrome asks the person; here nobody can answer
    page = public_page(browser, asked, **allow)
    status = page.locator(".status")
    check((page.inner_text("#connect button >> nth=0"), page.is_visible("#own"), page.is_visible("#record"), page.locator("input").count()) == ("Connect live", False, False, 0),
          f"{name} card: Connect live comes first, and nothing asks for an account or an address")
    page.focus("[data-part=mine]")
    page.keyboard.press("Enter")
    check((page.is_visible("#own"), page.inner_text("[data-part=command]"), status.is_visible()) == (True, "python web/live_server.py --qnx", False), f"{name} card: the small link opens the command")
    page.focus("[data-part=connect]")
    check(not asked, f"{name} card: it asks nothing to this computer until the button", asked)
    page.keyboard.press("Enter")
    expect(status).to_contain_text("Nothing live yet", timeout=6000)
    server = lambda: (page.get_attribute("[data-part=server]", "data-tone"), page.inner_text("[data-part=server] dd"))  # noqa: E731
    check(server()[0] == "bad" and page.is_visible("#own"), f"{name} W2 card: the row of this computer says that nothing runs, and the command opens", server())
    for size in SIZES:
        page.set_viewport_size(dict(zip(("width", "height"), size)))
        bad = page.evaluate(CARD)
        page.click("[data-part=mine]")
        bad += page.evaluate(CARD)
        page.click("[data-part=mine]")
        check(not bad, f"{name} card: it fits {size[0]}x{size[1]}", bad[:4])
    page.set_viewport_size({"width": 1440, "height": 900})

    other = http.server.ThreadingHTTPServer(("127.0.0.1", 8013), Other)
    threading.Thread(target=other.serve_forever, daemon=True).start()
    try:
        page.wait_for_timeout(7000)
        check(page.is_visible("#connect") and server()[0] == "bad", f"{name} card: another program on that port is not QNX", server())
    finally:
        other.shutdown()
        other.server_close()
    p = serve("--simulate", port=8013)
    try:
        try:
            page.wait_for_selector("#show.live", timeout=12000)
        except Error:
            print("NOTE", name, "does not let the public page read from this computer", flush=True)
            check(server()[0] == "bad" and "the address that the command prints" in page.inner_text("#own"), f"{name} card: it goes on waiting, and says the other way", server())
            return page.context.close()
        check(page.inner_text("#source") == "Simulated source" and not page.is_visible("#connect"), f"{name} card: the server starts, and the page goes live by itself")
        page.wait_for_timeout(6000)
        page.click("#record")
        check(len(rows(page)) >= 2 and page.inner_text("[data-part=link]") == "Connected", f"{name} card: the record fills from this computer", rows(page))
        check(set(asked) == {("GET", LOCAL + "live.json")}, f"{name} card: it only reads, and from one address", set(asked))
    finally:
        p.kill()
        p.wait()
    expect(page.locator("#source")).to_have_text("Live: no connection", timeout=5000)
    page.go_back()
    page.wait_for_selector("#connect:not([hidden])")
    page.click("[data-part=connect]")
    expect(status).to_contain_text("Nothing live yet", timeout=6000)
    check(not page.is_visible("#show"), f"{name} W2 card: back goes to the card, and with nothing on Connect live shows no car")
    page.click("[data-part=recorded]")
    page.wait_for_selector("#cases button")
    check((page.inner_text("#source"), page.inner_text("#play-label"), page.is_visible("#notice")) == (REAL["source"]["label"], "Pause", True), f"{name} card: and its own button plays the recorded run")
    page.goto("about:blank")
    page.goto(PUBLIC + "viewer?mode=live#run")
    page.wait_for_selector("#cases button")
    got = (page.inner_text("#play-label"), page.is_visible("#connect"), page.url)
    check(got[:2] == ("Pause", False), f"{name} card: the address of the recorded run plays it at once", got)
    page.context.close()


def answer_of(step, server=1):
    """What live_server.py says when this step is all that happened."""
    source, step = {"kind": "simulated", "label": "Simulated source"}, {"confidence": None, **step}
    return {"server": server, "state": "live", "label": "Simulated source", "note": "Connected.", "date": "Simulated", "source": source, "step": step, "last": 1, "events": [{"n": 1, "source": source, "step": step}]}


def ways(browser, name):
    """The ways in and out of the card: Back and Forward, and an answer that comes late."""
    asked, held, slow = [], [], True
    page = public_page(browser, asked)
    page.click("[data-part=recorded]")
    page.wait_for_selector("#cases button")
    for way, want in ((page.go_back, "#connect"), (page.go_forward, "#cases"), (page.go_back, "#connect")):
        way()
        try:
            page.wait_for_selector(want, timeout=5000)
        except Error:
            pass
        both = [page.is_visible("#connect"), page.is_visible("#cases")]
        check(both == [want == "#connect", want == "#cases"], f"{name} card: {way.__name__} shows {want}, and nothing else", both)
    page.route(LOCAL + "**", lambda r: held.append(r) if slow else r.fulfill(**answer))
    answer = {"json": answer_of(STEPS[0]), "headers": {"Access-Control-Allow-Origin": PUBLIC[:-1]}}

    def late():
        for _ in range(50):
            if held:
                return held.pop()
            page.wait_for_timeout(100)

    page.click("[data-part=connect]")
    first = late()
    if not first:
        return print("NOTE", name, "does not let the public page read from this computer", flush=True) or page.context.close()
    page.click("[data-part=recorded]")  # the person chose the recorded run before QNX answered
    page.wait_for_selector("#cases button")
    first.fulfill(**answer)
    page.wait_for_timeout(1000)
    check(page.is_visible("#cases") and not page.is_visible("#connect") and "live" not in page.get_attribute("#show", "class"), f"{name} card: who chose the recorded run keeps it, although QNX answers late")
    page.go_back()
    page.wait_for_selector("#connect:not([hidden])")
    slow = False
    page.click("[data-part=connect]")
    try:
        page.wait_for_selector("#show.live", timeout=8000)
    except Error:
        pass
    check(page.is_visible("#show") and not page.is_visible("#connect"), f"{name} card: and the same answer opens it for who waits")
    page.context.close()


def dead(browser, shots):
    """The record open, the car in AUTO, and then nobody answers: the page may not say AUTO any more, and UNSURE can be read."""
    said, page = {"now": answer_of(STEPS[0])}, browser.new_context(viewport={"width": 1440, "height": 900}).new_page()

    def answer(route):
        if not said["now"]:
            return route.abort()
        after = int(re.search(r"after=(\d+)", route.request.url)[1])
        route.fulfill(json={**said["now"], "events": [e for e in said["now"]["events"] if e["n"] > after]})

    page.route("**/live.json*", answer)
    page.goto(LIVE)
    page.click("#record")
    marked = page.locator(".steps [aria-current]")
    looks = """() => { const seen = (e) => { const r = e.getBoundingClientRect(); return r.height > 0 && e.contains(document.elementFromPoint(r.x + r.width / 2, r.y + r.height / 2)); };
      const says = [...document.querySelectorAll('#word, .verdict b')].filter(seen).map((e) => e.textContent), rest = document.querySelector('main').innerText + document.querySelector('.source').innerText;
      return [says.includes('UNSURE'), /AUTO|Path clear/.test(rest + document.querySelector('#live').textContent), document.querySelector('.device').dataset.word, document.querySelector('#count').textContent]; }"""
    for size in ((1440, 900), (375, 812), (1024, 768), (320, 640), (256, 500)):
        page.set_viewport_size(dict(zip(("width", "height"), size)))
        said["now"] = answer_of(STEPS[0])
        expect(page.locator("[data-part=link]")).to_have_text("Connected")
        check((marked.count() and marked.inner_text().split("\n")[1], page.is_visible(".verdict"), page.text_content("#count")) == ("AUTO", False, "Simulated source"), f"dead {size[0]}: while QNX answers the record marks AUTO, and nobody hears Live from QNX", page.text_content("#count"))
        said["now"] = None
        expect(page.locator("[data-part=link]")).to_have_text("Not connected")
        got = [marked.count(), *page.evaluate(looks), page.evaluate(DRAWER)]
        check(got == [0, True, False, "UNSURE", "Live: no connection", []], f"dead {size[0]}: no step is marked, nothing says AUTO and UNSURE can be read", got)
        if shots:
            page.screenshot(path=os.path.join(shots, f"dead-{size[0]}.png"))
    said["now"] = answer_of(STEPS[FAULT - 1], server=2)  # it started again, and its count is the same
    expect(page.locator("[data-part=link]")).to_have_text("Connected")
    check(rows(page)[-1][1:] == ["DRIVER", "The sensors disagree"] and marked.count() == 1, "dead: a server that starts again loses no event", rows(page))
    page.context.close()


class Other(http.server.BaseHTTPRequestHandler):
    """Another program on the port of live_server.py, that answers everybody."""

    def do_GET(self):
        body = json.dumps({"state": "live", "label": "<b>hello</b>"}).encode()
        self.send_response(200)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def address(browser):
    """step= and mode= in the address."""
    errors = []
    page = open_page(browser, (1280, 800), errors)
    count = lambda: page.inner_text("#count")
    for asked, want in ((str(FAULT), "Sensors disagree, step 2 of 4"), ("999", "Nobody answers, step 6 of 6"), ("0", "Obstacle, step 1 of 3"), ("x", "Obstacle, step 1 of 3")):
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
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    check(page.url == VIEWER and "step 1 of 3" in count(), "the Demo link starts it again, with the controls", page.url)
    page.goto(URL + "viewer")
    page.wait_for_selector(".rc-screen[data-mode=DRIVER]")
    check(page.get_attribute("#demo-link", "aria-current") == "page", "without a mode it is the demo")
    page.context.close()

    page = browser.new_context().new_page()  # the browser writes in its console that this server has no source and no receiver
    page.goto(URL)
    page.click(".hero a >> text=See the real run")
    page.click("[data-part=connect]")
    expect(page.locator(".status")).to_contain_text("Nothing live yet", timeout=6000)
    check(not page.is_visible("#show"), "on this computer too, without a source, Connect live stays on the card")
    page.click("[data-part=recorded]")
    page.wait_for_selector("#cases button")
    check(page.inner_text("#source") == REAL["source"]["label"] and page.is_visible("#notice"), "on this computer too, without a source, its own button opens the recorded run", page.inner_text("#source"))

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
    check(not errors, "no errors in the console", errors)


def real_run(browser, shots):
    """Live in public: the run that was recorded from the real QNX. chaka.test is this computer under another name."""
    errors, public = [], LIVE.replace("127.0.0.1", "chaka.test")
    at_first = public + "&step=1"  # without a step it is the card
    steps = [s for c in REAL["cases"] for s in c["steps"]]
    page = browser.new_context(viewport={"width": 1440, "height": 900}, reduced_motion="reduce").new_page()
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.on("console", lambda m: errors.append(m.text) if m.type == "error" else None)
    for size in ((256, 500), (375, 812), (768, 1024), (800, 691), (1024, 768), (1440, 900)):
        page.set_viewport_size(dict(zip(("width", "height"), size)))
        page.goto(at_first)
        page.wait_for_selector("#cases button")
        bad, words = [], []
        for i in range(len(steps)):
            bad += [f"step {i + 1}: {b}" for b in page.evaluate(MEASURE)]
            if size in ONE_SCREEN and page.evaluate("document.documentElement.scrollHeight > innerHeight"):
                bad.append(f"step {i + 1}: more than one screen")
            words.append(page.inner_text("#word"))
            if shots and size[0] in (375, 1440) and i in (0, 4, 18):
                page.screenshot(path=os.path.join(shots, f"real-{size[0]}-{i + 1}.png"))
            if i < len(steps) - 1:
                page.click("#next")
        want = [s["decision"] if s["decision"] and "wifi" not in s["lost"] else "UNSURE" for s in steps]
        check(not bad and words == want, f"real run {size[0]}x{size[1]}, {len(steps)} steps", bad[:4] or words)
    page.goto(at_first)
    page.wait_for_selector("#cases button")
    shown = page.inner_text("main")
    check(page.inner_text("#source") == REAL["source"]["label"] and "Illustration" in page.inner_text(".badge") and "Simulated replay" not in shown
          and page.get_attribute("#live-link", "aria-current") == "page", "real run: it says what was real and what was typed, and that the picture is an illustration", shown)
    page.click("#record")
    (as_csv, table), (as_json, text) = download(page, "csv"), download(page, "json")
    rows_of = list(csv.DictReader(table.splitlines()))
    check([t.count(REAL["date"]) for t in (page.inner_text("body"), table, text)] == [1, 1, 1] and rows_of[0]["date"] == REAL["date"] == json.loads(text)["date"],
          "real run: the date is there once, in the record and in both files", page.text_content(".from"))
    check((as_csv, as_json) == ("chaka-recorded.csv", "chaka-recorded.json") and json.loads(text)["cases"] == REAL["cases"] and rows(page)[1][1:] == ["STOP", "Obstacle ahead"] and len(rows_of) == len(steps),
          "real run: both files have every step as it was recorded")
    check(not TIME.search((table + text + page.inner_text("body")).replace(REAL["date"], "")), "real run: no times, in the page or in the files")
    page.click("#next")
    check(page.url == public + "&step=2", "real run: the address follows the step", page.url)
    page.reload()
    page.wait_for_selector("#cases button")
    check("step 2 of 3" in page.inner_text("#count") and page.inner_text("#word") == "STOP", "real run: and opens it again")
    page.context.close()
    check(not errors, "real run: no errors in the console", errors)


def live(browser):
    said = "decision: STOP\\nreason: obstacle ahead\\ncar: fresh, laser 210 mm, ultrasonic missing\\nbridge: open\\nlink: up"
    for text, want in ((said, ["STOP", "Obstacle ahead", "210 mm", "no reading"]),
                       (said.replace("link: up", "link: down"), ["DRIVER", "Waiting for QNX", "210 mm", "no reading"]),
                       ("", ["DRIVER", "Waiting for QNX", "no reading", "no reading"])):  # no answer yet: the person is at the wheel
        p, errors = serve("--command", f'"{sys.executable}" -c "print(\'{text}\')"'.replace("\\", "/").replace("/n", "\\\\n")), []
        try:
            page = open_page(browser, (1280, 800), errors, LIVE)
            page.wait_for_timeout(2500)
            got = [page.inner_text(s) for s in ("#word", "#cause", "#laser .value", "#sound .value")]
            check(got == want and not errors, f"live: {want[0]}, {want[1]}", got + errors)
            before = page.inner_text("#word")
            page.click("#press", force=True)
            check(not page.is_visible(".transport") and not page.is_visible(".cases") and page.locator(".chain button, .break:visible").count() == 0, "live: no controls of the replay")
            check(page.inner_text("#word") == before and "sends nothing" in page.inner_text("#hint"), "live: the button does nothing")
            p.kill()
            page.wait_for_timeout(2500)
            gone = ("UNSURE", "The page lost its source") if want[0] == "STOP" else ("DRIVER", "Waiting for QNX")  # lost, or never there
            check((page.inner_text("#word"), page.inner_text("#cause")) == gone and page.inner_text("#source") == "Live: no connection", "live: without the server it says so")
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
                tour(browser, name, open_page, check, URL, SIZES)
                landing(browser, name, shots if name == "chromium" else None)
                every_step(browser, name, shots if name == "chromium" else None)
                data(browser, name, shots if name == "chromium" else None)
                if name != "webkit":  # the one of Playwright has no depth here
                    picture(browser)
                    hero(browser)
                    brakes(browser)
                connect(browser, name, shots if name == "chromium" else None)
                ways(browser, name)
                if name == "chromium":
                    story(browser)
                    film(browser)
                    behavior(browser)
                browser.close()
            browser = p.chromium.launch(args=["--host-resolver-rules=MAP chaka.test 127.0.0.1"])
            address(browser)
            cards(browser)
            real_run(browser, shots)
            browser.close()
        finally:
            server.kill()
            server.wait()
        browser = p.chromium.launch()
        server = serve()
        dead(browser, shots)
        server.kill()
        server.wait()
        live(browser)
        recording(browser)
        browser.close()
    print(f"{len(failed)} failed" if failed else "all passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
