# check_tour.py: the stops of "What is real" in a browser: at every size, with the keys, with a swipe and without JavaScript.
# check_page.py runs it with its own server and its count of failures. What the stops say is in tour.test.mjs.
from playwright.sync_api import expect

NAMES = ["Car, Illustration", "Laser, Simulated", "Autopilot, Simulated", "Boards, Real", "QNX, Real", "Answer, Real", "Demo, Simulated"]
MAIN = [(375, 812), (768, 1024), (1440, 900)]  # here the text of every stop has to fit over its picture

# What is wrong with the stop on screen.
STOP = """(main) => {
  const bad = [], box = (e) => e.getBoundingClientRect(), d = document.querySelector('#honesty'), leg = d.querySelector('.leg:not([inert])'), track = d.querySelector('.track');
  const all = box(d), shot = box(leg.querySelector('.shot')), rest = leg.querySelector('.rest'), pressed = d.querySelector('[aria-selected=true]');
  if (d.querySelectorAll('.leg:not([inert])').length !== 1 || pressed.getAttribute('aria-controls') !== leg.id) bad.push('the line and the stop do not agree');
  if (Math.abs(box(leg).left - box(track).left) > 1) bad.push('the stop is not in its place');
  if (d.scrollWidth > d.clientWidth || document.documentElement.scrollWidth > innerWidth) bad.push('sideways scroll');
  if (leg.scrollHeight > leg.clientHeight + 1 || leg.scrollWidth > leg.clientWidth + 1) bad.push('something is cut');
  for (const e of [leg.querySelector('.says'), leg.querySelector('.more'), leg.querySelector('.kind')]) { const b = box(e); if (b.left < all.left || b.right > all.right || (main && b.bottom > all.bottom)) bad.push('out of the dialog: ' + e.className); }
  if (main && d.scrollHeight > d.clientHeight) bad.push('the dialog scrolls');
  if (main && shot.height < all.height * .5) bad.push('a small picture');
  if (main && !rest.hidden && rest.scrollHeight > rest.clientHeight) bad.push('the text does not fit');
  const text = (e) => { const r = document.createRange(); r.selectNodeContents(e.lastChild); return r.getBoundingClientRect(); };
  if (innerWidth >= 320) for (const kind of ['[role=tab]', '.run']) [...d.querySelectorAll(kind)].map(text).forEach((n, i, names) => {
    if ((i && n.left < names[i - 1].right + 2) || n.left < all.left || n.right > all.right) bad.push('words over each other ' + kind + i); });
  if (Math.min(...[...d.querySelectorAll('[role=tab], .more, #close')].map((b) => box(b).height).filter(Boolean)) < 44) bad.push('a small button');
  return bad; }"""


