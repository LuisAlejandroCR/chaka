#!/usr/bin/env python3
"""fake_remote.py: the page that drives the car, on the computer, with no boards: the real firmware of the car built for this
computer (firmware/host) behind the same page and the same WebSocket. Standard library only.
Differs from rehearse.py --no-boards, which needs QNX: here this script plays QNX in a few lines, only so that the page has
something to show. The guard that decides is qnx/takeover_guard.

Usage:  python3 tools/host/fake_remote.py [--port 8090]        (Linux or WSL2), and open http://localhost:8090
Then type here, or open http://localhost:8090/do?<line>:
  qnx auto|stop|takeover|driver|nobody|off|on    what QNX says from now on; off: nothing arrives
  anything else goes to the serial port of the car: laser 200, laser 900, qnx off, driver ...
"""
import argparse
import base64
import hashlib
import json
import os
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import unquote

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
FIRMWARE = os.path.join(ROOT, "firmware")
HOST = os.path.join(FIRMWARE, "host")
sys.path.insert(0, FIRMWARE)
from join_remote_page import PHOTOS, join, pack, photo  # noqa: E402  the same page and photos that the firmware carries

CAN, PHONES = (7331, 7332), (7333, 7334)  # the car, and this script
FRAME = "<I??B8sx"  # chaka::CanFrame on this computer
DRIVER, AUTO, STOP, TAKEOVER = 0, 1, 2, 3
TOOK, MISSING, OBSTACLE, CLEAR, NOBODY = 1, 3, 7, 8, 9  # takeover_frames.h
TAKE, GIVE_BACK = 1, 2


def udp(mine, other):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", mine))
    s.connect(("127.0.0.1", other))
    return s


class Car:
    def __init__(self):
        self.can, self.air = udp(CAN[1], CAN[0]), udp(PHONES[1], PHONES[0])
        env = dict(os.environ, CHAKA_NVS=os.path.join(HOST, "build"), CHAKA_CAN="%d:%d" % CAN, CHAKA_PHONES="%d:%d" % PHONES)
        self.p = subprocess.Popen([os.path.join(HOST, "build", "test_bench")], env=env, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE)
        self.lines, self.sockets, self.lock = [], {}, threading.Lock()
        self.qnx, self.talks, self.since = DRIVER, True, 0.0
        self.reason, self.still = TOOK, 0
        for job in (self.listen, self.hear_car, self.guard, self.show):
            threading.Thread(target=job, daemon=True).start()
        self.type("source sim")

    def type(self, line):
        self.p.stdin.write(line.encode() + b"\n")
        self.p.stdin.flush()

    def listen(self):
        for line in self.p.stdout:
            self.lines.append(line.decode("ascii", "replace").strip())

    heard = 0  # the counter of the last frame of the car: each answer repeats it

    def say(self, decision, reason, still=0):
        self.qnx, self.reason, self.still, self.since = decision, reason, still, time.monotonic()

    def do(self, line):
        word, _, arg = line.partition(" ")
        says = {"auto": (AUTO, CLEAR), "stop": (STOP, OBSTACLE), "takeover": (TAKEOVER, MISSING), "driver": (DRIVER, TOOK),
                "nobody": (DRIVER, NOBODY)}
        if word == "qnx" and arg in says:
            self.say(*says[arg])
        elif word == "qnx" and arg in ("on", "off"):
            self.talks = arg == "on"
        else:
            self.type(line)

    def hear_car(self):
        """The little of QNX that the page needs: the button gives the car back, and a hand takes it."""
        spent = False
        while True:
            try:
                f = struct.unpack(FRAME, self.can.recv(64))
            except OSError:  # the car is starting
                time.sleep(0.05)
                continue
            if f[0] != 0x120:
                continue
            asks, self.heard = f[4][5], f[4][6]
            if asks == TAKE and (self.qnx != DRIVER or self.reason == NOBODY):
                self.say(DRIVER, TOOK)
            elif asks == GIVE_BACK and not spent:
                if self.qnx != DRIVER or self.reason == NOBODY:
                    self.say(DRIVER, TOOK)
                else:
                    self.say(AUTO, CLEAR)
            spent = asks == GIVE_BACK

    def guard(self):
        counter = 0
        while True:
            time.sleep(0.2)
            gone = time.monotonic() - self.since
            if self.qnx == TAKEOVER and gone >= 10:
                self.say(DRIVER, NOBODY, MISSING)
            left = max(1, min(10, 10 - int(gone))) | (0x80 if gone >= 4 else 0)
            data = [self.qnx, self.reason, counter, left if self.qnx == TAKEOVER else self.still, self.heard]
            counter = (counter + 1) % 256
            if self.talks:
                try:
                    self.can.send(struct.pack(FRAME, 0x230, False, False, len(data), bytes(data).ljust(8, b"\0")))
                except OSError:
                    pass

    def show(self):
        while True:
            try:
                driver, _, view = self.air.recv(512).decode().partition(" ")
            except OSError:
                time.sleep(0.05)
                continue
            self.view = json.loads(view)
            for who, s in list(self.sockets.items()):
                text = (("1" if who == int(driver) else "0") + view).encode()
                try:
                    s.sendall(b"\x81" + (bytes([len(text)]) if len(text) < 126 else struct.pack(">BH", 126, len(text))) + text)
                except OSError:
                    pass

    def phone(self, who, text):
        try:
            self.air.send(f"{who} {text}".encode())
        except OSError:
            pass


