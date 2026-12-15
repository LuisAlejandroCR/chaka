#!/usr/bin/env python3
"""live_server.py: the page of chaka on this computer, with the same headers as the public one. It also serves /live.json:
what QNX says right now and the list of what changed. It only reads: there is no way to send anything to QNX or to the car.
Differs from tools/host/rehearse.py, which drives the tests, and from site/js/data.js, which makes the files to download.

Usage:  python web/live_server.py [--port 8013]             the pages
        python web/live_server.py --qnx                     and the live view, from the QNX of tools/qemu by ssh
        python web/live_server.py --simulate                a made-up QNX that goes through data/run.json again and again
        python web/live_server.py --command "..." [--can-command "..."]   made-up answers, for the tests
  --command       prints once what /dev/chaka/decision and /dev/chaka/status say
  --can-command   prints what /dev/chaka/can says and goes on
  --share         with any of the three, also sends what QNX says to the public page (share.py says where the key lives)
Only what comes from --qnx, with the real sensors of the car, is ever called recorded.
Only this computer can open it (127.0.0.1), and of the pages of other sites only the public one of chaka can read /live.json.
Stop it with Ctrl+C.
"""
import argparse
import collections
import contextlib
import functools
import http.server
import itertools
import json
import os
import re
import secrets
import shlex
import signal
import socket
import subprocess
import sys
import threading
import time

import share

PUBLIC = "https://chaka-bridge.pages.dev"  # its tab Live asks this server, from the browser of this computer
SITE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "site")
OLD = 5      # after this without an answer, the last one is not shown any more
PAUSE = 2    # between two lines of the made-up QNX
KEEP = 1000  # events that wait for the page

# The reader of the bus keeps one connection open (-M) and the questions go through it (-S), or on their own without it.
SSH = ("ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=4 "
       "-o ServerAliveInterval=2 -o ServerAliveCountMax=2 -S ~/.ssh/chaka-live -i ~/.ssh/id_ed25519 -p 2222 ")
ASK = SSH + "root@127.0.0.1 'echo qnx; cat /dev/chaka/decision /dev/chaka/status'"
# /dev/chaka/can blocks, so ssh would stay for ever. It goes when stdin closes: that happens however this server ends.
UNTIL_STDIN_CLOSES = "exec 3<&0; {} & reader=$!; (cat <&3; kill $reader) >/dev/null 2>&1 & wait $reader"
LISTEN = UNTIL_STDIN_CLOSES.format(SSH + "-M root@127.0.0.1 'cat /dev/chaka/can'")
BASH = (["wsl", "-d", "Ubuntu-24.04", "-e"] if os.name == "nt" else []) + ["bash", "-c"]

# What the guard can say (qnx/takeover_guard/takeover_policy.c): the decisions that go with each reason.
WARNED = ("sensor missing", "sensors disagree", "pilot silent", "low confidence")  # TAKEOVER: the car goes on, and a person is asked
REASONS = {"path clear": ("AUTO",), "obstacle ahead": ("STOP",), **dict.fromkeys(("driver took over", "car silent", "nobody took over"), ("DRIVER",)),
           **dict.fromkeys(WARNED, ("DRIVER", "TAKEOVER"))}
DECISION = re.compile(
    r"^decision: (\w+)\nreason: (.+)\ncar: (fresh|silent), laser (missing|\d+ mm), ultrasonic (missing|\d+ mm)\n"
    r"(?:autopilot: (fresh|silent), confidence (\d+) %\ndriver: .+\n)?bridge: (open|missing)$"
    # A guard from before TAKEOVER does not have these two lines.
    r"(?:\nwarning: (?:none|(\d+) s left(, raised)?)\nstill wrong: (.+))?", re.M)
LINK = re.compile(r"^link: (up|down)$", re.M)
NO_GUARD = re.compile(r"(?:qnx\n)?link: (?:up|down)\n.*|qnx\n", re.S)

# One frame of the car as a line (firmware/lib/chaka_core/takeover_frames.h): distances, flags, request of the driver, counter.
CAR = re.compile(r"120#[0-9A-F]{8}([0-9A-F]{2})(0[0-2])[0-9A-F]{2}")
FROM_SENSORS = 0x04
BLOCKED_BY_HAND = 0x20  # a person drives and the car holds the wheels for an obstacle: the box says STOP
REQUESTS = {"01": "take", "02": "give back"}

