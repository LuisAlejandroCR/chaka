#!/usr/bin/env python3
"""test_live_server.py: the reading of QNX in live_server.py: every state, broken and old answers, the presses in the frames,
the list of events, who may ask, and what is left after it stops. No QNX: made-up commands and the simulated source.
Run: python web/test/test_live_server.py   Needs node for one test. Differs from check_page.py, which opens the pages.
"""
import http.client
import json
import os
import re
import signal
import socket
import subprocess
import sys
import tempfile
import time
import unittest

WEB = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, WEB)
sys.dont_write_bytecode = True  # no __pycache__ next to the server
import live_server  # noqa: E402
from live_server import Live, made_up, read_answer  # noqa: E402

PORT = 8022
RUN = json.load(open(os.path.join(WEB, "site", "data", "run.json"), encoding="utf-8"))

STATUS = ("link: up\nbus: running\nbus errors: tx 0, rx 0\ngateway: from bus 812, to bus 90, dropped 0\n"
          "bridge: from bus 812, to bus 90, udp gaps 0, overruns 0, open 2\n")


def qnx(decision="AUTO", reason="path clear", car="fresh, laser 900 mm, ultrasonic 910 mm", pilot="fresh, confidence 90 %",
        bridge="open", status=STATUS):
    return (f"qnx\ndecision: {decision}\nreason: {reason}\ncar: {car}\nautopilot: {pilot}\ndriver: watching\n"
            f"bridge: {bridge}\n{status}")


def frame(request=0, flags=0x07):
    return f"120#84038E03{flags:02X}{request:02X}2A\n"


def warned(reason="sensor missing", warning="7 s left", still="none", decision="TAKEOVER", car="fresh, laser missing, ultrasonic 910 mm"):
    """The guard of this repository, with its two lines about the warning."""
    return qnx(decision, reason, car).replace("bridge: open\n", f"bridge: open\nwarning: {warning}\nstill wrong: {still}\n")


AUTO, STOP = qnx(), qnx("STOP", "obstacle ahead", "fresh, laser 200 mm, ultrasonic missing")
SILENT = qnx("DRIVER", "car silent", "silent, laser 900 mm, ultrasonic 910 mm", "silent, confidence 90 %")


