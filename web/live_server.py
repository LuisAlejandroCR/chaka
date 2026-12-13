#!/usr/bin/env python3
"""live_server.py: the page of chaka on this computer, with the same headers as the public one. With --qnx it also serves
/live.json: what the guard says in QNX right now. It only reads: there is no way to send anything to QNX or to the car.
Differs from tools/host/rehearse.py, which drives the tests.

Usage:  python web/live_server.py [--port 8013]             the replay
        python web/live_server.py --qnx [--command "..."]   the live view, at /?live
  --command   what prints /dev/chaka/decision and /dev/chaka/status; by default, ssh to the QNX of tools/qemu
Only this computer can open it (127.0.0.1). Stop it with Ctrl+C.
"""
import argparse
import functools
import http.server
import json
import os
import re
import shlex
import subprocess
import sys
import threading
import time

SITE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "site")
SSH = ("ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=2 "
       "-i ~/.ssh/id_ed25519 -p 2222 root@127.0.0.1 'cat /dev/chaka/decision /dev/chaka/status'")
QNX = (["wsl", "-d", "Ubuntu-24.04", "-e"] if os.name == "nt" else []) + ["bash", "-c", SSH]


def read_step(text):
    """The two texts of QNX as one line of the record. Whatever is not understood counts as no answer."""
    field = dict(re.findall(r"^([\w ]+): (.*)$", text, re.M))
    decision = field.get("decision")
    if decision not in ("AUTO", "STOP", "DRIVER"):
        return {"scene": "clear", "decision": None, "reason": None, "laser": None, "sound": None, "lost": ["qnx"]}
    car = field.get("car", "")
    heard = car.startswith("fresh")

    def mm(sensor):
        found = re.search(rf"{sensor} (\d+) mm", car)
        return int(found[1]) if heard and found else None

    lost = []
    if field.get("bridge") == "missing":
        lost = ["qnx"]
    elif field.get("link") == "down":
        lost = ["wifi"]
    elif not heard:
        lost = ["can"]
    reason = field.get("reason")
    scene = {"obstacle ahead": "block", "sensors disagree": "glass"}.get(reason, "clear")
    return {"scene": scene, "decision": decision, "reason": reason, "laser": mm("laser"), "sound": mm("ultrasonic"), "lost": lost}


class Guard(threading.Thread):
    """Asks QNX again and again. An answer that gets old is dropped: the page must not keep showing AUTO."""

    OLD = 5

    def __init__(self, command):
        super().__init__(daemon=True)
        self.command, self.step, self.at = command, read_step(""), 0.0

    def run(self):
        while True:
            try:
                done = subprocess.run(self.command, capture_output=True, text=True, timeout=self.OLD, stdin=subprocess.DEVNULL)
                self.step, self.at = read_step(done.stdout), time.monotonic()
            except (OSError, subprocess.SubprocessError):
                self.step = read_step("")
            time.sleep(0.3)

    def answer(self):
        step = self.step if time.monotonic() - self.at < self.OLD else read_step("")
        heard = step["decision"] is not None
        return {"label": "Live from QNX" if heard else "Live: QNX does not answer",
                "note": "What the guard says now. The picture is an illustration." if heard else "Waiting for the guard in QNX.",
                "step": step}


def site_headers():
    """The block "/*" of _headers, the file that the public host reads."""
    with open(os.path.join(SITE, "_headers"), encoding="utf-8") as f:
        return [tuple(line.strip().split(": ", 1)) for line in f if line.startswith("  ")]


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    guard = None
    extra = site_headers()
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map, ".js": "text/javascript", ".webp": "image/webp",
                      ".woff": "font/woff", ".json": "application/json", ".svg": "image/svg+xml"}

    def do_GET(self):
        if self.path.split("?")[0] != "/live.json" or not self.guard:
            return super().do_GET()
        body = json.dumps(self.guard.answer()).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def end_headers(self):
        for name, value in self.extra:
            self.send_header(name, value)
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_message(self, *_):
        pass


class Server(http.server.ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        """A browser that leaves halfway is not news."""
        if not isinstance(sys.exception(), ConnectionError):
            super().handle_error(request, client_address)


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--port", type=int, default=8013)
    a.add_argument("--qnx", action="store_true")
    a.add_argument("--command")
    a = a.parse_args()
    if a.qnx or a.command:
        Handler.guard = Guard(shlex.split(a.command) if a.command else QNX)
        Handler.guard.start()
    with Server(("127.0.0.1", a.port), functools.partial(Handler, directory=SITE)) as server:
        print(f"live_server: http://127.0.0.1:{a.port}/{'?live' if Handler.guard else ''}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
