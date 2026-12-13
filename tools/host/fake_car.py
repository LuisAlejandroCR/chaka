#!/usr/bin/env python3
"""fake_car.py: a stand-in for the two ESP32-S3 boards of the takeover demo (gateway and simulated car), to test
the QNX bridge and takeover guard without hardware. Runs in WSL2 or Linux, where the QEMU guest reaches it as
10.0.2.2:7100. Standard library only. Differs from fake_gateway.py, which plays the battery demo. No CAN bus here.

Usage:  python3 tools/host/fake_car.py [--bind 127.0.0.1] [--port 7100]
Commands on stdin:
  laser <mm>|off          what the laser measures | the sensor stops answering
  ultra <mm>|off          the same for the ultrasonic sensor
  conf <0-100>            how sure the simulated autopilot is
  pilot on|off            the autopilot talks | goes silent
  laser blink             one frame without the laser, and a good one right behind it
  qnx on|off              the decisions of QNX reach the car | they do not, while QNX still hears the car
  car on|off              the whole car talks | goes silent
  driver take|give|none   the driver takes the control | one press gives it back | the car restarted and knows nothing
  driver hold             a car that says "give back" in every frame, as the firmware before chaka-test-bench/0.4.0
  frame <id> <hex>        puts one frame on the simulated bus, e.g. frame 7a1 0102
  gateway on|off          the gateway answers | is gone
  quit
"""
import argparse
import os
import select
import socket
import struct
import sys
import time

MAGIC, VERSION = b"CH", 1
HELLO, CAN_RX, CAN_TX, STATUS = 1, 2, 3, 4
ID_CAR, ID_PILOT, ID_DECISION = 0x120, 0x121, 0x230
BOX = {0: "DRIVER", 1: "AUTO", 2: "STOP", 3: "TAKEOVER"}
FAULTS = range(2, 7)  # of REASONS: the causes of a warning, and what may still be wrong after it
RAISED, ASKS_BY_ITSELF = 0x80, 0x10  # bits of the decision and of CarStatus
REASONS = {1: "driver took over", 2: "car silent", 3: "sensor missing", 4: "sensors disagree", 5: "pilot silent",
           6: "low confidence", 7: "obstacle ahead", 8: "path clear", 9: "nobody took over"}
DRIVER = {"none": 0, "take": 1, "give": 2, "hold": 2}
GIVE_BACK_FRAMES = 3  # what one press lasts in the firmware (kGiveBackMs)
QNX_WINDOW, DECISION_WINDOW = 1.5, 1.0  # seconds, as in the firmware
CAR_WINDOW = 0.6  # the car waits less for a decision than the box (kMotorDecisionMs)