class Text(unittest.TestCase):
    def test_states(self):
        for text, state, decision, lost in (
                ("", "off", None, ["qnx"]), ("qnx\n", "no guard", None, []), ("qnx\n" + STATUS, "no guard", None, []),
                (qnx("DRIVER", "car silent", "silent, laser missing, ultrasonic missing", bridge="missing", status=""), "no bridge", "DRIVER", ["qnx"]),
                (SILENT.replace("link: up", "link: down"), "no wifi", "DRIVER", ["wifi"]),
                (SILENT, "no can", "DRIVER", ["can"]), (AUTO, "live", "AUTO", []), (STOP, "live", "STOP", [])):
            with self.subTest(state=state):
                got, step = read_answer(text)
                self.assertEqual((got, step["decision"], step["lost"]), (state, decision, lost))
                self.assertIn(state, live_server.NOTES)

    def test_readings(self):
        self.assertEqual([read_answer(STOP)[1][k] for k in ("scene", "laser", "sound", "confidence")], ["block", 200, None, 90])
        self.assertEqual([read_answer(SILENT)[1][k] for k in ("laser", "sound", "confidence")], [None] * 3, "the last ones are old")

    def test_broken(self):
        for text in (AUTO.replace("path clear", "all good"), AUTO.replace("AUTO", "STOP"), AUTO.replace("900 mm", "900"),
                     AUTO.replace("AUTO", "PROCEED"), AUTO.replace("fresh", "fine"), "hello\n", "decision: AUTO\n",
                     qnx(status=""), qnx(status="link: maybe\n")):
            self.assertEqual(read_answer(text)[0], "off", text)

    def test_cut_anywhere(self):
        for text in (AUTO, warned(), warned("nobody took over", "none", "sensor missing", "DRIVER")):
            whole = text.index("link: up") + len("link: up")
            for end in range(len("qnx\n") + 1, whole):
                self.assertEqual(read_answer(text[:end])[0], "off", text[:end])

    def test_the_warning(self):
        new = ("left", "raised", "still")
        for text, want in ((warned(), ("TAKEOVER", 7, None, None)), (warned(warning="6 s left, raised"), ("TAKEOVER", 6, True, None)),
                           (warned("nobody took over", "none", "sensor missing", "DRIVER"), ("DRIVER", None, None, "sensor missing")),
                           (warned("driver took over", "none", "pilot silent", "DRIVER"), ("DRIVER", None, None, "pilot silent")),
                           (warned("path clear", "none", "none", "AUTO"), ("AUTO", None, None, None))):
            state, step = read_answer(text)
            self.assertEqual((state, step["decision"], *map(step.get, new)), ("live", *want), text)
        self.assertFalse(set(new) & set(read_answer(AUTO)[1]), "a guard from before says nothing new, and neither do we")
        for text in (warned(warning="none"), warned(decision="DRIVER"), warned("car silent"), warned("nobody took over"), qnx("TAKEOVER", "sensor missing")):
            self.assertEqual(read_answer(text)[0], "off", text)

    def test_it_reads_what_the_guard_prints(self):
        def source(path):
            with open(os.path.join(WEB, "..", "qnx", path), encoding="utf-8") as f:
                return f.read()
        guard = source("takeover_guard/main.c")
        self.assertIn(r'"decision: %s\nreason: %s\ncar: %s, laser %s, ultrasonic %s\n"', guard)
        self.assertIn(r'"autopilot: %s, confidence %u %%\ndriver: %s\nbridge: %s\n"', guard)
        self.assertIn(r'"link: %s\nbus: %s\n', source("bridge/main.c"))
        names = re.findall(r'case REASON_\w+: return "(.+)";', source("takeover_guard/takeover_policy.c"))
        self.assertEqual(sorted(names), sorted([*live_server.REASONS, "none"]))
        self.assertIn(r'"warning: %s\nstill wrong: %s\n"', guard)
        self.assertIn(r'"%u s left%s", app.verdict.seconds_left, app.verdict.raised ? ", raised" : ""', guard)


def seen(live, after=0):
    return [(e["step"]["decision"], e["step"].get("press"), e["source"]["kind"]) for e in live.answer(after)["events"]]


