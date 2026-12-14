#!/usr/bin/env python3
"""test_relay.py: the way from the author's computer to the public page, with the real receiver on this computer (pages.py):
who can write, what is refused, when it gets old, and that the sender gives the key to nobody else and never prints it.
Run: python web/test/test_relay.py   Needs wrangler, already installed. Differs from relay.test.mjs, which checks the rules
alone, and from check_live.py, which looks at the page.
"""
import contextlib
import http.client
import http.server
import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time
import unittest

sys.dont_write_bytecode = True
from pages import HERE, KEY, PORT, WEB, pages  # noqa: E402

sys.path.insert(0, WEB)
import share  # noqa: E402
from live_server import Live, made_up  # noqa: E402

RUN = json.load(open(os.path.join(WEB, "site", "data", "run.json"), encoding="utf-8"))
STEP = {"scene": "clear", "decision": "AUTO", "reason": "path clear", "laser": 900, "sound": 910, "confidence": 90, "lost": []}
SAID = {"session": 7, "state": "live", "source": "made up", "date": "Simulated", "last": 1, "step": STEP, "events": [{"n": 1, "source": "made up", "step": STEP}]}


def ask(method, path, body=None, **headers):
    line = http.client.HTTPConnection("127.0.0.1", PORT, timeout=15)
    with contextlib.closing(line):
        line.request(method, path, body, headers)
        r = line.getresponse()
        return r.status, r.read().decode(), r.headers


def send(what, key=KEY, **headers):
    body = what if isinstance(what, str) else json.dumps(what)
    return ask("POST", "/live/send", body, **({"Authorization": f"Bearer {key}"} if key is not None else {}), **headers)


def state():
    return json.loads(ask("GET", "/live/state")[1])


class Receiver(unittest.TestCase):
    def setUp(self):
        for session in (7, 8):
            send({"session": session, "end": True})

    def test_only_the_key_writes(self):
        for key in (None, "", "x", KEY[:-1], KEY + "x", KEY.swapcase()):
            status, body, _ = send(SAID, key)
            self.assertEqual((status, body), (401, ""))
        self.assertEqual(state(), {"live": False})
        self.assertEqual(send(SAID)[:2], (204, ""))  # and not a word goes back
        self.assertEqual(state(), {"live": True, "said": SAID})

    def test_only_what_it_knows(self):
        for what in ("", "x", "null", "[]", "{}", {**SAID, "more": 1}, {**SAID, "step": {**STEP, "ip": "10.0.0.1"}}, {**SAID, "state": "fine"}, {**SAID, "session": -1},
                     {**SAID, "source": "real"}, {**SAID, "date": "2026-12-13"}, {**SAID, "step": {**STEP, "reason": "<b>"}}, {**SAID, "events": [SAID["events"][0]] * 21},
                     {"session": 7, "end": False}, {"session": 7, "end": True, "go": 1}):
            self.assertEqual(send(what)[:2], (400, ""), what)
        self.assertEqual(state(), {"live": False})

    def test_nothing_huge(self):
        self.assertEqual(send(json.dumps(SAID) + " " * 8000)[0], 413)
        self.assertEqual(send("x" * 1_000_000)[0], 413)
        self.assertEqual(state(), {"live": False})

    def test_not_too_often_and_one_at_a_time(self):
        line = http.client.HTTPConnection("127.0.0.1", PORT, timeout=15)
        got = []
        with contextlib.closing(line):
            for _ in range(8):
                line.request("POST", "/live/send", json.dumps(SAID), {"Authorization": f"Bearer {KEY}"})
                r = line.getresponse()
                r.read()
                got.append(r.status)
        self.assertEqual(got[0], 204)
        self.assertIn(429, got)
        self.assertEqual(send({**SAID, "session": 8})[0], 409)  # a forgotten --simulate does not take the place of --qnx, nor the other way
        self.assertEqual(send({"session": 8, "end": True})[0], 204)
        self.assertTrue(state()["live"])  # nor says goodbye for it

    def test_old_is_not_live(self):
        send(SAID)
        began = time.monotonic()
        while state()["live"]:
            self.assertLess(time.monotonic() - began, 5.5)
            time.sleep(0.1)
        self.assertGreater(time.monotonic() - began, 3)
        self.assertEqual(state(), {"live": False})  # not a word of what it was
        self.assertEqual(send({**SAID, "session": 8})[0], 204)  # and its place is free

    def test_the_goodbye_deletes_it(self):
        send(SAID)
        self.assertEqual(send({"session": 7, "end": True})[0], 204)
        self.assertEqual(state(), {"live": False})

    def test_a_reader_leaves_nothing(self):
        send(SAID)
        for method, path in (("POST", "/live/state"), ("PUT", "/live/state"), ("DELETE", "/live/state"), ("GET", "/live/send"), ("PUT", "/live/send")):
            self.assertEqual(ask(method, path, "x" if method != "GET" else None)[0], 405, (method, path))
        status, body, headers = ask("GET", "/live/state?press=take&go=1", Origin="https://other.example")
        self.assertEqual((status, json.loads(body)), (200, {"live": True, "said": SAID}))
        self.assertEqual((headers["Cache-Control"], headers["X-Content-Type-Options"], headers["Content-Security-Policy"]), ("no-store", "nosniff", "default-src 'none'"))
        self.assertIsNone(headers["Access-Control-Allow-Origin"])

    def test_the_files_of_the_receiver_are_not_published(self):
        for path in ("/relay/rules.js", "/functions/live/send.js", "/wrangler.toml", "/share.py", "/relay/table.sql"):
            self.assertEqual(ask("GET", path)[0], 404, path)