class Car:
    """Same frames and periods as firmware/src/test_bench/main.cpp."""

    def __init__(self):
        self.laser, self.ultra, self.conf, self.driver = 900, 900, 90, 0  # None: that sensor does not answer
        self.car = self.pilot = self.gateway = self.qnx = True
        self.heard_at = None  # the last decision that reached the car
        self.car_counter = self.pilot_counter = 0
        self.press_left = 0  # frames of CarStatus that still carry the press
        self.by_itself = False  # it asks for the driver because it lost the decisions, not for a press

    def hears(self, decision, now):
        self.heard_at = now
        if decision == "DRIVER" and self.driver == DRIVER["take"]:
            self.driver, self.by_itself = DRIVER["none"], False

    @staticmethod
    def understands(data):
        """As unpack() in firmware/lib/chaka_core/takeover_frames.cpp: the fourth byte is 0 where it says nothing."""
        if len(data) != 5 or data[0] not in BOX or data[1] not in REASONS:
            return False
        if BOX[data[0]] == "TAKEOVER":
            return data[1] in FAULTS and data[3] & ~RAISED != 0
        return data[3] == 0 or BOX[data[0]] == "DRIVER" and data[3] in FAULTS

    def car_status(self, now):
        if self.heard_at is not None and now - self.heard_at >= CAR_WINDOW:  # it asks for the driver by itself
            self.by_itself = self.by_itself or self.driver != DRIVER["take"]
            self.driver, self.press_left = DRIVER["take"], 0
        self.car_counter = (self.car_counter + 1) & 0xFF
        if self.press_left:
            self.press_left -= 1
            if not self.press_left:
                self.driver = DRIVER["none"]
        flags = (1 if self.laser is not None else 0) | (2 if self.ultra is not None else 0) | (ASKS_BY_ITSELF if self.by_itself else 0)
        return struct.pack("<HHBBB", self.laser or 0, self.ultra or 0, flags, self.driver, self.car_counter)

    def pilot_status(self):
        self.pilot_counter = (self.pilot_counter + 1) & 0xFF
        return bytes([self.conf, self.pilot_counter])

    def command(self, words):
        word, arg = words[0], words[1] if len(words) == 2 else ""
        if word in ("laser", "ultra") and (arg == "off" or arg.isdigit() and int(arg) <= 65535):
            setattr(self, word, None if arg == "off" else int(arg))
        elif word == "conf" and arg.isdigit() and int(arg) <= 100:
            self.conf = int(arg)
        elif word in ("pilot", "car", "gateway", "qnx") and arg in ("on", "off"):
            setattr(self, word, arg == "on")
        elif word == "driver" and arg in DRIVER:
            self.driver, self.by_itself = DRIVER[arg], False
            self.press_left = GIVE_BACK_FRAMES + 1 if arg == "give" else 0
        else:
            return False
        return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bind", default="127.0.0.1", help="the QEMU guest reaches the loopback of WSL2 as 10.0.2.2")
    ap.add_argument("--port", type=int, default=7100)
    a = ap.parse_args()
    sys.stdout.reconfigure(line_buffering=True)

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((a.bind, a.port))
    sock.setblocking(False)
    car, peer, shown = Car(), None, None
    start = now = time.monotonic()
    last_qnx = last_decision = None
    last_car = last_status = start
    decision = (0, 1)
    warned_at = raised_at = None  # the warning that is on
    seq = rx_frames = tx_frames = 0
    inputs, typed = [sock, sys.stdin], ""

    def send(msg_type, payload):
        nonlocal seq
        if car.gateway and peer is not None and last_qnx is not None and now - last_qnx < QNX_WINDOW:
            sock.sendto(MAGIC + struct.pack("<BBI", VERSION, msg_type, seq & 0xFFFFFFFF) + payload, peer)
            seq += 1

    def from_bus(can_id, data):
        nonlocal rx_frames
        rx_frames += 1
        send(CAN_RX, struct.pack("<IB", can_id, len(data)) + data.ljust(8, b"\0"))

    def command(line):
        words = line.split()
        if words[0] == "frame" and len(words) == 3:
            try:
                can_id, data = int(words[1], 16), bytes.fromhex(words[2])
            except ValueError:
                return False
            if can_id > 0x7FF or len(data) > 8:
                return False
            from_bus(can_id, data)
            return True
        if words == ["laser", "blink"]:
            laser, car.laser = car.laser, None
            from_bus(ID_CAR, car.car_status(now))
            car.laser = laser
            from_bus(ID_CAR, car.car_status(now))
            return True
        return car.command(words)

    print(f"fake_car: udp {a.bind}:{a.port}, waiting for QNX")
    while True:
        ready, _, _ = select.select(inputs, [], [], 0.01)
        now = time.monotonic()
        if sys.stdin in ready:
            chunk = os.read(sys.stdin.fileno(), 4096).decode()  # not readline(): select() does not see its buffer
            if not chunk:
                inputs.remove(sys.stdin)  # no more commands: keep serving until killed
            *lines, typed = (typed + chunk).split("\n")
            for line in filter(None, map(str.strip, lines)):
                if line == "quit":
                    return
                print(f"car: {line}" if command(line) else __doc__)
        while sock in ready:
            try:
                buf, sender = sock.recvfrom(64)
            except BlockingIOError:
                break
            if not car.gateway:
                continue
            msg_type = buf[3] if len(buf) >= 8 else 0
            if buf[:2] != MAGIC or buf[2] != VERSION or len(buf) != {HELLO: 8, CAN_TX: 21}.get(msg_type):
                print(f"fake_car: BAD datagram {buf.hex(' ')}")
                continue
            if sender != peer:
                peer = sender
                print("fake_car: QNX subscribed")
            last_qnx = now
            if msg_type == HELLO:
                continue
            tx_frames += 1
            can_id, dlc = struct.unpack_from("<IB", buf, 8)
            data = buf[13:13 + dlc]
            if can_id != ID_DECISION:
                print(f"bus: {can_id:03X}#{data.hex().upper()}")  # any other frame QNX wrote
            elif car.understands(data):
                decision, last_decision = (data[0], data[1]), now
                if BOX[data[0]] == "TAKEOVER":
                    warned_at = warned_at or now
                    raised_at = raised_at or (now if data[3] & RAISED else None)
                elif warned_at:
                    print(f"warning: {now - warned_at:.1f} s" + (f", raised at {raised_at - warned_at:.1f} s" if raised_at else ""))
                    warned_at = raised_at = None
                if car.qnx:
                    car.hears(BOX[data[0]], now)
            else:
                print(f"fake_car: BAD decision [{dlc}] {data.hex(' ')}")

        if now - last_car >= 0.1:
            last_car = now
            if car.car:
                from_bus(ID_CAR, car.car_status(now))
                if car.pilot:
                    from_bus(ID_PILOT, car.pilot_status())
        if now - last_status >= 1.0:
            last_status = now
            send(STATUS, struct.pack("<BBBxIIII", 1, 0, 0, rx_frames, tx_frames, 0, int((now - start) * 1000)))

        # What the real box shows: a stale decision or a lost QNX is UNSURE, never the last colour.
        linked = last_qnx is not None and now - last_qnx < QNX_WINDOW
        fresh = last_decision is not None and now - last_decision < DECISION_WINDOW
        box = f"{BOX[decision[0]]} ({REASONS[decision[1]]})" if linked and fresh else "UNSURE"
        if box != shown:
            shown = box
            print(f"box: {box}")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