class Events(unittest.TestCase):
    def test_only_changes(self):
        live = Live(made_up=True)
        for text in (AUTO, AUTO.replace("900", "640"), STOP, AUTO, AUTO):
            live.said(text)
        self.assertEqual([e[0] for e in seen(live)], ["AUTO", "STOP", "AUTO"])
        self.assertEqual([e["n"] for e in live.answer(1)["events"]], [2, 3])
        self.assertEqual((live.answer()["events"], live.answer()["last"]), ([], 3))
        self.assertEqual(len(live.answer(40)["events"]), 3, "the number is from before the server started again")

    def test_presses(self):
        live = Live(made_up=True)
        live.frame(frame(1))  # asked for before this server was there
        live.said(AUTO)
        for line in (frame(1), frame(0), "121#5A07\n", frame(1), frame(1), frame(0), frame(3), "120#8403\n", "120#R7\n",
                     "00000120#84038E03070233\n", frame(2), frame(2), frame(0)):
            live.frame(line)
        self.assertEqual([e[1] for e in seen(live)], [None, "take", "give back"])

    def test_a_person_held_by_an_obstacle_is_a_stop(self):
        """The car says it with the bit 0x20 of its frame: the box shows STOP, and so does the page."""
        live = Live(made_up=True)
        driving = qnx("DRIVER", "driver took over")
        live.frame(frame())
        live.said(driving)
        self.assertNotIn("blocked", live.answer()["step"])
        live.frame(frame(flags=0x27))
        self.assertIs(live.answer()["step"].get("blocked"), True, "at once, without waiting for QNX")
        live.said(driving)
        self.assertIs(live.answer()["step"].get("blocked"), True, "a new answer of QNX keeps it")
        live.frame(frame(flags=0x27))
        live.frame(frame())
        self.assertNotIn("blocked", live.answer()["step"])
        self.assertEqual([e["step"].get("blocked") for e in live.answer(0)["events"]], [None, True, None])
        live.frame(frame(flags=0x27))
        live.deaf()
        self.assertNotIn("blocked", live.answer()["step"], "without frames nobody knows")

    def test_recorded_is_only_for_real_sensors(self):
        live = Live(made_up=False)
        live.said(AUTO)
        self.assertEqual((seen(live), live.answer()["source"]), ([], None), "it does not know yet")
        self.assertIn("Nothing is recorded yet", live.answer()["note"])
        live.frame(frame())
        live.said(AUTO)
        live.frame(frame(flags=0x03))
        live.said(AUTO)
        self.assertEqual([e[2] for e in seen(live)], ["recorded", "simulated"])
        self.assertIn("simulated", live.answer()["label"])
        self.assertRegex(live.answer()["date"], r"^\d{4}-\d\d-\d\d$", "QNX is real: the record has its date, and no time")
        live.deaf()
        live.said(STOP)
        self.assertEqual((len(seen(live)), live.answer()["source"]), (2, None), "without frames it does not know any more")
        fake = Live(made_up=True)
        fake.frame(frame())
        fake.said(AUTO)
        answer = fake.answer(0)
        self.assertEqual({answer["label"], answer["source"]["label"], answer["events"][0]["source"]["label"]}, {"Simulated source"})
        self.assertEqual(seen(fake)[0][2], "simulated")

    def test_after_a_restart_the_page_can_tell(self):
        first, second = Live(made_up=True), Live(made_up=True)
        for live in (first, second):
            live.said(AUTO)
        self.assertEqual(first.answer(0)["last"], second.answer(0)["last"])
        self.assertEqual(first.answer()["server"], first.answer(0)["server"])
        self.assertNotEqual(first.answer()["server"], second.answer()["server"], "the count alone does not tell")

    def test_bounded(self):
        live = Live(made_up=True)
        for i in range(live_server.KEEP):
            live.said(STOP if i % 2 else AUTO)
        live.said("")
        self.assertEqual((live.answer(0)["last"], len(live.answer(0)["events"])), (live_server.KEEP + 1, live_server.KEEP))

    def test_old_is_not_fresh(self):
        live = Live(made_up=True)
        live.said(AUTO)
        live.at -= live_server.OLD + 1
        answer = live.answer(0)
        self.assertEqual((answer["state"], answer["step"]["decision"]), ("off", None))
        self.assertEqual([e[0] for e in seen(live)], ["AUTO", None])

    def test_the_simulated_source_becomes_a_record_of_the_demo(self):
        live, pause, live_server.PAUSE = Live(made_up=True), live_server.PAUSE, 0
        self.addCleanup(setattr, live_server, "PAUSE", pause)
        live_server.simulate(live, times=1)
        code = ("import { readFileSync } from 'node:fs'; import { newRecording, addEvents, toRun, toJson } from './site/js/data.js';"
                "process.stdout.write(toJson(toRun(addEvents(newRecording(), JSON.parse(readFileSync(0, 'utf8'))))));")
        done = subprocess.run(["node", "--input-type=module", "-e", code], input=json.dumps(live.answer(0)), cwd=WEB,
                              capture_output=True, encoding="utf-8", check=True)
        run = json.loads(done.stdout)
        self.assertEqual(run["source"], {"kind": "simulated", "label": "Simulated source"})
        self.assertEqual([c["id"] for c in run["cases"]], [{"laser": "sensors", "nobody": "button"}.get(c["id"], c["id"]) for c in RUN["cases"]])
        for got, want in zip(run["cases"], RUN["cases"]):
            for key in ("scene", "reason", "laser", "sound", "lost", "press", "left", "raised", "still"):
                if key != "reason" or got["id"] != "wifi":  # the demo tells it as the car sees it: no answer at all
                    self.assertEqual([s.get(key) for s in got["steps"]], [s.get(key) for s in want["steps"]], (got["id"], key))

    def test_the_public_page_knows_every_answer_of_this_server(self):
        live, pause, live_server.PAUSE = Live(made_up=True), live_server.PAUSE, 0
        self.addCleanup(setattr, live_server, "PAUSE", pause)
        answers = [Live(made_up=False).answer(0)]
        live_server.simulate(live, times=1)
        answers.append(live.answer(0))
        for text in ("", "qnx\n", AUTO, STOP, SILENT, SILENT.replace("link: up", "link: down"), warned(), warned("nobody took over", "none", "sensor missing", "DRIVER")):
            live.said(text)
            answers.append(live.answer())
        code = ("import { readFileSync } from 'node:fs'; import { isLive } from './site/js/connect.js';"
                "process.stdout.write(JSON.stringify(JSON.parse(readFileSync(0, 'utf8')).map(isLive)));")
        done = subprocess.run(["node", "--input-type=module", "-e", code], input=json.dumps(answers), cwd=WEB, capture_output=True, encoding="utf-8", check=True)
        self.assertEqual(json.loads(done.stdout), [True] * len(answers))

    def test_made_up_says_what_the_record_says(self):
        for step in (s for c in RUN["cases"] for s in c["steps"] if s["decision"]):
            got = read_answer(made_up(step)[1])[1]
            self.assertEqual({k: got[k] for k in got if k != "confidence"}, {k: step[k] for k in got if k != "confidence"})