# The state of the connection, and what to do about it.
NOTES = {
    "off": "QNX does not answer: start it on this computer.",
    "no guard": "QNX answers, but nobody decides there: start takeover_guard.",
    "no bridge": "The guard has no way to reach the car: start chaka_bridge in QNX.",
    "no wifi": "QNX does not reach the box: check its power and its Wi-Fi.",
    "no can": "The box answers, but the car does not: check its power and the CAN cable.",
    "live": "Connected: this is what the guard says now.",
}
LOST = {"off": ["qnx"], "no bridge": ["qnx"], "no wifi": ["wifi"], "no can": ["can"]}

RECORDED = {"kind": "recorded", "label": "Recorded from QNX"}
TYPED = {"kind": "simulated", "label": "Real QNX, simulated distances"}
MADE_UP = {"kind": "simulated", "label": "Simulated source"}


def read_answer(text):
    """The two texts of QNX as the state of the connection and a line of the record. Broken or cut means no answer."""
    step = {"scene": "clear", "decision": None, "reason": None, "laser": None, "sound": None, "confidence": None, "lost": []}
    said, link = DECISION.search(text), LINK.search(text)
    if not said and NO_GUARD.fullmatch(text):
        return "no guard", step
    if not said or said[1] not in REASONS.get(said[2], ()) or (said[1] == "TAKEOVER") != bool(said[9]) or (said[8] == "open" and not link):
        return "off", {**step, "lost": LOST["off"]}
    decision, reason, car, laser, sound, pilot, confidence, bridge, left, raised, still = said.groups()
    state = ("no bridge" if bridge == "missing" else "no wifi" if link[1] == "down" else "no can" if car == "silent" else "live")

    def mm(reading):
        return int(reading[:-3]) if car == "fresh" and reading != "missing" else None

    return state, {"scene": {"obstacle ahead": "block", "sensors disagree": "glass"}.get(reason, "clear"),
                   "decision": decision, "reason": reason, "laser": mm(laser), "sound": mm(sound),
                   "confidence": int(confidence) if pilot == "fresh" else None, "lost": LOST.get(state, []),
                   # Only when there is something to say: a page from before them ignores them.
                   **({"left": int(left)} if left else {}), **({"raised": True} if raised else {}), **({"still": still} if still in REASONS else {})}


class Live:
    """What QNX says now, and the numbered list of what changed: a STOP or a press is kept although no page was looking."""

    def __init__(self, made_up):
        self.lock, self.made_up = threading.Lock(), made_up
        self.id = secrets.randbits(24)  # the count starts again with the server: with this the page knows. Too short to be a time
        self.events, self.last = collections.deque(maxlen=KEEP), 0
        self.state, self.step = read_answer("")
        self.at, self.known = None, None
        self.request, self.sensors = None, None  # from the frames: nothing heard yet
        self.blocked = False  # from the frames too: QNX does not know it

    def source(self):
        """None while nobody knows if the distances come from real sensors: the first frame of the car says it."""
        if self.made_up:
            return MADE_UP
        if self.sensors is None and self.step["laser"] is self.step["sound"] is None:
            return RECORDED
        return None if self.sensors is None else RECORDED if self.sensors else TYPED

    def said(self, text):
        with self.lock:
            self._said(text)

    def _said(self, text):
        """The readings change all the time and are not events; what QNX decides, why, and what is lost are."""
        (self.state, step), self.at = read_answer(text), time.monotonic()
        self._show(step)

    def _show(self, step):
        """The answer of QNX with what only the car knows: that it holds the wheels of a person for an obstacle."""
        self.step = {**step, "blocked": True} if self.blocked else {k: v for k, v in step.items() if k != "blocked"}
        source = self.source()
        known = [self.step["decision"], self.step["reason"], self.step["lost"], self.step.get("raised"), self.step.get("still"),
                 self.step.get("blocked"), source]
        if source and known != self.known:
            self.known = known
            self._add(self.step)

    def _add(self, step):
        self.last += 1
        self.events.append({"n": self.last, "source": self.source(), "step": step})

    def frame(self, line):
        """A press is a request that changes. It goes with the last answer, because QNX has not answered to it yet."""
        car = CAR.fullmatch(line.strip())
        if not car:
            return
        with self.lock:
            flags = int(car[1], 16)
            self.sensors = bool(flags & FROM_SENSORS)
            if bool(flags & BLOCKED_BY_HAND) != self.blocked:
                self.blocked = not self.blocked
                self._show(self.step)
            before, self.request = self.request, car[2]
            if before not in (None, car[2]) and car[2] in REQUESTS:
                self._add({**self.step, "press": REQUESTS[car[2]]})

    def deaf(self):
        """No frames for now: the car may come back with made-up distances, so nothing is recorded until it says."""
        with self.lock:
            self.sensors, self.blocked = None, False
            self._show(self.step)

    def answer(self, after=None):
        with self.lock:
            if self.at is not None and time.monotonic() - self.at > OLD:
                self._said("")
            source, note = self.source(), NOTES[self.state]
            if not source:
                note = "Connected: waiting for the first frame of the car. Nothing is recorded yet."
            if self.made_up:
                label = MADE_UP["label"]
            else:
                label = ("Live: QNX does not answer" if self.state == "off" else
                         "Live from QNX, simulated distances" if source is TYPED else "Live from QNX")
            since = self.last if after is None else after if after <= self.last else 0  # 0: this server started again
            date = "Simulated" if self.made_up else time.strftime("%Y-%m-%d")  # of the record, and never a time
            return {"server": self.id, "state": self.state, "label": label, "date": date, "note": note, "source": source, "step": self.step,
                    "last": self.last, "events": [e for e in self.events if e["n"] > since]}