def tour(browser, name, open_page, check, url, sizes):
    on = lambda page: page.get_attribute("#honesty [aria-selected=true]", "aria-label")
    focus = lambda page: page.evaluate("document.activeElement.getAttribute('aria-label') || document.activeElement.textContent")
    text = lambda page: page.locator("#honesty .leg:not([inert]) .rest")

    for size in sizes:
        errors, bad, asked = [], [], []
        page = open_page(browser, size, errors, url, reduced_motion="reduce")
        page.on("request", lambda r: asked.append(r.url) if "assets/tour" in r.url else None)
        page.wait_for_load_state("networkidle")
        early = len(asked) + page.evaluate("performance.getEntriesByType('resource').filter((r) => r.name.includes('assets/tour')).length")
        page.evaluate("location.hash = 'honesty'")
        expect(page.locator("#honesty .leg:not([inert]) .says")).to_be_visible()
        for i, label in enumerate(NAMES):
            page.click(f"#honesty [role=tab] >> nth={i}")
            page.wait_for_timeout(60)
            got = page.evaluate(STOP, size in MAIN)
            page.click(".leg:not([inert]) .more")
            got += page.evaluate(STOP, size in MAIN) + ([] if text(page).is_visible() else ["no text"]) + ([] if on(page) == label else [on(page)])
            bad += [f"{label}: {b}" for b in got]
        check(not bad and not errors and not early, f"{name} tour {size[0]}x{size[1]}, {len(NAMES)} stops", bad[:4] + errors[:3] + [early])
        page.context.close()

    errors = []
    page = open_page(browser, (1440, 900), errors, url)
    page.focus(".truth")
    page.keyboard.press("Enter")
    page.keyboard.press("ArrowRight")
    page.keyboard.press("ArrowRight")
    got = [on(page)]
    page.keyboard.press("Tab")
    page.keyboard.press("Tab")
    got.append(focus(page))
    page.keyboard.press("ArrowRight")
    got += [on(page), focus(page)]
    page.keyboard.press("End")
    page.keyboard.press("ArrowRight")
    got += [on(page)]
    page.keyboard.press("Home")
    got += [on(page)]
    page.wait_for_timeout(1200)  # the way back is not cut short by the stops it passes
    got += [on(page), page.evaluate("document.querySelector('.track').scrollLeft")]
    check(got == [NAMES[2], NAMES[2], NAMES[3], NAMES[3], NAMES[6], NAMES[0], NAMES[0], 0], f"{name} tour: the arrows, Home, End and Tab move it", got)
    page.keyboard.press("Tab")
    page.keyboard.press("Enter")
    got = [focus(page), text(page).is_visible()]
    page.keyboard.press("ArrowRight")
    got += [focus(page), text(page).is_visible(), on(page)]
    page.keyboard.press("Escape")
    got += [page.is_visible("#honesty"), page.evaluate("document.activeElement.className")]
    check(got == ["Less", True, "More", False, NAMES[1], False, "truth"], f"{name} tour: a text opens with Enter, closes at the next stop, and Esc goes back to the link", got)
    page.click(".truth")
    got = [on(page)]
    page.click("#honesty .leg:not([inert]) .shot")
    page.keyboard.press("ArrowRight")
    got.append(on(page))
    check(got == NAMES[:2], f"{name} tour: it opens at the first stop, and the arrows work after a click on the picture", got)
    page.wait_for_timeout(700)
    page.hover("#honesty .leg:not([inert]) .shot")
    page.mouse.wheel(700, 0)
    page.wait_for_timeout(1500)
    check(on(page) == NAMES[2], f"{name} tour: the line follows a sideways scroll, one stop at a time", on(page))
    check(not errors, f"{name} tour: no errors in the console", errors)
    page.context.close()

    if name == "chromium":  # the other two of Playwright have no finger
        page = open_page(browser, (375, 812), errors, url + "#honesty", has_touch=True, is_mobile=True)
        page.wait_for_timeout(400)
        finger, got = page.context.new_cdp_session(page), []
        for start, way in ((300, -20), (300, -20), (80, 20)):
            finger.send("Input.dispatchTouchEvent", {"type": "touchStart", "touchPoints": [{"x": start, "y": 400}]})
            for i in range(1, 12):
                finger.send("Input.dispatchTouchEvent", {"type": "touchMove", "touchPoints": [{"x": start + way * i, "y": 400}]})
                page.wait_for_timeout(16)
            finger.send("Input.dispatchTouchEvent", {"type": "touchEnd", "touchPoints": []})
            page.wait_for_timeout(1500)
            got.append(on(page))
            got += page.evaluate(STOP, True)
        for _ in range(2):  # Chromium now and then takes the first tap after a swipe as the end of that swipe
            if on(page) != NAMES[4]:
                page.tap("#honesty [role=tab] >> nth=4")
                page.wait_for_timeout(1200)
        got.append(on(page))
        check(got == [NAMES[1], NAMES[2], NAMES[1], NAMES[4]] and not errors, "tour: a finger moves it, one stop for each swipe, and a tap goes straight there", got + errors)
        page.set_viewport_size({"width": 812, "height": 375})
        page.wait_for_timeout(500)
        got = page.evaluate(STOP, False) + [on(page)]
        check(got == [NAMES[4]], "tour: the stop stays when the phone turns", got)
        page.context.close()

    page = browser.new_context(java_script_enabled=False, viewport={"width": 375, "height": 812}).new_page()
    page.goto(url)
    seen = lambda part: sum(page.is_visible(f"#honesty .leg:nth-child({i + 1}) {part}") for i in range(len(NAMES)))
    got = [seen(part) for part in ("h3", ".kind", ".says", ".rest", ".shot")] + [page.evaluate("document.documentElement.scrollWidth <= innerWidth")]
    check(got == [7, 7, 7, 7, 7, True], f"{name} tour without JavaScript: every stop, its tag and its whole text", got)
    page.context.close()