class Server(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)

    def path(self, name):
        return os.path.join(self.dir.name, name).replace("\\", "/")

    def write(self, name, text):
        with open(self.path(name) + ".new", "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        os.replace(self.path(name) + ".new", self.path(name))

    def script(self, name, code):
        self.write(name, code)
        return f'"{sys.executable.replace(os.sep, "/")}" "{self.path(name)}"'

    def serve(self, *more, **pipes):
        # Its own group: the signal of stop() must not reach this test. The children of the test ignore it.
        group = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == "nt" else {"start_new_session": True}
        p = subprocess.Popen([sys.executable, os.path.join(WEB, "live_server.py"), "--port", str(PORT), *more],
                             stdout=subprocess.PIPE, **group, **pipes)
        self.addCleanup(p.stdout.close)
        self.addCleanup(p.wait)
        self.addCleanup(p.kill)
        self.assertIn(str(PORT).encode(), p.stdout.readline())
        return p

    def stop(self, p):
        p.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signal.SIGTERM)
        self.assertEqual(p.wait(10), 0)

    def ask(self, path="/live.json", method="GET", host=f"127.0.0.1:{PORT}", **more):
        c = http.client.HTTPConnection("127.0.0.1", PORT, timeout=5)
        try:
            c.request(method, path, headers={"Host": host, **{k.replace("_", "-"): v for k, v in more.items()}})
            r = c.getresponse()
            return r.status, r.headers, r.read()
        finally:
            c.close()

    def wait(self, test, path="/live.json?after=0"):
        end = time.monotonic() + 15
        while time.monotonic() < end:
            answer = json.loads(self.ask(path)[2])
            if test(answer):
                return answer
            time.sleep(0.1)
        self.fail(answer)

    def serve_file(self, *more):
        """A QNX that says what the file "said" holds; while it is not there, it does not end."""
        return self.serve("--command", self.script("ask.py", f"""
import sys, time
try: sys.stdout.write(open({self.path("said")!r}).read())
except OSError: time.sleep(60)
"""), *more)

    def test_states_and_old_answers(self):
        self.write("said", AUTO)
        self.serve_file()
        answer = self.wait(lambda a: a["state"] == "live")
        self.assertEqual(answer["step"], {"scene": "clear", "decision": "AUTO", "reason": "path clear", "laser": 900,
                                          "sound": 910, "confidence": 90, "lost": []})
        self.assertTrue(answer["note"] and answer["label"] == "Simulated source")
        for text, state in ((STOP, "live"), ("qnx\n" + STATUS, "no guard"), (SILENT, "no can"),
                            (SILENT.replace("link: up", "link: down"), "no wifi"), (AUTO, "live"), (AUTO[:60], "off"), (AUTO, "live")):
            self.write("said", text)
            self.wait(lambda a: a["state"] == state and a["step"] == read_answer(text)[1])
        os.remove(self.path("said"))  # from now on QNX hangs, and the AUTO gets old
        self.assertEqual(self.wait(lambda a: a["state"] == "off")["step"]["decision"], None)

    def test_the_answer_does_not_show_the_pace(self):
        self.write("said", AUTO)
        self.serve_file("--can-command", self.script("can.py", f"while True: print({frame().strip()!r}, flush=True)"))
        self.wait(lambda a: a["events"])
        first = self.ask("/live.json?after=0")
        time.sleep(2)
        self.assertEqual(self.ask("/live.json?after=0")[2], first[2], "many questions and frames later")
        answer = json.loads(first[2])
        self.assertEqual(set(answer), {"server", "state", "label", "date", "note", "source", "step", "last", "events"})
        self.assertEqual(answer["date"], "Simulated")
        self.assertEqual(set(answer["events"][0]), {"n", "source", "step"})
        self.assertEqual(set(answer["step"]), {"scene", "decision", "reason", "laser", "sound", "confidence", "lost"})
        self.assertNotRegex(first[2].decode(), r"(?i)\d\s*(ms|seconds?|s|hz)\b|\d\d:\d\d|\d{9}|\d\.\d")
        self.assertIsNone(first[1]["Date"])

    def test_the_reader_of_the_bus_starts_again(self):
        self.write("said", AUTO)
        self.serve_file("--can-command", self.script("can.py", f"print({frame()!r} + {frame(2)!r}, end='')"))
        self.wait(lambda a: [e["step"].get("press") for e in a["events"]].count("give back") >= 2)

    def test_who_may_ask(self):
        self.write("said", AUTO)
        self.serve_file()
        for host in ("127.0.0.1", "localhost", f"LOCALHOST:{PORT}"):
            self.assertEqual(self.ask(host=host)[0], 200, host)
        for host in ("evil.example", f"evil.example:{PORT}", "localhost.evil.example", "127.0.0.1.evil.example", ""):
            for method in ("GET", "HEAD"):
                status, _, body = self.ask(host=host, method=method)
                self.assertEqual((status, b"decision" in body), (403, False), host)
        for method in ("POST", "PUT", "DELETE"):
            self.assertEqual(self.ask(method=method)[0], 501, method)
        status, headers, body = self.ask(method="HEAD")
        self.assertEqual((status, body, headers["Cache-Control"]), (200, b"", "no-store"))
        self.assertIsNone(headers["Access-Control-Allow-Origin"])
        with socket.socket() as s:
            s.settimeout(1)
            self.assertNotEqual(s.connect_ex((socket.gethostbyname(socket.gethostname()), PORT)), 0, "only this computer")

    def test_of_other_sites_only_the_public_page_may_read(self):
        self.write("said", AUTO)
        self.serve_file()
        public, allow = "https://chaka-bridge.pages.dev", "Access-Control-Allow-Origin"
        status, headers, body = self.ask(Origin=public)
        self.assertEqual((status, headers[allow], headers["Vary"], b"decision" in body), (200, public, "Origin", True))
        self.assertIsNone(headers["Access-Control-Allow-Credentials"])
        status, headers, _ = self.ask(Origin=f"http://127.0.0.1:{PORT}")
        self.assertEqual((status, headers[allow]), (200, None), "the local page needs no permission")
        for origin in ("https://evil.example", "http://chaka-bridge.pages.dev", "https://chaka-bridge.pages.dev.evil.example",
                       "https://x.chaka-bridge.pages.dev", "http://127.0.0.1:9", "null", ""):
            for method in ("GET", "HEAD", "OPTIONS"):
                status, headers, body = self.ask(method=method, Origin=origin, Access_Control_Request_Method="GET")
                self.assertEqual((status, headers[allow], b"decision" in body), (403, None, False), (origin, method))
        self.assertEqual(self.ask(host="evil.example", Origin=public)[0], 403)
        self.assertIsNone(self.ask("/data/run.json", Origin=public)[1][allow], "only what QNX says, and no file")

    def test_the_question_of_chrome_before_it_reads_from_this_computer(self):
        self.write("said", AUTO)
        self.serve_file()
        public, private = "https://chaka-bridge.pages.dev", "Access-Control-Allow-Private-Network"
        status, headers, body = self.ask(method="OPTIONS", Origin=public, Access_Control_Request_Method="GET", Access_Control_Request_Private_Network="true")
        self.assertEqual((status, body, headers["Access-Control-Allow-Origin"], headers["Access-Control-Allow-Methods"], headers[private]), (204, b"", public, "GET", "true"))
        self.assertIsNone(self.ask(method="OPTIONS", Origin=public, Access_Control_Request_Method="GET")[1][private], "only when it asks")
        for more in ({"Access_Control_Request_Method": "POST"}, {"Access_Control_Request_Method": "DELETE"}, {}):
            status, headers, _ = self.ask(method="OPTIONS", Origin=public, **more)
            self.assertEqual((status, headers["Access-Control-Allow-Origin"]), (403, None), more)
        self.assertEqual(self.ask("/data/run.json", method="OPTIONS", Origin=public, Access_Control_Request_Method="GET")[0], 403)

    def test_a_second_one_does_not_share_the_port(self):
        first = self.serve("--simulate")
        done = subprocess.run([sys.executable, os.path.join(WEB, "live_server.py"), "--port", str(PORT), "--command", "x"], capture_output=True, encoding="utf-8", timeout=20)
        self.assertEqual((done.returncode, done.stdout), (1, ""))
        self.assertRegex(done.stderr, rf"^live_server: port {PORT} is not free .*Stop the other live_server.py, or choose another --port\.\n$")
        with socket.create_connection(("127.0.0.1", PORT)) as c:  # a page that stays open does not stop it from starting again
            c.sendall(f"GET / HTTP/1.1\r\nHost: 127.0.0.1:{PORT}\r\n\r\n".encode())
            c.recv(100)
            self.stop(first)
            self.serve("--simulate")

    def test_a_name_that_no_file_can_have(self):
        p = self.serve(stderr=subprocess.PIPE)
        self.addCleanup(p.stderr.close)
        for path in ("/a%00b", "/%00", "/js/%00.js"):
            for method in ("GET", "HEAD"):
                self.assertEqual(self.ask(path, method)[0], 404, (path, method))
        self.assertEqual(self.ask("/")[0], 200)
        p.kill()
        self.assertEqual(p.stderr.read(), b"")

    def test_nothing_is_left_after_it_stops(self):
        alive = f"""
import os, signal, time
if hasattr(signal, "SIGBREAK"): signal.signal(signal.SIGBREAK, signal.SIG_IGN)
while True:
    open(__file__ + ".alive", "a").write("x")
    time.sleep(0.05)
"""
        p = self.serve("--command", self.script("ask.py", alive), "--can-command", self.script("can.py", alive))
        beats = lambda: [os.path.getsize(self.path(n)) if os.path.exists(self.path(n)) else 0 for n in ("ask.py.alive", "can.py.alive")]
        end = time.monotonic() + 10
        while min(beats()) < 5 and time.monotonic() < end:
            time.sleep(0.1)
        self.assertGreaterEqual(min(beats()), 5, "both were running")
        self.stop(p)
        before = beats()
        time.sleep(0.5)
        self.assertEqual(beats(), before)
        socket.create_server(("127.0.0.1", PORT)).close()  # it fails if anybody listens, and not for a connection that just ended

    def test_simulate(self):
        p = self.serve("--simulate")
        answer = self.wait(lambda a: a["last"] >= 2)
        self.assertEqual({answer["label"], *(e["source"]["label"] for e in answer["events"])}, {"Simulated source"})
        self.assertEqual({answer["source"]["kind"], *(e["source"]["kind"] for e in answer["events"])}, {"simulated"})
        self.stop(p)

    def test_without_a_source_there_is_no_live(self):
        self.serve()
        self.assertEqual(self.ask()[0], 404)
        self.assertEqual(self.ask("/")[0], 200)

    def test_made_up_answers_cannot_go_with_the_real_ones(self):
        for more in (["--qnx", "--simulate"], ["--qnx", "--command", "x"], ["--qnx", "--can-command", "x"]):
            done = subprocess.run([sys.executable, os.path.join(WEB, "live_server.py"), "--port", str(PORT), *more], capture_output=True)
            self.assertEqual(done.returncode, 2, more)


if __name__ == "__main__":
    unittest.main()