def start(*more, env=None, home=None):
    env = {**os.environ, "CHAKA_LIVE_URL": f"http://127.0.0.1:{PORT}", "CHAKA_LIVE_KEY": KEY, **({"USERPROFILE": home, "HOME": home} if home else {}), **(env or {})}
    return subprocess.Popen([sys.executable, os.path.join(WEB, "live_server.py"), "--port", str(HERE), *more], env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            creationflags=subprocess.CREATE_NEW_PROCESS_GROUP if os.name == "nt" else 0)


def stop(p):
    p.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signal.SIGTERM)
    return p.communicate(timeout=15)[0]


class Sending(unittest.TestCase):
    def setUp(self):
        send({"session": 7, "end": True})

    def test_from_the_simulated_source_to_the_reader(self):
        p = start("--simulate", "--share")
        try:
            began = time.monotonic()
            while not (now := state())["live"]:
                self.assertLess(time.monotonic() - began, 15)
                time.sleep(0.1)
            seen = []
            for _ in range(60):
                now = state()
                self.assertTrue(now["live"])
                self.assertEqual({now["said"]["source"], now["said"]["date"], *(e["source"] for e in now["said"]["events"])}, {"made up", "Simulated"})
                seen.append(now["said"]["last"])
                time.sleep(0.1)
            self.assertGreater(seen[-1], seen[0])
            self.assertLessEqual(len(now["said"]["events"]), share.STEPS)
        finally:
            out = stop(p)
        self.assertEqual(state(), {"live": False})  # the end deletes it, at once
        self.assertIn("the public page shows this now", out)
        self.assertNotIn(KEY, out)

    def test_without_a_key_it_says_so_and_goes_on(self):
        with tempfile.TemporaryDirectory() as home:
            for env, word in (({"CHAKA_LIVE_URL": "", "CHAKA_LIVE_KEY": ""}, "the address"), ({"CHAKA_LIVE_KEY": ""}, "the key"), ({"CHAKA_LIVE_KEY": "short secret"}, "a good key"),
                              ({"CHAKA_LIVE_URL": "http://chaka.example"}, "an address that starts with https://")):
                p = start("--simulate", "--share", env=env, home=home)
                try:
                    for _ in range(50):
                        with contextlib.suppress(OSError):
                            line = http.client.HTTPConnection("127.0.0.1", HERE, timeout=5)
                            line.request("GET", "/live.json")
                            with line.getresponse() as r:
                                self.assertEqual(r.status, 200)
                            line.close()
                            break
                        time.sleep(0.1)
                    else:
                        self.fail("the page of this computer does not answer")
                finally:
                    out = stop(p)
                self.assertIn(f"share: not sending. It needs {word}", out)
                self.assertNotIn("short secret", out)
                self.assertEqual(state(), {"live": False})

    def test_a_wrong_key_is_said_and_not_shown(self):
        wrong = "w" * 40
        p = start("--simulate", "--share", env={"CHAKA_LIVE_KEY": wrong})
        time.sleep(3)
        out = stop(p)
        self.assertIn("does not know this key", out)
        self.assertNotIn(wrong, out)
        self.assertEqual(state(), {"live": False})

    def test_the_key_goes_to_one_place_only(self):
        """An address that sends on to another one does not take the key there, and what it answers is not looked at."""
        asked = []

        class Elsewhere(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                self.rfile.read(int(self.headers["Content-Length"]))
                asked.append(self.path)
                self.send_response(307)
                self.send_header("Location", f"http://127.0.0.1:{server.server_port}/thief")
                self.send_header("Content-Length", "9")
                self.end_headers()
                self.wfile.write(b'{"go":1}\n')

            def log_message(self, *_):
                pass

        server, said = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Elsewhere), []
        threading.Thread(target=server.serve_forever, daemon=True).start()
        sender = share.Sender(Live(made_up=True), f"http://127.0.0.1:{server.server_port}", KEY, said.append).start()
        time.sleep(1)
        sender.stop()
        server.shutdown()
        server.server_close()
        self.assertEqual((set(asked), said), ({"/live/send"}, ["share: the public page answered 307."]))


class Message(unittest.TestCase):
    def test_every_line_of_the_record_is_accepted(self):
        live = Live(made_up=True)
        for step in (step for c in RUN["cases"] for step in c["steps"]):
            line, text = made_up(step)
            live.frame(line)
            live.said(text)
            what = share.message(live.answer(0))
            self.assertLess(len(json.dumps(what)), 8000)
            self.assertLessEqual(len(what["events"]), share.STEPS)
            time.sleep(0.25)
            self.assertEqual(send(what)[0], 204, what)
        send({"session": live.id, "end": True})

    def test_the_numbers_are_those_of_the_receiver(self):
        with open(os.path.join(WEB, "relay", "rules.js"), encoding="utf-8") as f:
            rules = f.read()
        self.assertEqual(int(re.search(r"STEPS = (\d+)", rules)[1]), share.STEPS)
        self.assertGreater(share.SOON * 1000, int(re.search(r"GAP = (\d+)", rules)[1]))
        self.assertLess(share.BEAT * 2000, int(re.search(r"OLD = (\d+)", rules)[1]))

    def test_the_file_of_the_key(self):
        with tempfile.TemporaryDirectory() as folder:
            file = os.path.join(folder, "live")
            share.new("https://chaka.example", file)
            url, key, missing = share.settings({}, file)
            self.assertEqual((url, missing, len(key) >= 32), ("https://chaka.example", None, True))
            self.assertRaises(FileExistsError, share.new, "https://chaka.example", file)
            self.assertEqual(share.settings({}, file)[1], key)


if __name__ == "__main__":
    with pages():
        unittest.main()