class Page(BaseHTTPRequestHandler):
    protocol_version, car, count = "HTTP/1.1", None, 0
    photos = {f"/assets/remote/{piece}.webp": photo(FIRMWARE, piece) for piece in PHOTOS}
    sent = []  # for the tests: each photo that travelled, and each time the phone heard that it already has it

    def log_message(self, *_):
        pass

    def do_GET(self):
        if self.path == "/ws":
            return self.talk()
        kind, out = "text/plain", b""
        if self.path == "/":
            kind, out = "text/html; charset=utf-8", pack(join(FIRMWARE))
        elif self.photos.get(self.path):
            return self.picture(self.photos[self.path])
        elif self.path == "/sent":
            out = json.dumps(self.sent).encode()
        elif self.path.startswith("/do?"):
            self.car.do(unquote(self.path[4:]))
        elif self.path.startswith("/said?"):  # for the tests: what the car wrote on its serial port from line N on
            out = json.dumps(self.car.lines[int(self.path[6:]):]).encode()
        else:
            return self.send_error(404)
        self.send_response(200)
        self.send_header("Content-Type", kind)
        if self.path == "/":
            self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)

    def picture(self, data):
        """As on_photo() of remote.cpp."""
        tag = f'"{zlib.crc32(data):08x}"'
        same = tag in self.headers.get("If-None-Match", "")
        self.sent.append([self.path, 0 if same else len(data)])
        self.send_response(304 if same else 200)
        self.send_header("Cache-Control", "no-cache")
        self.send_header("ETag", tag)
        if not same:
            self.send_header("Content-Type", "image/webp")
            self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if not same:
            self.wfile.write(data)

    def talk(self):
        key = self.headers["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
        self.send_response(101)
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", base64.b64encode(hashlib.sha1(key.encode()).digest()).decode())
        self.end_headers()
        Page.count += 1
        who = Page.count
        self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.car.sockets[who] = self.connection
        try:
            while True:
                kind, size = self.rfile.read(2)
                size &= 0x7F
                mask = self.rfile.read(4)
                data = bytes(b ^ mask[i % 4] for i, b in enumerate(self.rfile.read(size)))
                if kind & 0x0F == 8:
                    break
                self.car.phone(who, data.decode("ascii", "replace"))
        except (ValueError, OSError):  # it went away without a word
            pass
        self.car.sockets.pop(who, None)
        self.car.phone(who, "closed")
        self.close_connection = True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=8090)
    a = ap.parse_args()
    if subprocess.run(["make", "-s", "-C", HOST, "build/test_bench"]).returncode:
        raise SystemExit("fake_remote: the host build failed")
    Page.car = car = Car()
    server = ThreadingHTTPServer(("127.0.0.1", a.port), Page)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    print(f"fake_remote: http://localhost:{a.port}  (Ctrl+C or the end of the input stops it)", flush=True)
    try:
        for line in sys.stdin:
            if line.strip():
                car.do(line.strip())
    except KeyboardInterrupt:
        pass
    car.p.stdin.close()
    car.p.wait(5)


if __name__ == "__main__":
    main()
