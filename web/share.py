#!/usr/bin/env python3
"""share.py: sends to the public page what QNX says on this computer, as it happens, so that anybody can see it live.
live_server.py starts it with --share. It only sends: of every answer it looks at the number, and it has no way to
receive anything for QNX or for the car. Differs from live_server.py, which reads QNX and serves the page on this computer.

The address and the key live outside the repository, in ~/.chaka-live (the address in the first line, the key in the second),
or in CHAKA_LIVE_URL and CHAKA_LIVE_KEY. The key is never printed.
Usage:  python web/share.py --new [address]   makes that file with a new key, if there is none
"""
import http.client
import json
import os
import re
import secrets
import sys
import threading
import time
import urllib.parse

FILE = os.path.join(os.path.expanduser("~"), ".chaka-live")
PUBLIC = "https://chaka-bridge.pages.dev"
KEY = re.compile(r"[A-Za-z0-9_-]{32,128}")  # no spaces and no line ends: http.client repeats a bad header in its error
BEAT, SOON, LOOK = 1, 0.5, 0.1  # seconds: between two beats, between two sends when something happened, and between two looks
AGAIN, PATIENCE = 2, 3          # after a no, and for one answer
STEPS = 20                      # the same as in relay/rules.js

# Only these leave this computer, and relay/rules.js takes no other.
FIELDS = ("scene", "decision", "reason", "laser", "sound", "confidence", "lost", "press", "left", "raised", "still", "blocked")
SOURCES = {"Recorded from QNX": "real", "Real QNX, simulated distances": "typed", "Simulated source": "made up"}

SAYS = {
    204: "the public page shows this now.",
    400: "the public page did not understand this: publish it again, from the same version.",
    401: "the public page does not know this key.",
    404: "that address has no receiver: publish the page from web/, with functions/.",
    405: "that address has no receiver: publish the page from web/, with functions/.",
    409: "another program is sending already: stop it. Its place is free some seconds later.",
    503: "the public page has no key or no table yet, or it used up what is free today.",
    0: "no connection with the public page.",
}


def settings(env=os.environ, file=FILE):
    """The address, the key, and what is missing to send. What is wrong is named, and never repeated."""
    lines = []
    if os.path.isfile(file):
        with open(file, encoding="utf-8-sig") as f:
            lines = [line.strip() for line in f]
    lines += ["", ""]
    url, key = env.get("CHAKA_LIVE_URL") or lines[0], env.get("CHAKA_LIVE_KEY") or lines[1]
    at = urllib.parse.urlsplit(url)
    here = at.hostname in ("127.0.0.1", "localhost")
    if not url:
        missing = f"the address: CHAKA_LIVE_URL, or the first line of {file}"
    elif at.scheme != "https" and not (here and at.scheme == "http"):  # the key never goes in the clear
        missing = "an address that starts with https://"
    elif not key:
        missing = f"the key: CHAKA_LIVE_KEY, or the second line of {file}"
    elif not KEY.fullmatch(key):
        missing = "a good key: from 32 to 128 letters, numbers, - or _"
    else:
        missing = None
    return url, key, missing


def message(answer):
    """What live_server.py says at /live.json?after=0, only with what the public page may know: no notes, no paths, no names."""
    def clean(step):
        return {k: step[k] for k in FIELDS if k in step}

    return {"session": answer["server"], "state": answer["state"], "date": answer["date"], "last": answer["last"],
            "source": answer["source"] and SOURCES[answer["source"]["label"]], "step": clean(answer["step"]),
            "events": [{"n": e["n"], "source": SOURCES[e["source"]["label"]], "step": clean(e["step"])} for e in answer["events"][-STEPS:]]}


class Sender:
    """One connection, one message at a time. Whatever happens to it, the page of this computer goes on."""

    def __init__(self, live, url, key, tell=print):
        at = urllib.parse.urlsplit(url)
        kind = http.client.HTTPSConnection if at.scheme == "https" else http.client.HTTPConnection
        self.connect = lambda: kind(at.hostname, at.port, timeout=PATIENCE)
        self.live, self.tell, self.line, self.told, self.shown = live, tell, None, None, False
        self.headers = {"Authorization": f"Bearer {key}", "Content-Type": "application/json", "User-Agent": "chaka-live"}
        self.done, self.thread = threading.Event(), threading.Thread(target=self.run, daemon=True)

    def post(self, what):
        """The number of the answer, or 0 without one. http.client follows no redirection, so the key goes to one place only."""
        try:
            self.line = self.line or self.connect()
            self.line.request("POST", "/live/send", json.dumps(what, separators=(",", ":")), self.headers)
            r = self.line.getresponse()
            r.read(1024)  # thrown away: only to use the connection again
            return r.status
        except (OSError, http.client.HTTPException):
            self.close()
            return 0

    def close(self):
        if self.line:
            self.line.close()
        self.line = None

    def say(self, status):
        if status != 429 and status != self.told:  # 429: too soon, and the next one brings it
            self.told = status
            self.tell(f"share: {SAYS.get(status, f'the public page answered {status}.')}")

    def run(self):
        before, at, pause = None, 0, 0
        while not self.done.wait(LOOK):
            what = message(self.live.answer(0))
            now, news = time.monotonic(), (what["session"], what["state"], what["last"])
            if now - at < (pause or (SOON if news != before else BEAT)):
                continue
            at, status = now, self.post(what)
            self.say(status)
            pause = 0 if status in (204, 429) else AGAIN
            if status == 204:
                before, self.shown = news, True

    def start(self):
        self.thread.start()
        return self

    def stop(self):
        """The goodbye deletes what the public page has. Without it, it is old after 4 seconds, and nobody sees it."""
        self.done.set()
        self.thread.join(PATIENCE + 1)
        if self.shown and not self.thread.is_alive():
            self.post({"session": self.live.id, "end": True})
        self.close()


def start(live, tell=print):
    """A sender that is already sending, or None: then it says what is missing, and the rest goes on."""
    url, key, missing = settings()
    if missing:
        tell(f"share: not sending. It needs {missing}. The page on this computer works the same.")
        return None
    return Sender(live, url, key, tell).start()


def new(url, file=FILE):
    """The file with a new key, for its owner only. It never writes over one."""
    with open(os.open(file, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w", encoding="utf-8", newline="\n") as f:
        f.write(f"{url}\n{secrets.token_urlsafe(32)}\n")


if __name__ == "__main__":
    if sys.argv[1:2] != ["--new"] or len(sys.argv) > 3:
        sys.exit(__doc__)
    try:
        new(sys.argv[2] if len(sys.argv) == 3 else PUBLIC)
        print(f"share: {FILE} has a new key. Nobody else has to see it.")
    except FileExistsError:
        sys.exit(f"share: {FILE} is there already, and it stays as it is.")