class Children:
    """The processes that read QNX. None of them outlives this server."""

    def __init__(self):
        self.lock, self.open, self.running = threading.Lock(), True, set()

    @contextlib.contextmanager
    def child(self, command, stdin):
        with self.lock:
            if not self.open:
                raise OSError("the server is stopping")
            p = subprocess.Popen(command, stdin=stdin, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                 encoding="utf-8", errors="replace")
            self.running.add(p)
        try:
            yield p
        finally:
            self._end(p)
            self.running.discard(p)

    def _end(self, p):
        if p.stdin:
            p.stdin.close()
        p.kill()
        p.wait()

    def stop(self):
        with self.lock:
            self.open = False
        for p in list(self.running):
            self._end(p)


def ask(live, children, command):
    """Asks QNX again and again. One answer that fails may be ssh and not QNX: it counts from the second one on."""
    failed = False
    while children.open:
        text = ""
        with contextlib.suppress(OSError, subprocess.SubprocessError):
            with children.child(command, subprocess.DEVNULL) as p:
                text = p.communicate(timeout=OLD)[0]
                if p.returncode == 255:  # ssh itself: the text may be cut
                    text = ""
        no_answer = read_answer(text)[0] == "off"
        if failed or not no_answer:
            live.said(text)
        failed = no_answer
        time.sleep(0.3)


def listen(live, children, command):
    """Reads the frames of the bus, as long as there is one. The longest line has 26 characters."""
    while children.open:
        with contextlib.suppress(OSError):
            with children.child(command, subprocess.PIPE) as p:
                for line in iter(lambda: p.stdout.readline(64), ""):
                    live.frame(line)
        live.deaf()
        time.sleep(1)


def made_up(step):
    """What QNX would say at this line of the record: a frame of the car and its two texts."""
    request = {name: code for code, name in REQUESTS.items()}.get(step.get("press"), "00")
    frame, silent = f"120#0000000003{request}00", bool(step["lost"])
    if "qnx" in step["lost"]:
        return frame, ""
    if step["decision"] is None and not silent:
        return frame, "qnx\nlink: up\n"
    laser, sound = ("missing" if mm is None else f"{mm} mm" for mm in (step["laser"], step["sound"]))
    warning = f"{step['left']} s left{', raised' if step.get('raised') else ''}" if step["decision"] == "TAKEOVER" else "none"
    return frame, (
        f"qnx\ndecision: {'DRIVER' if silent else step['decision']}\nreason: {'car silent' if silent else step['reason']}\n"
        f"car: {'silent' if silent else 'fresh'}, laser {laser}, ultrasonic {sound}\n"
        f"autopilot: {'silent' if silent else 'fresh'}, confidence {step.get('confidence') or 90} %\n"
        f"driver: {'has control' if step['reason'] == 'driver took over' else 'watching'}\nbridge: open\n"
        f"warning: {warning}\nstill wrong: {step.get('still', 'none')}\n"
        f"link: {'down' if 'wifi' in step['lost'] else 'up'}\n")


def simulate(live, times=None):
    with open(os.path.join(SITE, "data", "run.json"), encoding="utf-8") as f:
        steps = [step for case in json.load(f)["cases"] for step in case["steps"]]
    for step in itertools.cycle(steps) if times is None else steps * times:
        frame, text = made_up(step)
        live.frame(frame)
        live.said(text)
        time.sleep(PAUSE)


def site_headers():
    """The block "/*" of _headers, the file that the public host reads."""
    with open(os.path.join(SITE, "_headers"), encoding="utf-8") as f:
        return [tuple(line.strip().split(": ", 1)) for line in f if line.startswith("  ")]


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    live = None
    extra = site_headers()
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map, ".js": "text/javascript", ".webp": "image/webp",
                      ".woff": "font/woff", ".wasm": "application/wasm", ".json": "application/json", ".svg": "image/svg+xml"}

    def translate_path(self, path):
        """/viewer is viewer.html, as the public host does it."""
        found = super().translate_path(path)
        return found if os.path.exists(found) or not os.path.isfile(found + ".html") else found + ".html"

    def send_head(self):
        try:
            return super().send_head()
        except ValueError:  # a name that no file can have, as /a%00b
            self.send_error(404)

    def do_GET(self):
        if not self.send_live():
            super().do_GET()

    def do_HEAD(self):
        if not self.send_live():
            super().do_HEAD()

    def do_OPTIONS(self):
        """The question before the question: a browser asks if a public page may read from this computer."""
        ok = self.asks_live() and self.from_us() and self.headers.get("Origin") == PUBLIC and self.headers.get("Access-Control-Request-Method") == "GET"
        self.send_response_only(204 if ok else 403)
        if ok:
            self.allow_public()
            self.send_header("Access-Control-Allow-Methods", "GET")
            if self.headers.get("Access-Control-Request-Private-Network") == "true":
                self.send_header("Access-Control-Allow-Private-Network", "true")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def asks_live(self):
        return self.path.partition("?")[0] == "/live.json" and self.live

    def from_us(self):
        """Another site can point its own name at 127.0.0.1 and read this with the browser of the user: its name gives it away."""
        host, origin = self.headers.get("Host", ""), self.headers.get("Origin")
        return re.fullmatch(r"(localhost|127\.0\.0\.1)(:\d+)?", host, re.I) and origin in (None, PUBLIC, f"http://{host}")

    def allow_public(self):
        self.send_header("Vary", "Origin")
        if self.headers.get("Origin") == PUBLIC:
            self.send_header("Access-Control-Allow-Origin", PUBLIC)

    def send_live(self):
        query = self.path.partition("?")[2]
        if not self.asks_live():
            return False
        if not self.from_us():
            self.send_error(403)
            return True
        after = re.search(r"(?:^|&)after=(\d{1,9})(?:&|$)", query)
        body = json.dumps(self.live.answer(int(after[1]) if after else None)).encode()
        self.send_response_only(200)  # without the date
        self.allow_public()
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)
        return True

    def end_headers(self):
        for name, value in self.extra:
            self.send_header(name, value)
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_message(self, *_):
        pass


class Server(http.server.ThreadingHTTPServer):
    """Alone on its port. Windows takes "reuse" as "share it": a forgotten --simulate would go on answering in place of --qnx."""
    allow_reuse_address, allow_reuse_port = os.name != "nt", False

    def server_bind(self):
        if os.name == "nt":
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()

    def handle_error(self, request, client_address):
        """A browser that leaves halfway is not news."""
        if not isinstance(sys.exception(), ConnectionError):
            super().handle_error(request, client_address)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=int, default=8013)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--qnx", action="store_true")
    source.add_argument("--simulate", action="store_true")
    source.add_argument("--command")
    parser.add_argument("--can-command")
    parser.add_argument("--share", action="store_true")
    a = parser.parse_args()
    if a.can_command and not a.command:
        parser.error("--can-command goes with --command")
    if a.share and not (a.qnx or a.simulate or a.command):
        parser.error("--share goes with --qnx or --simulate: without them there is nothing to send")

    children, work = Children(), []
    if a.qnx or a.simulate or a.command:
        live = Handler.live = Live(made_up=not a.qnx)
        if a.simulate:
            work = [(simulate, live)]
        else:
            work = [(ask, live, children, BASH + [ASK] if a.qnx else shlex.split(a.command))]
            if a.qnx or a.can_command:
                work.append((listen, live, children, BASH + [LISTEN] if a.qnx else shlex.split(a.can_command)))

    for name in ("SIGTERM", "SIGBREAK"):  # they stop it as Ctrl+C does, so that the children end too
        if hasattr(signal, name):
            signal.signal(getattr(signal, name), signal.default_int_handler)
    try:
        server = Server(("127.0.0.1", a.port), functools.partial(Handler, directory=SITE))
    except OSError as e:
        sys.exit(f"live_server: port {a.port} is not free ({e.strerror}). Stop the other live_server.py, or choose another --port.")
    with server:
        for job, *what in work:
            threading.Thread(target=job, args=what, daemon=True).start()
        print(f"live_server: http://127.0.0.1:{a.port}/{'viewer?mode=live' if work else ''}", flush=True)
        sender = share.start(live, functools.partial(print, flush=True)) if a.share else None
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
        finally:
            children.stop()
            if sender:
                sender.stop()


if __name__ == "__main__":
    main()
